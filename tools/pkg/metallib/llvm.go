// Copyright mogemimi. Distributed under the MIT license.

package metallib

import (
	"math/bits"
	"slices"
)

// LLVM bitcode codes from llvm/include/llvm/Bitcode/LLVMBitCodes.h.
const (
	blockModule      = 8
	blockConstants   = 11
	blockFunction    = 12
	blockSymbolTable = 14
	blockMetadata    = 15
	blockTypes       = 17

	llvmVoid       = 2
	llvmFloat      = 3
	llvmOpaque     = 6
	llvmInteger    = 7
	llvmPointer    = 8
	llvmArray      = 11
	llvmVector     = 12
	llvmStruct     = 18
	llvmStructName = 19
	llvmFunction   = 21

	llvmNull          = 2
	llvmUndef         = 3
	llvmIntConstant   = 4
	llvmFloatConstant = 6
	llvmAggregate     = 7

	llvmBinOp          = 2
	llvmCast           = 3
	llvmExtractElement = 6
	llvmInsertElement  = 7
	llvmShuffle        = 8
	llvmReturn         = 10
	llvmBranch         = 11
	llvmSwitch         = 12
	llvmUnreachable    = 15
	llvmPhi            = 16
	llvmAlloca         = 19
	llvmLoad           = 20
	llvmExtractValue   = 26
	llvmInsertValue    = 27
	llvmCompare        = 28
	llvmSelect         = 29
	llvmCall           = 34
	llvmGEP            = 43
	llvmStore          = 44
	llvmUnary          = 56

	llvmAdd  = 0
	llvmSub  = 1
	llvmMul  = 2
	llvmUDiv = 3
	llvmSDiv = 4 // Also encodes fdiv.
	llvmURem = 5
	llvmSRem = 6
	llvmShl  = 7
	llvmLShr = 8
	llvmAShr = 9
	llvmAnd  = 10
	llvmOr   = 11
	llvmXor  = 12

	llvmBitcast = 11

	// Comparison predicates from llvm/include/llvm/IR/InstrTypes.h.
	fcmpOEQ = 1
	fcmpOGT = 2
	fcmpOGE = 3
	fcmpOLT = 4
	fcmpOLE = 5
	fcmpONE = 6
	fcmpUEQ = 9
	fcmpUGT = 10
	fcmpUGE = 11
	fcmpULT = 12
	fcmpULE = 13
	fcmpUNE = 14
	icmpEQ  = 32
	icmpNE  = 33
	icmpUGT = 34
	icmpUGE = 35
	icmpULT = 36
	icmpULE = 37
	icmpSGT = 38
	icmpSGE = 39
	icmpSLT = 40
	icmpSLE = 41

	// Record codes that the module, type, constant, function, and symbol
	// table blocks share.
	moduleVersion     = 1
	moduleTriple      = 2
	moduleDataLayout  = 3
	moduleFunction    = 8
	typeEntries       = 1
	constantsType     = 1
	functionBlocks    = 1
	symbolTableEntry  = 1
	callExplicitType  = 1 << 15
	callFastMath      = 1 << 17
	moduleFlagMaximum = 7 // the behavior of a llvm.module.flags entry
)

const (
	fastMathNoNaNs = 1 << 1
	fastMathNoInfs = 1 << 2

	// fastMath holds the fast-math flags of every floating-point operation,
	// as Metal compiles shaders with fast math by default: no NaNs, no
	// infinities, no signed zeros, reciprocals, contraction, approximate
	// functions, and reassociation.
	fastMath = 0xfe
)

type llvmType struct {
	id     uint64
	code   uint64
	count  uint64 // integer width, element count, address space, or struct packing
	elem   *llvmType
	fields []*llvmType // struct fields, or function result followed by parameters
	name   string      // opaque structure name
}

type llvmValue struct {
	typ *llvmType
	id  uint64
}

type llvmConstant struct {
	value    *llvmValue
	code     uint64
	bits     uint64
	elements []*llvmValue
}

type llvmFunctionDecl struct {
	name  string
	value *llvmValue
}

type llvmOperandKind uint8

