// Copyright mogemimi. Distributed under the MIT license.

// Package spirv reads the SPIR-V that Pomdog's shader recipes produce, for the
// converters that translate it to the shader formats of other graphics APIs.
// It accepts a module with one vertex or fragment entry function and checks
// the declarations that every converter relies on, so that a converter only
// lowers the instructions of the function.
package spirv

import (
	"bytes"
	"encoding/binary"
	"fmt"
	"unicode/utf8"

	"github.com/mogemimi/pomdog/tools/pkg/spvparse"
)

// maxArrayLength bounds the length of an array type.
const maxArrayLength = 4096

// Instruction is a SPIR-V instruction and its word offset in the module.
type Instruction struct {
	Op   uint32
	Args []uint32
	Word int
}

// Errorf returns an error that names the opcode and the word offset of i.
func (i Instruction) Errorf(format string, args ...any) error {
	return fmt.Errorf("SPIR-V opcode %d at word %d: %s", i.Op, i.Word, fmt.Sprintf(format, args...))
}

// Type is a type declaration.
type Type struct {
	ID      uint32
	Op      uint32 // OpTypeVoid, OpTypeBool, and the other type declarations
	Signed  bool   // signedness of an integer
	Count   uint32 // components of a vector, columns of a matrix, or length of an array
	Elem    *Type  // component, column, element, pointee, sampled, image, or return type
	Members []*Type
	Storage uint32 // storage class of a pointer
	Size    int    // scalars of a flattened value, or zero for a type that holds no data
}

// IsScalar reports whether t is a Boolean, integer, or floating-point type.
func (t *Type) IsScalar() bool {
	return t.Op == OpTypeFloat || t.Op == OpTypeInt || t.Op == OpTypeBool
}

// Scalar returns the component type of a vector, or t itself.
func (t *Type) Scalar() *Type {
	if t.Op == OpTypeVector {
		return t.Elem
	}
	return t
}

// Length returns the number of components, columns, elements, or members of a
// composite type, or zero for another type.
func (t *Type) Length() uint32 {
	switch t.Op {
	case OpTypeVector, OpTypeMatrix, OpTypeArray:
		return t.Count
	case OpTypeStruct:
		return uint32(len(t.Members))
	}
	return 0
}

// Component returns the type of the component, column, element, or member at
// index, or nil if index is out of range.
func (t *Type) Component(index uint32) *Type {
	switch t.Op {
	case OpTypeVector, OpTypeMatrix, OpTypeArray:
		if index < t.Count {
			return t.Elem
		}
	case OpTypeStruct:
		if index < uint32(len(t.Members)) {
			return t.Members[index]
		}
	}
	return nil
}

// ScalarOffset returns the position of the first scalar of the component at
// index among the flattened scalars of t. Index must be in range.
func (t *Type) ScalarOffset(index uint32) int {
	if t.Op == OpTypeStruct {
		offset := 0
		for _, m := range t.Members[:index] {
			offset += m.Size
		}
		return offset
	}
	return int(index) * t.Elem.Size
}

// Constant is a constant or an OpUndef at module scope.
type Constant struct {
	ID           uint32
	Op           uint32 // OpUndef, OpConstantNull, OpConstantTrue, OpConstantFalse, OpConstant, or OpConstantComposite
	Type         *Type
	Value        uint32      // bits of an OpConstant
	Constituents []*Constant // of an OpConstantComposite
}

// Variable is a global variable or a variable of the entry function.
type Variable struct {
	ID      uint32
	Type    *Type // pointee type
	Storage uint32
}

// Block is a basic block of the entry function.
type Block struct {
	ID    uint32
	Body  []Instruction // instructions before the merge and the terminator
	Merge *Instruction  // OpSelectionMerge or OpLoopMerge, or nil
	Term  Instruction   // branch, return, or kill
}

type memberKey struct {
	typeID, index uint32
}

type decorationKey struct {
	id, member, kind uint32 // member is zero for an ID or one plus the member index
}

// Module is a SPIR-V module with one entry function.
type Module struct {
	Stage      spvparse.ExecutionModel
	EntryName  string
	EntryID    uint32
	Interface  []uint32 // IDs of the variables that OpEntryPoint lists
	GLSLImport uint32   // result ID of the GLSL.std.450 import, or zero
	Bound      uint32

	// Declarations in module order.
	Types     []*Type
	Constants []*Constant
	Globals   []*Variable
	Blocks    []*Block // blocks of the entry function, the entry block first

	types       map[uint32]*Type
	constants   map[uint32]*Constant
	variables   map[uint32]*Variable
	blocks      map[uint32]*Block
	names       map[uint32]string
	memberNames map[memberKey]string
	decorations map[decorationKey]uint32
}

