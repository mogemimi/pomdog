// Copyright mogemimi. Distributed under the MIT license.

package metallib

import (
	"fmt"
	"math"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
	"github.com/mogemimi/pomdog/tools/pkg/spvparse"
)

// pointer is a lowered SPIR-V pointer. It holds a stack or buffer address in
// memory, or the current value of a variable without an address.
type pointer struct {
	typ           *spirv.Type // pointee type
	storage       uint32
	memory, value *llvmValue
	layout        *uniformLayout // storage layout of a uniform buffer pointee
	image         imageArguments // arguments of a combined image sampler
}

type pendingPhi struct {
	instruction *llvmInstruction
	source      spirv.Instruction
}

type lowerer struct {
	m           *spirv.Module
	shader      *airShader
	ir          *llvmModule
	types       map[*spirv.Type]*llvmType
	values      map[uint32]*llvmValue
	pointers    map[uint32]*pointer
	images      map[uint32]imageArguments
	blocks      map[uint32]uint64
	addressable map[uint32]bool // variables that an access chain indexes
	outputs     []stagePort
	result      *llvmType
	phis        []pendingPhi
}

// lower translates the entry function of m to an AIR shader.
func lower(m *spirv.Module) (*airShader, error) {
	if m.EntryName == "" || len(m.EntryName) >= math.MaxUint16 {
		return nil, fmt.Errorf("invalid entry point name %q for a Metal library", m.EntryName)
	}
	shader := &airShader{stage: m.Stage, name: m.EntryName}
	l := &lowerer{
		m:           m,
		shader:      shader,
		ir:          &shader.module,
		types:       make(map[*spirv.Type]*llvmType),
		values:      make(map[uint32]*llvmValue),
		pointers:    make(map[uint32]*pointer),
		images:      make(map[uint32]imageArguments),
		blocks:      make(map[uint32]uint64),
		addressable: make(map[uint32]bool),
	}
	l.lowerTypes()
	l.lowerConstants()
	for index, b := range m.Blocks {
		l.blocks[b.ID] = uint64(index)
		for _, i := range b.Body {
			if (i.Op == spirv.OpAccessChain || i.Op == spirv.OpInBoundsAccessChain) && len(i.Args) > 2 {
				l.addressable[i.Args[2]] = true
			}
		}
	}
	l.ir.blocks = uint64(len(m.Blocks))
	if err := l.bindInterface(); err != nil {
		return nil, err
	}
	if err := l.lowerFunction(); err != nil {
		return nil, err
	}
	return shader, nil
}

// irType returns the LLVM type of a SPIR-V type that holds data, or nil.
func (l *lowerer) irType(t *spirv.Type) *llvmType {
	return l.types[t]
}

// lowerTypes declares the LLVM types of the SPIR-V data types in module order.
func (l *lowerer) lowerTypes() {
	m := l.ir
	for _, t := range l.m.Types {
		switch t.Op {
		case spirv.OpTypeVoid:
			l.types[t] = m.void()
		case spirv.OpTypeBool:
			l.types[t] = m.integer(1)
		case spirv.OpTypeFloat:
			l.types[t] = m.float()
		case spirv.OpTypeInt:
			l.types[t] = m.integer(32)
		case spirv.OpTypeVector:
			l.types[t] = m.vector(l.types[t.Elem], uint64(t.Count))
		case spirv.OpTypeMatrix, spirv.OpTypeArray:
			l.types[t] = m.array(l.types[t.Elem], uint64(t.Count))
		case spirv.OpTypeStruct:
			fields := make([]*llvmType, len(t.Members))
			for i, member := range t.Members {
				fields[i] = l.types[member]
			}
			l.types[t] = m.structure(false, fields...)
		}
	}
}

// lowerConstants declares the LLVM constants of the SPIR-V constants in module
// order.
func (l *lowerer) lowerConstants() {
	m := l.ir
	for _, c := range l.m.Constants {
		t := l.irType(c.Type)
		var value *llvmValue
		switch c.Op {
		case spirv.OpUndef:
			value = m.undef(t)
		case spirv.OpConstantNull:
			value = m.zero(t)
		case spirv.OpConstantTrue, spirv.OpConstantFalse:
			value = m.bool(c.Op == spirv.OpConstantTrue)
		case spirv.OpConstant:
			if c.Type.Op == spirv.OpTypeFloat {
				value = m.floatBits(c.Value)
			} else {
				value = m.int32(c.Value)
			}
		case spirv.OpConstantComposite:
			elements := make([]*llvmValue, len(c.Constituents))
			for i, part := range c.Constituents {
				elements[i] = l.values[part.ID]
			}
			value = m.constant(t, llvmAggregate, 0, elements...)
		}
		l.values[c.ID] = value
	}
}