const (
	operandLiteral llvmOperandKind = iota
	operandRelative
	operandTypedRelative
	operandSignedRelative
	operandAbsolute
)

type llvmOperand struct {
	kind   llvmOperandKind
	number uint64
	value  *llvmValue
}

func imm(n uint64) llvmOperand          { return llvmOperand{number: n} }
func ref(v *llvmValue) llvmOperand      { return llvmOperand{kind: operandRelative, value: v} }
func typed(v *llvmValue) llvmOperand    { return llvmOperand{kind: operandTypedRelative, value: v} }
func absolute(v *llvmValue) llvmOperand { return llvmOperand{kind: operandAbsolute, value: v} }

type llvmInstruction struct {
	code     uint64
	value    *llvmValue
	operands []llvmOperand
}

type llvmModule struct {
	types     []*llvmType
	functions []llvmFunctionDecl // entry function first, then intrinsic declarations
	constants []llvmConstant
	params    []*llvmValue
	body      []*llvmInstruction
	blocks    uint64
}

func (m *llvmModule) addType(t llvmType) *llvmType {
	for _, existing := range m.types {
		if t.code == existing.code && t.count == existing.count && t.elem == existing.elem &&
			t.name == existing.name && slices.Equal(t.fields, existing.fields) {
			return existing
		}
	}
	t.id = uint64(len(m.types))
	m.types = append(m.types, &t)
	return &t
}

func (m *llvmModule) integer(width uint64) *llvmType {
	return m.addType(llvmType{code: llvmInteger, count: width})
}

func (m *llvmModule) float() *llvmType {
	return m.addType(llvmType{code: llvmFloat})
}

func (m *llvmModule) void() *llvmType {
	return m.addType(llvmType{code: llvmVoid})
}

func (m *llvmModule) vector(elem *llvmType, count uint64) *llvmType {
	return m.addType(llvmType{code: llvmVector, count: count, elem: elem})
}

func (m *llvmModule) array(elem *llvmType, count uint64) *llvmType {
	return m.addType(llvmType{code: llvmArray, count: count, elem: elem})
}

func (m *llvmModule) pointer(elem *llvmType, addressSpace uint64) *llvmType {
	return m.addType(llvmType{code: llvmPointer, count: addressSpace, elem: elem})
}

func (m *llvmModule) structure(packed bool, fields ...*llvmType) *llvmType {
	flag := uint64(0)
	if packed {
		flag = 1
	}
	return m.addType(llvmType{code: llvmStruct, count: flag, fields: fields})
}

func (m *llvmModule) declare(name string, result *llvmType, params []*llvmType) *llvmValue {
	t := m.addType(llvmType{code: llvmFunction, fields: append([]*llvmType{result}, params...)})
	for _, decl := range m.functions {
		if decl.name == name && decl.value.typ.elem == t {
			return decl.value
		}
	}
	v := &llvmValue{typ: m.pointer(t, 0)}
	m.functions = append(m.functions, llvmFunctionDecl{name: name, value: v})
	return v
}

func (m *llvmModule) constant(t *llvmType, code, value uint64, elements ...*llvmValue) *llvmValue {
	for _, c := range m.constants {
		if c.value.typ == t && c.code == code && c.bits == value && slices.Equal(c.elements, elements) {
			return c.value
		}
	}
	v := &llvmValue{typ: t}
	m.constants = append(m.constants, llvmConstant{value: v, code: code, bits: value, elements: elements})
	return v
}

func (m *llvmModule) int32(n uint32) *llvmValue {
	return m.constant(m.integer(32), llvmIntConstant, uint64(n))
}

func (m *llvmModule) bool(b bool) *llvmValue {
	if b {
		return m.constant(m.integer(1), llvmIntConstant, 1)
	}
	return m.constant(m.integer(1), llvmNull, 0)
}

func (m *llvmModule) floatBits(n uint32) *llvmValue {
	return m.constant(m.float(), llvmFloatConstant, uint64(n))
}

func (m *llvmModule) undef(t *llvmType) *llvmValue { return m.constant(t, llvmUndef, 0) }
func (m *llvmModule) zero(t *llvmType) *llvmValue  { return m.constant(t, llvmNull, 0) }