// Type returns the type declared with id, or nil.
func (m *Module) Type(id uint32) *Type { return m.types[id] }

// Constant returns the constant or OpUndef declared with id, or nil.
func (m *Module) Constant(id uint32) *Constant { return m.constants[id] }

// Variable returns the global or function variable declared with id, or nil.
func (m *Module) Variable(id uint32) *Variable { return m.variables[id] }

// Block returns the block labeled id, or nil.
func (m *Module) Block(id uint32) *Block { return m.blocks[id] }

// Name returns the debug name of id, or an empty string.
func (m *Module) Name(id uint32) string { return m.names[id] }

// MemberName returns the debug name of a structure member, or an empty string.
func (m *Module) MemberName(typeID, index uint32) string {
	return m.memberNames[memberKey{typeID: typeID, index: index}]
}

// Decoration returns the operand of a decoration of id. A decoration without
// an operand has the value zero.
func (m *Module) Decoration(id, kind uint32) (uint32, bool) {
	value, ok := m.decorations[decorationKey{id: id, kind: kind}]
	return value, ok
}

// MemberDecoration returns the operand of a decoration of a structure member.
func (m *Module) MemberDecoration(typeID, index, kind uint32) (uint32, bool) {
	value, ok := m.decorations[decorationKey{id: typeID, member: index + 1, kind: kind}]
	return value, ok
}

// IntConstant returns the value of an integer OpConstant or OpConstantNull.
func (m *Module) IntConstant(id uint32) (uint32, bool) {
	c := m.constants[id]
	if c == nil || c.Type.Op != OpTypeInt || (c.Op != OpConstant && c.Op != OpConstantNull) {
		return 0, false
	}
	return c.Value, true
}

type parser struct {
	m       *Module
	defined map[uint32]bool

	capability, memoryModel, origin bool
	inFunction, ended               bool
}

// Parse reads a little-endian SPIR-V module. It accepts one vertex or fragment
// entry point with the Shader capability and the Logical GLSL450 memory model,
// whose function takes no parameters, returns void, calls no functions, and
// declares its variables in its entry block. Types must be 32-bit scalars and
// composites of them, pointers to the uniform constant, input, uniform, output,
// and function storage classes, and 2D images sampled as floats. Every input
// and output variable must appear in the interface of the entry point.
func Parse(data []byte) (*Module, error) {
	if len(data) < 20 || len(data)%4 != 0 || binary.LittleEndian.Uint32(data) != MagicNumber {
		return nil, fmt.Errorf("expected a little-endian SPIR-V module")
	}
	words := spvparse.ToWords(data)
	if words[1] < 0x00010000 || words[1] > 0x00010600 || words[1]&0xff != 0 || words[3] == 0 || words[4] != 0 {
		return nil, fmt.Errorf("invalid or unsupported SPIR-V header")
	}
	p := &parser{
		m: &Module{
			Bound:       words[3],
			types:       make(map[uint32]*Type),
			constants:   make(map[uint32]*Constant),
			variables:   make(map[uint32]*Variable),
			blocks:      make(map[uint32]*Block),
			names:       make(map[uint32]string),
			memberNames: make(map[memberKey]string),
			decorations: make(map[decorationKey]uint32),
		},
		defined: make(map[uint32]bool),
	}
	for offset := 5; offset < len(words); {
		size := int(words[offset] >> 16)
		if size == 0 || size > len(words)-offset {
			return nil, fmt.Errorf("invalid SPIR-V instruction length at word %d", offset)
		}
		i := Instruction{Op: words[offset] & 0xffff, Args: words[offset+1 : offset+size], Word: offset}
		if err := p.read(i); err != nil {
			return nil, err
		}
		offset += size
	}
	if !p.ended {
		return nil, fmt.Errorf("expected one complete SPIR-V entry function")
	}
	if err := p.m.checkInterface(); err != nil {
		return nil, err
	}
	return p.m, nil
}

// decodeString decodes a literal string and returns it with the number of
// words that it occupies, or zero words if the literal is invalid.
func decodeString(words []uint32) (string, int) {
	raw := spvparse.FromWords(words)
	n := bytes.IndexByte(raw, 0)
	if n < 0 || !utf8.Valid(raw[:n]) {
		return "", 0
	}
	length := n/4 + 1
	for _, b := range raw[n+1 : length*4] {
		if b != 0 {
			return "", 0
		}
	}
	return string(raw[:n]), length
}