// lowerFunction lowers the blocks of the entry function in module order. AIR
// has an unstructured control-flow graph, so merge instructions emit nothing.
func (l *lowerer) lowerFunction() error {
	for _, b := range l.m.Blocks {
		for _, i := range b.Body {
			if err := l.lower(i); err != nil {
				return err
			}
		}
		if err := l.terminate(b.Term); err != nil {
			return err
		}
	}
	// A phi can refer to a value of a later block on a loop back edge.
	for _, p := range l.phis {
		a := p.source.Args
		for j := 2; j+1 < len(a); j += 2 {
			v := l.values[a[j]]
			block, ok := l.blocks[a[j+1]]
			if !ok || v == nil || v.typ != p.instruction.value.typ {
				return p.source.Errorf("invalid OpPhi incoming value or block")
			}
			p.instruction.operands = append(p.instruction.operands, llvmOperand{kind: operandSignedRelative, value: v}, imm(block))
		}
	}
	return nil
}

func (l *lowerer) terminate(i spirv.Instruction) error {
	a := i.Args
	switch i.Op {
	case spirv.OpBranch:
		if len(a) == 1 {
			if block, ok := l.blocks[a[0]]; ok {
				l.ir.instruction(llvmBranch, nil, imm(block))
				return nil
			}
		}
		return i.Errorf("invalid branch destination")
	case spirv.OpBranchConditional:
		if len(a) == 3 || len(a) == 5 {
			condition := l.values[a[0]]
			t, tOK := l.blocks[a[1]]
			f, fOK := l.blocks[a[2]]
			if tOK && fOK && condition != nil && condition.typ == l.ir.integer(1) {
				l.ir.instruction(llvmBranch, nil, imm(t), imm(f), ref(condition))
				return nil
			}
		}
		return i.Errorf("invalid conditional branch")
	case spirv.OpSwitch:
		if len(a) < 2 || len(a)%2 != 0 {
			return i.Errorf("invalid switch operands")
		}
		value := l.values[a[0]]
		dest, ok := l.blocks[a[1]]
		if !ok || value == nil || value.typ != l.ir.integer(32) {
			return i.Errorf("invalid switch selector or destination")
		}
		if len(a) == 2 {
			l.ir.instruction(llvmBranch, nil, imm(dest))
			return nil
		}
		args := []llvmOperand{imm(value.typ.id), ref(value), imm(dest)}
		for j := 2; j < len(a); j += 2 {
			dest, ok := l.blocks[a[j+1]]
			if !ok {
				return i.Errorf("invalid switch destination")
			}
			args = append(args, absolute(l.ir.int32(a[j])), imm(dest))
		}
		l.ir.instruction(llvmSwitch, nil, args...)
	case spirv.OpKill, spirv.OpTerminateInvocation:
		if len(a) != 0 || l.m.Stage != spvparse.ExecutionModelFragment {
			return i.Errorf("discard requires a fragment shader")
		}
		l.ir.call("air.discard_fragment", l.ir.void())
		l.ir.instruction(llvmReturn, nil, typed(l.ir.undef(l.result)))
	case spirv.OpUnreachable:
		if len(a) != 0 {
			return i.Errorf("invalid unreachable operands")
		}
		l.ir.instruction(llvmUnreachable, nil)
	case spirv.OpReturn:
		if len(a) != 0 {
			return i.Errorf("invalid return operands")
		}
		result := l.ir.undef(l.result)
		for index, out := range l.outputs {
			p := l.pointers[out.variable.ID]
			value := p.value
			if p.memory != nil {
				value = l.ir.load(p.memory, 4)
			}
			if value == nil {
				return i.Errorf("missing store to output %s", out.arg.name)
			}
			result = l.ir.insert(result, value, uint64(index))
		}
		l.ir.instruction(llvmReturn, nil, typed(result))
	}
	return nil
}