func (m *llvmModule) instruction(code uint64, t *llvmType, args ...llvmOperand) *llvmValue {
	inst := &llvmInstruction{code: code, operands: args}
	if t != nil && t.code != llvmVoid {
		inst.value = &llvmValue{typ: t}
	}
	m.body = append(m.body, inst)
	return inst.value
}

func (m *llvmModule) binary(op uint64, a, b *llvmValue) *llvmValue {
	if isFloat(a.typ) {
		return m.instruction(llvmBinOp, a.typ, typed(a), ref(b), imm(op), imm(fastMath))
	}
	return m.instruction(llvmBinOp, a.typ, typed(a), ref(b), imm(op))
}

// isFloat reports whether t is a floating-point scalar or vector.
func isFloat(t *llvmType) bool {
	return t.code == llvmFloat || (t.code == llvmVector && t.elem.code == llvmFloat)
}

func (m *llvmModule) cast(op uint64, t *llvmType, a *llvmValue) *llvmValue {
	if a.typ == t {
		return a
	}
	return m.instruction(llvmCast, t, typed(a), imm(t.id), imm(op))
}

func (m *llvmModule) extract(a *llvmValue, index uint64) *llvmValue {
	switch a.typ.code {
	case llvmVector:
		return m.instruction(llvmExtractElement, a.typ.elem, typed(a), typed(m.int32(uint32(index))))
	case llvmArray:
		return m.instruction(llvmExtractValue, a.typ.elem, typed(a), imm(index))
	default:
		return m.instruction(llvmExtractValue, a.typ.fields[index], typed(a), imm(index))
	}
}

func (m *llvmModule) insert(a, element *llvmValue, index uint64) *llvmValue {
	if a.typ.code == llvmVector {
		return m.instruction(llvmInsertElement, a.typ, typed(a), typed(element), typed(m.int32(uint32(index))))
	}
	return m.instruction(llvmInsertValue, a.typ, typed(a), typed(element), imm(index))
}

func (m *llvmModule) shuffle(t *llvmType, a, b *llvmValue, lanes []uint32) *llvmValue {
	identity := t == a.typ
	for i, lane := range lanes {
		identity = identity && lane == uint32(i)
	}
	if identity {
		return a
	}
	int32 := m.integer(32)
	mask := make([]*llvmValue, 0, len(lanes))
	for _, lane := range lanes {
		if lane == ^uint32(0) {
			mask = append(mask, m.undef(int32))
		} else {
			mask = append(mask, m.int32(lane))
		}
	}
	vector := m.constant(m.vector(int32, t.count), llvmAggregate, 0, mask...)
	return m.instruction(llvmShuffle, t, typed(a), ref(b), typed(vector))
}

func (m *llvmModule) splat(t *llvmType, scalar *llvmValue) *llvmValue {
	if t == scalar.typ {
		return scalar
	}
	a := m.insert(m.undef(t), scalar, 0)
	mask := m.zero(m.vector(m.integer(32), t.count))
	return m.instruction(llvmShuffle, t, typed(a), ref(m.undef(t)), typed(mask))
}

func (m *llvmModule) alloca(t *llvmType) *llvmValue {
	count := m.int32(1)
	// The explicit type flag distinguishes the allocated type from its pointer.
	return m.instruction(llvmAlloca, m.pointer(t, 0), imm(t.id), imm(count.typ.id), absolute(count), imm(1<<6|3))
}

func (m *llvmModule) load(pointer *llvmValue, alignment uint64) *llvmValue {
	t := pointer.typ.elem
	return m.instruction(llvmLoad, t, typed(pointer), imm(t.id), imm(uint64(bits.Len64(alignment))), imm(0))
}

func (m *llvmModule) store(pointer, value *llvmValue, alignment uint64) {
	m.instruction(llvmStore, nil, typed(pointer), typed(value), imm(uint64(bits.Len64(alignment))), imm(0))
}

