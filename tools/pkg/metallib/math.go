// Copyright mogemimi. Distributed under the MIT license.

package metallib

import (
	"fmt"
	"math"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
)

var integerBinary = map[uint32]uint64{
	spirv.OpIAdd:                 llvmAdd,
	spirv.OpISub:                 llvmSub,
	spirv.OpIMul:                 llvmMul,
	spirv.OpUDiv:                 llvmUDiv,
	spirv.OpSDiv:                 llvmSDiv,
	spirv.OpUMod:                 llvmURem,
	spirv.OpSRem:                 llvmSRem,
	spirv.OpShiftLeftLogical:     llvmShl,
	spirv.OpShiftRightLogical:    llvmLShr,
	spirv.OpShiftRightArithmetic: llvmAShr,
	spirv.OpBitwiseAnd:           llvmAnd,
	spirv.OpBitwiseOr:            llvmOr,
	spirv.OpBitwiseXor:           llvmXor,
	spirv.OpLogicalAnd:           llvmAnd,
	spirv.OpLogicalOr:            llvmOr,
}

var floatBinary = map[uint32]uint64{
	spirv.OpFAdd: llvmAdd, spirv.OpFSub: llvmSub, spirv.OpFMul: llvmMul, spirv.OpFDiv: llvmSDiv,
}

var comparisons = map[uint32]uint64{
	spirv.OpFOrdEqual:              fcmpOEQ,
	spirv.OpFOrdGreaterThan:        fcmpOGT,
	spirv.OpFOrdGreaterThanEqual:   fcmpOGE,
	spirv.OpFOrdLessThan:           fcmpOLT,
	spirv.OpFOrdLessThanEqual:      fcmpOLE,
	spirv.OpFOrdNotEqual:           fcmpONE,
	spirv.OpFUnordEqual:            fcmpUEQ,
	spirv.OpFUnordGreaterThan:      fcmpUGT,
	spirv.OpFUnordGreaterThanEqual: fcmpUGE,
	spirv.OpFUnordLessThan:         fcmpULT,
	spirv.OpFUnordLessThanEqual:    fcmpULE,
	spirv.OpFUnordNotEqual:         fcmpUNE,
	spirv.OpIEqual:                 icmpEQ,
	spirv.OpINotEqual:              icmpNE,
	spirv.OpLogicalEqual:           icmpEQ,
	spirv.OpLogicalNotEqual:        icmpNE,
	spirv.OpUGreaterThan:           icmpUGT,
	spirv.OpUGreaterThanEqual:      icmpUGE,
	spirv.OpULessThan:              icmpULT,
	spirv.OpULessThanEqual:         icmpULE,
	spirv.OpSGreaterThan:           icmpSGT,
	spirv.OpSGreaterThanEqual:      icmpSGE,
	spirv.OpSLessThan:              icmpSLT,
	spirv.OpSLessThanEqual:         icmpSLE,
}

func scalarType(t *llvmType) *llvmType {
	if t.code == llvmVector {
		return t.elem
	}
	return t
}

func (m *llvmModule) compare(predicate uint64, x, y *llvmValue) *llvmValue {
	t := m.integer(1)
	if x.typ.code == llvmVector {
		t = m.vector(t, x.typ.count)
	}
	if isFloat(x.typ) {
		return m.instruction(llvmCompare, t, typed(x), ref(y), imm(predicate), imm(fastMath))
	}
	return m.instruction(llvmCompare, t, typed(x), ref(y), imm(predicate))
}

// selectValue selects onTrue or onFalse by condition, with the fast-math flags
// that the Metal compiler gives the selection that spirv-cross writes in MSL.
// A scalar becomes c ? a : b with every flag. A vector with a scalar condition
// becomes c ? a : b without flags. A vector with a vector condition becomes
// select(), which keeps NaNs and infinities.
func (m *llvmModule) selectValue(condition, onTrue, onFalse *llvmValue) *llvmValue {
	t := onTrue.typ
	switch {
	case t.code == llvmFloat:
		return m.instruction(llvmSelect, t, typed(onTrue), ref(onFalse), typed(condition), imm(fastMath))
	case isFloatVector(t) && condition.typ.code == llvmVector:
		flags := uint64(fastMath &^ (fastMathNoNaNs | fastMathNoInfs))
		return m.instruction(llvmSelect, t, typed(onTrue), ref(onFalse), typed(condition), imm(flags))
	}
	return m.instruction(llvmSelect, t, typed(onTrue), ref(onFalse), typed(condition))
}