func (p *parser) define(i Instruction, id uint32) error {
	if id == 0 || id >= p.m.Bound || p.defined[id] {
		return i.Errorf("invalid or duplicate result ID %d", id)
	}
	p.defined[id] = true
	return nil
}

func (p *parser) read(i Instruction) error {
	m, a := p.m, i.Args
	switch i.Op {
	case OpName:
		if len(a) > 1 {
			m.names[a[0]], _ = decodeString(a[1:])
		}
		return nil
	case OpMemberName:
		if len(a) > 2 {
			m.memberNames[memberKey{typeID: a[0], index: a[1]}], _ = decodeString(a[2:])
		}
		return nil
	case OpNop, OpSourceContinued, OpSource, OpSourceExtension, OpString, OpLine, OpNoLine, OpModuleProcessed:
		return nil
	}
	if p.ended {
		return i.Errorf("expected only one function")
	}
	if p.inFunction {
		return p.readFunction(i)
	}
	switch i.Op {
	case OpCapability:
		if len(a) != 1 {
			return i.Errorf("invalid capability operands")
		}
		switch a[0] {
		case CapabilityShader:
			p.capability = true
			return nil
		case CapabilityDrawParameters:
			return nil
		}
		return i.Errorf("unsupported capability %d", a[0])
	case OpMemoryModel:
		if len(a) == 2 && a[0] == AddressingModelLogical && a[1] == MemoryModelGLSL450 && !p.memoryModel {
			p.memoryModel = true
			return nil
		}
		return i.Errorf("expected one Logical GLSL450 memory model")
	case OpEntryPoint:
		return p.readEntryPoint(i)
	case OpExecutionMode:
		if len(a) < 2 {
			return i.Errorf("invalid execution mode operands")
		}
		if len(a) == 2 && m.EntryID != 0 && a[0] == m.EntryID && a[1] == ExecutionModeOriginUpperLeft &&
			m.Stage == spvparse.ExecutionModelFragment && !p.origin {
			p.origin = true
			return nil
		}
		return i.Errorf("unsupported execution mode %d", a[1])
	case OpExtInstImport:
		if len(a) > 1 && m.GLSLImport == 0 {
			if s, n := decodeString(a[1:]); s == "GLSL.std.450" && n == len(a)-1 {
				m.GLSLImport = a[0]
				return p.define(i, a[0])
			}
		}
		return i.Errorf("unsupported extended instruction set")
	case OpDecorate, OpMemberDecorate:
		return p.readDecoration(i)
	case OpTypeVoid, OpTypeBool, OpTypeInt, OpTypeFloat, OpTypeVector, OpTypeMatrix, OpTypeImage,
		OpTypeSampledImage, OpTypeArray, OpTypeStruct, OpTypePointer, OpTypeFunction:
		return p.readType(i)
	case OpUndef, OpConstantTrue, OpConstantFalse, OpConstant, OpConstantComposite, OpConstantNull:
		return p.readConstant(i)
	case OpVariable:
		if len(a) == 3 {
			t := m.types[a[0]]
			if t != nil && t.Op == OpTypePointer && t.Storage == a[2] && t.Storage != StorageClassFunction {
				v := &Variable{ID: a[1], Type: t.Elem, Storage: t.Storage}
				m.variables[v.ID] = v
				m.Globals = append(m.Globals, v)
				return p.define(i, v.ID)
			}
		}
		return i.Errorf("unsupported global variable")
	case OpFunction:
		if !p.capability || !p.memoryModel {
			return i.Errorf("expected the Shader capability and the memory model before the function")
		}
		if m.EntryID == 0 || len(a) != 4 || a[1] != m.EntryID {
			return i.Errorf("expected the entry point function")
		}
		result, fn := m.types[a[0]], m.types[a[3]]
		if a[2] != 0 || result == nil || result.Op != OpTypeVoid || fn == nil || fn.Op != OpTypeFunction || fn.Elem != result {
			return i.Errorf("expected a parameterless entry function returning void")
		}
		if m.Stage == spvparse.ExecutionModelFragment && !p.origin {
			return i.Errorf("fragment entry point requires OriginUpperLeft")
		}
		p.inFunction = true
		return p.define(i, a[1])
	}
	return i.Errorf("unsupported module instruction")
}

func (p *parser) readEntryPoint(i Instruction) error {
	m, a := p.m, i.Args
	if m.EntryID != 0 || len(a) < 3 || a[1] == 0 {
		return i.Errorf("expected exactly one entry point")
	}
	stage := spvparse.ExecutionModel(a[0])
	if stage != spvparse.ExecutionModelVertex && stage != spvparse.ExecutionModelFragment {
		return i.Errorf("unsupported execution model %s", stage)
	}
	name, length := decodeString(a[2:])
	if length == 0 {
		return i.Errorf("invalid entry point name")
	}
	m.Stage, m.EntryName, m.EntryID = stage, name, a[1]
	m.Interface = a[2+length:]
	return nil
}