func (m *llvmModule) gep(pointer *llvmValue, t *llvmType, indices ...*llvmValue) *llvmValue {
	args := []llvmOperand{imm(0), imm(pointer.typ.elem.id), typed(pointer)}
	for _, index := range indices {
		args = append(args, typed(index))
	}
	return m.instruction(llvmGEP, m.pointer(t, pointer.typ.count), args...)
}

func (m *llvmModule) call(name string, t *llvmType, args ...*llvmValue) *llvmValue {
	params := make([]*llvmType, 0, len(args))
	for _, arg := range args {
		params = append(params, arg.typ)
	}
	fn := m.declare(name, t, params)
	ops := []llvmOperand{imm(0), imm(callExplicitType)}
	if isFloat(t) {
		ops = []llvmOperand{imm(0), imm(callExplicitType | callFastMath), imm(fastMath)}
	}
	ops = append(ops, imm(fn.typ.elem.id), typed(fn))
	for _, arg := range args {
		ops = append(ops, ref(arg))
	}
	return m.instruction(llvmCall, t, ops...)
}

func rotateSigned(n int64) uint64 {
	if n < 0 {
		return uint64(-n)<<1 | 1
	}
	return uint64(n) << 1
}

func (m *llvmModule) assignIDs() {
	var next uint64
	for _, fn := range m.functions {
		fn.value.id = next
		next++
	}
	for _, c := range m.constants {
		c.value.id = next
		next++
	}
	for _, arg := range m.params {
		arg.id = next
		next++
	}
	for _, op := range m.body {
		if op.value != nil {
			op.value.id = next
			next++
		}
	}
}

func (m *llvmModule) writeTypes(w *bitstream) {
	w.block(blockTypes, func() {
		w.record(typeEntries, uint64(len(m.types)))
		for _, t := range m.types {
			switch t.code {
			case llvmVoid, llvmFloat:
				w.record(t.code)
			case llvmInteger:
				w.record(t.code, t.count)
			case llvmPointer:
				w.record(t.code, t.elem.id, t.count)
			case llvmArray, llvmVector:
				w.record(t.code, t.count, t.elem.id)
			case llvmStruct, llvmFunction:
				operands := []uint64{t.count}
				for _, field := range t.fields {
					operands = append(operands, field.id)
				}
				w.record(t.code, operands...)
			case llvmOpaque:
				w.stringRecord(llvmStructName, t.name)
				w.record(llvmOpaque, 0)
			}
		}
	})
}

func (m *llvmModule) writeConstants(w *bitstream) {
	w.block(blockConstants, func() {
		var lastType *llvmType
		for _, c := range m.constants {
			if lastType != c.value.typ {
				lastType = c.value.typ
				w.record(constantsType, lastType.id)
			}
			switch c.code {
			case llvmNull, llvmUndef:
				w.record(c.code)
			case llvmIntConstant:
				shift := 64 - c.value.typ.count
				n := int64(c.bits<<shift) >> shift
				w.record(c.code, rotateSigned(n))
			case llvmFloatConstant:
				w.record(c.code, c.bits)
			case llvmAggregate:
				values := make([]uint64, 0, len(c.elements))
				for _, field := range c.elements {
					values = append(values, field.id)
				}
				w.record(c.code, values...)
			}
		}
	})
}

func (m *llvmModule) writeFunction(w *bitstream) {
	w.block(blockFunction, func() {
		w.record(functionBlocks, m.blocks)
		// Version 1 LLVM records use the next SSA ID for relative operands.
		next := uint64(len(m.functions) + len(m.constants) + len(m.params))
		var words []uint64
		for _, op := range m.body {
			words = words[:0]
			for _, operand := range op.operands {
				switch operand.kind {
				case operandLiteral:
					words = append(words, operand.number)
				case operandAbsolute:
					words = append(words, operand.value.id)
				case operandSignedRelative:
					words = append(words, rotateSigned(int64(next)-int64(operand.value.id)))
				default:
					words = append(words, uint64(uint32(next-operand.value.id)))
					if operand.kind == operandTypedRelative && operand.value.id >= next {
						words = append(words, operand.value.typ.id)
					}
				}
			}
			w.record(op.code, words...)
			if op.value != nil {
				next++
			}
		}
	})
}