func (l *lowerer) numeric(i spirv.Instruction, t *spirv.Type) (*llvmValue, error) {
	invalid := func() error { return i.Errorf("invalid operands") }
	dst := l.irType(t)
	if dst == nil || len(i.Args) < 3 {
		return nil, invalid()
	}
	a, err := l.operands(i, i.Args[2:])
	if err != nil {
		return nil, err
	}
	m := l.ir
	scalar := scalarType(dst)
	if op, ok := floatBinary[i.Op]; ok {
		if len(a) == 2 && scalar.code == llvmFloat && a[0].typ == dst && a[1].typ == dst {
			return m.binary(op, a[0], a[1]), nil
		}
		return nil, invalid()
	}
	if op, ok := integerBinary[i.Op]; ok {
		if len(a) == 2 && scalar.code == llvmInteger && a[0].typ == dst && a[1].typ == dst {
			return m.binary(op, a[0], a[1]), nil
		}
		return nil, invalid()
	}
	if predicate, ok := comparisons[i.Op]; ok {
		if len(a) == 2 && a[0].typ == a[1].typ && scalar == m.integer(1) {
			src := scalarType(a[0].typ)
			if (predicate < icmpEQ && src.code == llvmFloat) || (predicate >= icmpEQ && src.code == llvmInteger) {
				return m.compare(predicate, a[0], a[1]), nil
			}
		}
		return nil, invalid()
	}
	switch i.Op {
	case spirv.OpFNegate, spirv.OpSNegate, spirv.OpNot, spirv.OpLogicalNot:
		if len(a) != 1 || a[0].typ != dst {
			return nil, invalid()
		}
		if i.Op == spirv.OpFNegate && scalar.code == llvmFloat {
			return m.instruction(llvmUnary, dst, typed(a[0]), imm(0), imm(fastMath)), nil // fneg
		}
		if scalar.code == llvmInteger {
			if i.Op == spirv.OpSNegate {
				return m.binary(llvmSub, m.zero(dst), a[0]), nil
			}
			if i.Op == spirv.OpLogicalNot && scalar.count == 1 {
				return m.binary(llvmXor, a[0], m.splat(dst, m.bool(true))), nil
			}
			if i.Op == spirv.OpNot && scalar.count == 32 {
				return m.binary(llvmXor, a[0], m.splat(dst, m.int32(math.MaxUint32))), nil
			}
		}
	case spirv.OpConvertFToU, spirv.OpConvertFToS, spirv.OpConvertSToF, spirv.OpConvertUToF, spirv.OpBitcast:
		if len(a) == 1 && isNumeric(t) && (a[0].typ.code == llvmInteger || a[0].typ.code == llvmFloat || a[0].typ.code == llvmVector) {
			return l.convert(i.Op, dst, a[0]), nil
		}
	case spirv.OpSelect:
		if len(a) == 3 && a[1].typ == dst && a[2].typ == dst &&
			(a[0].typ == m.integer(1) || (dst.code == llvmVector && a[0].typ == m.vector(m.integer(1), dst.count))) {
			return m.selectValue(a[0], a[1], a[2]), nil
		}
	case spirv.OpAny, spirv.OpAll:
		if len(a) != 1 || dst != m.integer(1) || a[0].typ.code != llvmVector || a[0].typ.elem != dst {
			return nil, invalid()
		}
		op := uint64(llvmOr)
		if i.Op == spirv.OpAll {
			op = llvmAnd
		}
		v := m.extract(a[0], 0)
		for index := uint64(1); index < a[0].typ.count; index++ {
			v = m.binary(op, v, m.extract(a[0], index))
		}
		return v, nil
	case spirv.OpVectorTimesScalar:
		if len(a) == 2 && dst.code == llvmVector && dst.elem == m.float() && a[0].typ == dst && a[1].typ == dst.elem {
			return m.binary(llvmMul, a[0], m.splat(dst, a[1])), nil
		}
	case spirv.OpIsNan, spirv.OpIsInf:
		if len(a) != 1 || !isFloat(a[0].typ) {
			return nil, invalid()
		}
		bits, result := m.integer(32), m.integer(1)
		if a[0].typ.code == llvmVector {
			bits, result = m.vector(bits, a[0].typ.count), m.vector(result, a[0].typ.count)
		}
		if dst != result {
			return nil, invalid()
		}
		// Compare the bits as integers, as the Metal compiler does, because
		// the fast-math flags let the GPU compiler assume that floating-point
		// operations read and produce no NaN or infinity.
		magnitude := m.binary(llvmAnd, m.cast(llvmBitcast, bits, a[0]), m.splat(bits, m.int32(0x7fffffff)))
		infinity := m.splat(bits, m.int32(0x7f800000))
		if i.Op == spirv.OpIsNan {
			return m.compare(icmpUGT, magnitude, infinity), nil
		}
		return m.compare(icmpEQ, magnitude, infinity), nil
	case spirv.OpDot:
		if len(a) == 2 && dst == m.float() && a[0].typ == a[1].typ && isFloatVector(a[0].typ) {
			return m.dot(a[0], a[1]), nil
		}
	case spirv.OpMatrixTimesScalar, spirv.OpVectorTimesMatrix, spirv.OpMatrixTimesVector, spirv.OpMatrixTimesMatrix:
		if len(a) == 2 {
			return l.matrix(i.Op, dst, a[0], a[1]), nil
		}
	case spirv.OpDPdx, spirv.OpDPdy, spirv.OpFwidth:
		if len(a) != 1 || a[0].typ != dst || scalar != m.float() {
			return nil, invalid()
		}
		suffix := floatSuffix(dst)
		switch i.Op {
		case spirv.OpDPdx:
			return m.call("air.dfdx."+suffix, dst, a[0]), nil
		case spirv.OpDPdy:
			return m.call("air.dfdy."+suffix, dst, a[0]), nil
		default:
			dx := m.call("air.dfdx."+suffix, dst, a[0])
			dy := m.call("air.dfdy."+suffix, dst, a[0])
			return m.binary(llvmAdd, m.call("air.fast_fabs."+suffix, dst, dx), m.call("air.fast_fabs."+suffix, dst, dy)), nil
		}
	default:
		return nil, i.Errorf("unsupported instruction")
	}
	return nil, invalid()
}