func (l *lowerer) lower(i spirv.Instruction) error {
	a := i.Args
	switch i.Op {
	case spirv.OpVariable:
		// spirv.Parse checks the pointer type and the storage class.
		t := l.m.Type(a[0]).Elem
		p := &pointer{typ: t, storage: spirv.StorageClassFunction, memory: l.ir.alloca(l.irType(t))}
		if len(a) == 4 {
			value := l.values[a[3]]
			if value == nil || value.typ != l.irType(t) {
				return i.Errorf("invalid local variable initializer")
			}
			l.ir.store(p.memory, value, 4)
		}
		l.pointers[a[1]] = p
		return nil
	case spirv.OpStore:
		if len(a) != 2 {
			return i.Errorf("invalid store operands")
		}
		p, v := l.pointers[a[0]], l.values[a[1]]
		if p == nil || v == nil || v.typ != l.irType(p.typ) ||
			(p.storage != spirv.StorageClassOutput && p.storage != spirv.StorageClassFunction) {
			return i.Errorf("invalid output value ID %d or mismatched store type", a[1])
		}
		if p.memory != nil {
			l.ir.store(p.memory, v, 4)
		} else {
			p.value = v
		}
		return nil
	case spirv.OpAccessChain, spirv.OpInBoundsAccessChain:
		return l.accessChain(i)
	}
	// spirv.Parse defines the result ID of an instruction with a result type.
	var t *spirv.Type
	if len(a) >= 2 {
		t = l.m.Type(a[0])
	}
	if t == nil {
		return i.Errorf("unsupported function instruction or missing result type")
	}
	var result *llvmValue
	var err error
	switch i.Op {
	case spirv.OpLoad:
		if len(a) != 3 {
			return i.Errorf("invalid load operands")
		}
		p := l.pointers[a[2]]
		if p == nil || p.typ != t {
			return i.Errorf("invalid pointer ID %d or mismatched load type", a[2])
		}
		if t.Op == spirv.OpTypeSampledImage && p.image.texture != nil {
			l.images[a[1]] = p.image
			return nil
		}
		result = p.value
		if p.layout != nil {
			result = l.loadUniform(p.memory, p.layout)
		} else if p.memory != nil {
			result = l.ir.load(p.memory, 4)
		}
	case spirv.OpPhi:
		if irType := l.irType(t); irType != nil && len(a) >= 4 && len(a)%2 == 0 {
			result = l.ir.instruction(llvmPhi, irType, imm(irType.id))
			l.phis = append(l.phis, pendingPhi{instruction: l.ir.body[len(l.ir.body)-1], source: i})
		}
	case spirv.OpCompositeConstruct, spirv.OpCompositeExtract, spirv.OpCompositeInsert, spirv.OpVectorShuffle,
		spirv.OpCopyObject, spirv.OpVectorExtractDynamic, spirv.OpVectorInsertDynamic, spirv.OpTranspose:
		result, err = l.composite(i, t)
	case spirv.OpImageSampleImplicitLod, spirv.OpImageSampleExplicitLod:
		result, err = l.sample(i, t)
	case spirv.OpExtInst:
		result, err = l.extended(i, t)
	default:
		result, err = l.numeric(i, t)
	}
	if err != nil {
		return err
	}
	if result == nil || result.typ != l.irType(t) {
		return i.Errorf("invalid operands for the result type")
	}
	l.values[a[1]] = result
	return nil
}

// operands returns the values of ids, or an error that names an undefined ID.
func (l *lowerer) operands(i spirv.Instruction, ids []uint32) ([]*llvmValue, error) {
	values := make([]*llvmValue, len(ids))
	for k, id := range ids {
		v := l.values[id]
		if v == nil {
			return nil, i.Errorf("undefined value ID %d", id)
		}
		values[k] = v
	}
	return values, nil
}

// compositeOperands returns the number of leading value operands of a
// composite instruction, which literal indices or lanes follow.
func compositeOperands(op uint32, n int) int {
	switch op {
	case spirv.OpCompositeExtract, spirv.OpCopyObject, spirv.OpTranspose:
		return min(n, 1)
	case spirv.OpCompositeInsert, spirv.OpVectorShuffle, spirv.OpVectorExtractDynamic:
		return min(n, 2)
	case spirv.OpVectorInsertDynamic:
		return min(n, 3)
	}
	return n
}