func (p *parser) readDecoration(i Instruction) error {
	a := i.Args
	prefix := 2
	var member uint32
	if i.Op == OpMemberDecorate {
		prefix = 3
		if len(a) >= prefix {
			member = a[1] + 1
			if member == 0 {
				return i.Errorf("invalid member index")
			}
		}
	}
	if len(a) < prefix {
		return i.Errorf("invalid decoration operands")
	}
	kind, n := a[prefix-1], 0
	switch kind {
	case DecorationRelaxedPrecision, DecorationBlock, DecorationRowMajor, DecorationColMajor,
		DecorationNoPerspective, DecorationFlat, DecorationCentroid, DecorationSample:
	case DecorationArrayStride, DecorationMatrixStride, DecorationBuiltIn, DecorationLocation,
		DecorationBinding, DecorationDescriptorSet, DecorationOffset:
		n = 1
	default:
		return i.Errorf("unsupported decoration %d", kind)
	}
	if len(a) != prefix+n {
		return i.Errorf("invalid operands for decoration %d", kind)
	}
	key := decorationKey{id: a[0], member: member, kind: kind}
	if _, ok := p.m.decorations[key]; ok {
		return i.Errorf("duplicate decoration %d on ID %d", kind, a[0])
	}
	var value uint32
	if n != 0 {
		value = a[prefix]
	}
	p.m.decorations[key] = value
	return nil
}

func (p *parser) readType(i Instruction) error {
	m, a := p.m, i.Args
	if len(a) == 0 {
		return i.Errorf("expected a type result ID")
	}
	t := &Type{ID: a[0], Op: i.Op}
	if len(a) > 1 {
		t.Elem = m.types[a[1]]
	}
	valid := false
	switch i.Op {
	case OpTypeVoid:
		valid = len(a) == 1
	case OpTypeBool:
		valid, t.Size = len(a) == 1, 1
	case OpTypeFloat:
		valid, t.Size = len(a) == 2 && a[1] == 32, 1
	case OpTypeInt:
		valid, t.Size = len(a) == 3 && a[1] == 32 && a[2] <= 1, 1
		t.Signed = valid && a[2] == 1
	case OpTypeVector:
		valid = len(a) == 3 && t.Elem != nil && t.Elem.IsScalar() && a[2] >= 2 && a[2] <= 4
		if valid {
			t.Count, t.Size = a[2], int(a[2])
		}
	case OpTypeMatrix:
		valid = len(a) == 3 && t.Elem != nil && t.Elem.Op == OpTypeVector && t.Elem.Elem.Op == OpTypeFloat &&
			a[2] >= 2 && a[2] <= 4
		if valid {
			t.Count, t.Size = a[2], int(a[2])*t.Elem.Size
		}
	case OpTypeArray:
		if len(a) == 3 && t.Elem != nil && t.Elem.Size > 0 {
			n, ok := m.IntConstant(a[2])
			valid = ok && n > 0 && n <= maxArrayLength
			t.Count, t.Size = n, int(n)*t.Elem.Size
		}
	case OpTypeStruct:
		for _, id := range a[1:] {
			member := m.types[id]
			if member == nil || member.Size == 0 {
				return i.Errorf("unsupported structure member type %d", id)
			}
			t.Members = append(t.Members, member)
			t.Size += member.Size
		}
		valid = len(t.Members) > 0
	case OpTypePointer:
		if len(a) == 3 {
			t.Storage, t.Elem = a[1], m.types[a[2]]
			switch t.Storage {
			case StorageClassUniformConstant, StorageClassInput, StorageClassUniform, StorageClassOutput,
				StorageClassFunction:
				valid = t.Elem != nil
			}
		}
	case OpTypeFunction:
		valid = len(a) == 2 && t.Elem != nil && t.Elem.Op == OpTypeVoid
	case OpTypeImage:
		// A non-arrayed, single-sampled 2D image, sampled as floats, of an
		// unknown format, with or without depth.
		valid = len(a) == 8 && t.Elem != nil && t.Elem.Op == OpTypeFloat &&
			a[2] == Dim2D && (a[3] == 0 || a[3] == 2) && a[4] == 0 && a[5] == 0 && a[6] == 1 && a[7] == 0
	case OpTypeSampledImage:
		valid = len(a) == 2 && t.Elem != nil && t.Elem.Op == OpTypeImage
	}
	if !valid {
		return i.Errorf("unsupported type declaration")
	}
	m.types[t.ID] = t
	m.Types = append(m.Types, t)
	return p.define(i, t.ID)
}