// isNumeric reports whether t is an integer or floating-point scalar or vector.
func isNumeric(t *spirv.Type) bool {
	op := t.Scalar().Op
	return op == spirv.OpTypeFloat || op == spirv.OpTypeInt
}

func (l *lowerer) convert(op uint32, dst *llvmType, a *llvmValue) *llvmValue {
	dstVector, srcVector := dst.code == llvmVector, a.typ.code == llvmVector
	dest, source := scalarType(dst), scalarType(a.typ)
	if dstVector != srcVector || (dstVector && dst.count != a.typ.count) ||
		(source.code == llvmInteger && source.count != 32) {
		return nil
	}
	if op == spirv.OpBitcast {
		return l.ir.cast(llvmBitcast, dst, a)
	}
	if dest.code == llvmFloat && source.code == llvmInteger && (op == spirv.OpConvertSToF || op == spirv.OpConvertUToF) {
		sign := "u"
		if op == spirv.OpConvertSToF {
			sign = "s"
		}
		return l.ir.call("air.convert.f."+floatSuffix(dst)+"."+sign+"."+intSuffix(a.typ), dst, a)
	}
	if dest.code == llvmInteger && source.code == llvmFloat && (op == spirv.OpConvertFToS || op == spirv.OpConvertFToU) {
		sign := "u"
		if op == spirv.OpConvertFToS {
			sign = "s"
		}
		return l.ir.call("air.convert."+sign+"."+intSuffix(dst)+".f."+floatSuffix(a.typ), dst, a)
	}
	return nil
}

func isFloatVector(t *llvmType) bool {
	return t.code == llvmVector && t.elem.code == llvmFloat
}

func isFloatMatrix(t *llvmType) bool {
	return t.code == llvmArray && isFloatVector(t.elem)
}

func floatSuffix(t *llvmType) string {
	if t.code == llvmVector {
		return fmt.Sprintf("v%df32", t.count)
	}
	return "f32"
}

func intSuffix(t *llvmType) string {
	if t.code == llvmVector {
		return fmt.Sprintf("v%di%d", t.count, t.elem.count)
	}
	return fmt.Sprintf("i%d", t.count)
}

func (m *llvmModule) dot(a, b *llvmValue) *llvmValue {
	return m.call("air.dot."+floatSuffix(a.typ), m.float(), a, b)
}

func (m *llvmModule) matrixTimesVector(t *llvmType, matrix, vector *llvmValue) *llvmValue {
	var columns []*llvmValue
	for i := range matrix.typ.count {
		columns = append(columns, m.extract(matrix, i))
	}
	result := m.undef(t)
	for row := range t.count {
		v := m.undef(vector.typ)
		for i, column := range columns {
			v = m.insert(v, m.extract(column, row), uint64(i))
		}
		result = m.insert(result, m.dot(v, vector), row)
	}
	return result
}

func (l *lowerer) matrix(op uint32, t *llvmType, a, b *llvmValue) *llvmValue {
	m := l.ir
	switch op {
	case spirv.OpMatrixTimesScalar:
		if !isFloatMatrix(t) || a.typ != t || b.typ != m.float() {
			return nil
		}
		result := m.undef(t)
		factor := m.splat(t.elem, b)
		for i := range t.count {
			result = m.insert(result, m.binary(llvmMul, m.extract(a, i), factor), i)
		}
		return result
	case spirv.OpVectorTimesMatrix:
		if !isFloatVector(t) || !isFloatMatrix(b.typ) || a.typ != b.typ.elem || t.count != b.typ.count {
			return nil
		}
		result := m.undef(t)
		for i := range t.count {
			result = m.insert(result, m.dot(a, m.extract(b, i)), i)
		}
		return result
	case spirv.OpMatrixTimesVector:
		if !isFloatMatrix(a.typ) || !isFloatVector(b.typ) || a.typ.elem != t || a.typ.count != b.typ.count {
			return nil
		}
		return m.matrixTimesVector(t, a, b)
	case spirv.OpMatrixTimesMatrix:
		if !isFloatMatrix(t) || !isFloatMatrix(a.typ) || !isFloatMatrix(b.typ) ||
			a.typ.elem != t.elem || a.typ.count != b.typ.elem.count || t.count != b.typ.count {
			return nil
		}
		result := m.undef(t)
		for i := range t.count {
			result = m.insert(result, m.matrixTimesVector(t.elem, a, m.extract(b, i)), i)
		}
		return result
	}
	return nil
}