func (l *lowerer) composite(i spirv.Instruction, t *spirv.Type) (*llvmValue, error) {
	a := i.Args[2:]
	irType := l.irType(t)
	if irType == nil || len(a) == 0 {
		return nil, nil
	}
	values, err := l.operands(i, a[:compositeOperands(i.Op, len(a))])
	if err != nil {
		return nil, err
	}
	m := l.ir
	switch i.Op {
	case spirv.OpCompositeConstruct:
		result := m.undef(irType)
		var index uint32
		for _, v := range values {
			if t.Op == spirv.OpTypeVector && v.typ.code == llvmVector && v.typ.elem == l.irType(t.Elem) {
				for j := range v.typ.count {
					if index >= t.Count {
						return nil, nil
					}
					result = m.insert(result, m.extract(v, j), uint64(index))
					index++
				}
				continue
			}
			elem := t.Component(index)
			if elem == nil || v.typ != l.irType(elem) {
				return nil, nil
			}
			result = m.insert(result, v, uint64(index))
			index++
		}
		if index == t.Length() && index > 0 {
			return result, nil
		}
	case spirv.OpCompositeExtract:
		v := values[0]
		if len(a) < 2 {
			break
		}
		for _, index := range a[1:] {
			if elementType(v.typ, uint64(index)) == nil {
				return nil, nil
			}
			v = m.extract(v, uint64(index))
		}
		return v, nil
	case spirv.OpCompositeInsert:
		if len(a) >= 3 && values[1].typ == irType {
			return l.insertComposite(values[1], values[0], a[2:]), nil
		}
	case spirv.OpCopyObject:
		if len(a) == 1 {
			return values[0], nil
		}
	case spirv.OpVectorShuffle:
		if t.Op != spirv.OpTypeVector || len(a) != 2+int(t.Count) {
			break
		}
		x, y := values[0], values[1]
		elem := l.irType(t.Elem)
		if x.typ.code != llvmVector || y.typ.code != llvmVector || x.typ.elem != elem || y.typ.elem != elem {
			break
		}
		// LLVM requires equal source vector types. SPIR-V allows different lengths.
		if x.typ != y.typ {
			result := m.undef(irType)
			for n, lane := range a[2:] {
				if lane == ^uint32(0) {
					continue
				}
				source := x
				if uint64(lane) >= x.typ.count {
					lane -= uint32(x.typ.count)
					source = y
				}
				if uint64(lane) >= source.typ.count {
					return nil, nil
				}
				result = m.insert(result, m.extract(source, uint64(lane)), uint64(n))
			}
			return result, nil
		}
		for _, lane := range a[2:] {
			if lane != ^uint32(0) && uint64(lane) >= x.typ.count+y.typ.count {
				return nil, nil
			}
		}
		return m.shuffle(irType, x, y, a[2:]), nil
	case spirv.OpVectorExtractDynamic:
		if len(a) == 2 {
			v, index := values[0], values[1]
			if v.typ.code == llvmVector && v.typ.elem == irType && index.typ == m.integer(32) {
				return m.instruction(llvmExtractElement, irType, typed(v), typed(index)), nil
			}
		}
	case spirv.OpVectorInsertDynamic:
		if len(a) == 3 && t.Op == spirv.OpTypeVector {
			v, elem, index := values[0], values[1], values[2]
			if v.typ == irType && elem.typ == l.irType(t.Elem) && index.typ == m.integer(32) {
				return m.instruction(llvmInsertElement, irType, typed(v), typed(elem), typed(index)), nil
			}
		}
	case spirv.OpTranspose:
		if len(a) == 1 && t.Op == spirv.OpTypeMatrix {
			v := values[0]
			if v.typ.code == llvmArray && v.typ.elem.code == llvmVector &&
				v.typ.count == uint64(t.Elem.Count) && v.typ.elem.count == uint64(t.Count) {
				result := m.undef(irType)
				column := l.irType(t.Elem)
				for col := range t.Count {
					vector := m.undef(column)
					for lane := range t.Elem.Count {
						vector = m.insert(vector, m.extract(m.extract(v, uint64(lane)), uint64(col)), uint64(lane))
					}
					result = m.insert(result, vector, uint64(col))
				}
				return result, nil
			}
		}
	}
	return nil, nil
}

func elementType(t *llvmType, index uint64) *llvmType {
	switch t.code {
	case llvmArray, llvmVector:
		if index < t.count {
			return t.elem
		}
	case llvmStruct:
		if index < uint64(len(t.fields)) {
			return t.fields[index]
		}
	}
	return nil
}

func (l *lowerer) insertComposite(parent, value *llvmValue, indices []uint32) *llvmValue {
	i := uint64(indices[0])
	child := elementType(parent.typ, i)
	if child == nil {
		return nil
	}
	if len(indices) > 1 {
		value = l.insertComposite(l.ir.extract(parent, i), value, indices[1:])
	}
	if value == nil || value.typ != child {
		return nil
	}
	return l.ir.insert(parent, value, i)
}