func (p *parser) readConstant(i Instruction) error {
	m, a := p.m, i.Args
	if len(a) < 2 {
		return i.Errorf("invalid constant operands")
	}
	t := m.types[a[0]]
	if t == nil || t.Size == 0 {
		return i.Errorf("unsupported constant type %d", a[0])
	}
	c := &Constant{ID: a[1], Op: i.Op, Type: t}
	valid := false
	switch i.Op {
	case OpUndef, OpConstantNull:
		valid = len(a) == 2
	case OpConstantTrue, OpConstantFalse:
		valid = len(a) == 2 && t.Op == OpTypeBool
	case OpConstant:
		valid = len(a) == 3 && (t.Op == OpTypeFloat || t.Op == OpTypeInt)
		if valid {
			c.Value = a[2]
		}
	case OpConstantComposite:
		for index, id := range a[2:] {
			part := m.constants[id]
			if part == nil || part.Type != t.Component(uint32(index)) {
				return i.Errorf("invalid composite constituent %d", id)
			}
			c.Constituents = append(c.Constituents, part)
		}
		valid = len(c.Constituents) > 0 && uint32(len(c.Constituents)) == t.Length()
	}
	if !valid {
		return i.Errorf("unsupported or invalid constant")
	}
	m.constants[c.ID] = c
	m.Constants = append(m.Constants, c)
	return p.define(i, c.ID)
}

func (p *parser) readFunction(i Instruction) error {
	m, a := p.m, i.Args
	n := len(m.Blocks)
	switch i.Op {
	case OpLabel:
		if len(a) != 1 {
			return i.Errorf("expected a block result ID")
		}
		if n > 0 && m.Blocks[n-1].Term.Op == 0 {
			return i.Errorf("previous block has no terminator")
		}
		b := &Block{ID: a[0]}
		m.Blocks = append(m.Blocks, b)
		m.blocks[b.ID] = b
		return p.define(i, b.ID)
	case OpFunctionEnd:
		if n == 0 || m.Blocks[n-1].Term.Op == 0 {
			return i.Errorf("expected a terminated block before OpFunctionEnd")
		}
		p.inFunction, p.ended = false, true
		return nil
	}
	if n == 0 || m.Blocks[n-1].Term.Op != 0 {
		return i.Errorf("expected OpLabel")
	}
	b := m.Blocks[n-1]
	switch i.Op {
	case OpSelectionMerge, OpLoopMerge:
		if b.Merge != nil || len(a) < 2 {
			return i.Errorf("invalid merge instruction")
		}
		b.Merge = &Instruction{Op: i.Op, Args: a, Word: i.Word}
		return nil
	case OpBranch, OpBranchConditional, OpSwitch, OpReturn, OpKill, OpTerminateInvocation, OpUnreachable:
		b.Term = i
		return nil
	}
	if b.Merge != nil {
		return i.Errorf("expected a branch after a merge instruction")
	}
	if i.Op == OpVariable {
		if n != 1 || len(a) < 3 || len(a) > 4 || a[2] != StorageClassFunction {
			return i.Errorf("expected a function variable in the entry block")
		}
		t := m.types[a[0]]
		if t == nil || t.Op != OpTypePointer || t.Storage != StorageClassFunction || t.Elem.Size == 0 {
			return i.Errorf("unsupported function variable type")
		}
		m.variables[a[1]] = &Variable{ID: a[1], Type: t.Elem, Storage: StorageClassFunction}
	}
	b.Body = append(b.Body, i)
	// An instruction whose first operand is a type has a result ID next.
	if len(a) >= 2 && m.types[a[0]] != nil {
		return p.define(i, a[1])
	}
	return nil
}

// checkInterface checks that the interface of the entry point lists distinct
// global variables, including every input and output variable.
func (m *Module) checkInterface() error {
	listed := make(map[uint32]bool, len(m.Interface))
	for _, id := range m.Interface {
		v := m.variables[id]
		if v == nil || v.Storage == StorageClassFunction || listed[id] {
			return fmt.Errorf("invalid or duplicate entry point interface ID %d", id)
		}
		listed[id] = true
	}
	for _, v := range m.Globals {
		if (v.Storage == StorageClassInput || v.Storage == StorageClassOutput) && !listed[v.ID] {
			return fmt.Errorf("stage variable %d is missing from OpEntryPoint", v.ID)
		}
	}
	return nil
}
