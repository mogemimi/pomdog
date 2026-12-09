// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import "math"

// foldComponent evaluates one component of a component-wise instruction
// without emitting it, when its operands make the result an immediate or one
// of its operands. Like fxc, it treats 0 * x as 0 for every x. It leaves
// results that would be NaN, infinite, or denormal to the GPU, which flushes
// denormals to zero.
func foldComponent(op opcode, control uint32, args []arg, k int) (comp, bool) {
	vals := make([]uint32, len(args))
	imms := make([]bool, len(args))
	all := true
	for i, a := range args {
		c := a.comps[k]
		if c.file == fileImmediate {
			vals[i], imms[i] = applyModifier(c.imm, a.modifier, a.integer), true
		}
		all = all && imms[i]
	}
	// alias returns operand i as the result, which needs no instruction
	// unless a modifier applies to a register.
	alias := func(i int) (comp, bool) {
		if imms[i] {
			return immediate(vals[i]), true
		}
		if args[i].modifier != 0 {
			return comp{}, false
		}
		return args[i].comps[k], true
	}
	isFloat := func(i int, f float32) bool {
		return imms[i] && math.Float32frombits(vals[i]) == f
	}
	if control&opcSaturateBit != 0 {
		if !all || control != opcSaturateBit {
			return comp{}, false
		}
		bits, ok := evaluate(op, vals)
		if !ok {
			return comp{}, false
		}
		return immediate(saturate(bits)), true
	}
	if control != 0 {
		return comp{}, false
	}
	switch op {
	case opcMov:
		return alias(0)
	case opcAdd:
		if isFloat(0, 0) {
			return alias(1)
		}
		if isFloat(1, 0) {
			return alias(0)
		}
	case opcMul:
		if isFloat(0, 0) || isFloat(1, 0) {
			return immediate(0), true
		}
		if isFloat(0, 1) {
			return alias(1)
		}
		if isFloat(1, 1) {
			return alias(0)
		}
	case opcMad:
		switch {
		case isFloat(0, 0) || isFloat(1, 0):
			return alias(2)
		case isFloat(0, 1) && isFloat(2, 0):
			return alias(1)
		case isFloat(1, 1) && isFloat(2, 0):
			return alias(0)
		}
	case opcDiv:
		if isFloat(1, 1) {
			return alias(0)
		}
	case opcMovc:
		if imms[0] {
			if vals[0] != 0 {
				return alias(1)
			}
			return alias(2)
		}
	case opcAnd:
		switch {
		case imms[0] && vals[0] == 0 || imms[1] && vals[1] == 0:
			return immediate(0), true
		case imms[0] && vals[0] == 0xffffffff:
			return alias(1)
		case imms[1] && vals[1] == 0xffffffff:
			return alias(0)
		}
	case opcOr:
		if imms[0] && vals[0] == 0 {
			return alias(1)
		}
		if imms[1] && vals[1] == 0 {
			return alias(0)
		}
	case opcIadd:
		if imms[0] && vals[0] == 0 {
			return alias(1)
		}
		if imms[1] && vals[1] == 0 {
			return alias(0)
		}
	}
	if !all {
		return comp{}, false
	}
	bits, ok := evaluate(op, vals)
	if !ok {
		return comp{}, false
	}
	return immediate(bits), true
}

// evaluate computes an instruction on immediate operands, as the GPU does.
func evaluate(op opcode, v []uint32) (uint32, bool) {
	f := func(i int) float32 { return math.Float32frombits(v[i]) }
	boolean := func(b bool) (uint32, bool) {
		if b {
			return 0xffffffff, true
		}
		return 0, true
	}
	for _, bits := range v {
		if isUnusualFloat(bits) && isFloatOp(op) {
			return 0, false
		}
	}
	var r float32
	switch op {
	case opcMov:
		return v[0], true
	case opcAdd:
		r = f(0) + f(1)
	case opcMul:
		r = f(0) * f(1)
	case opcDiv:
		r = f(0) / f(1)
	case opcMad:
		p := f(0) * f(1)
		if isUnusualFloat(math.Float32bits(p)) {
			return 0, false
		}
		r = p + f(2)
	case opcMin:
		r = min(f(0), f(1))
	case opcMax:
		r = max(f(0), f(1))
	case opcEq:
		return boolean(f(0) == f(1))
	case opcNe:
		return boolean(f(0) != f(1))
	case opcLt:
		return boolean(f(0) < f(1))
	case opcGe:
		return boolean(f(0) >= f(1))
	case opcItof:
		r = float32(int32(v[0]))
	case opcUtof:
		r = float32(v[0])
	case opcFtoi:
		if x := f(0); x >= -2147483648 && x < 2147483648 {
			return uint32(int32(x)), true
		}
		return 0, false
	case opcFtou:
		if x := f(0); x >= 0 && x < 4294967296 {
			return uint32(x), true
		}
		return 0, false
	case opcIadd:
		return v[0] + v[1], true
	case opcIneg:
		return -v[0], true
	case opcAnd:
		return v[0] & v[1], true
	case opcOr:
		return v[0] | v[1], true
	case opcXor:
		return v[0] ^ v[1], true
	case opcNot:
		return ^v[0], true
	case opcIshl:
		return v[0] << (v[1] & 31), true
	case opcIshr:
		return uint32(int32(v[0]) >> (v[1] & 31)), true
	case opcUshr:
		return v[0] >> (v[1] & 31), true
	case opcIeq:
		return boolean(v[0] == v[1])
	case opcIne:
		return boolean(v[0] != v[1])
	case opcIlt:
		return boolean(int32(v[0]) < int32(v[1]))
	case opcIge:
		return boolean(int32(v[0]) >= int32(v[1]))
	case opcUlt:
		return boolean(v[0] < v[1])
	case opcUge:
		return boolean(v[0] >= v[1])
	case opcImin:
		return uint32(min(int32(v[0]), int32(v[1]))), true
	case opcImax:
		return uint32(max(int32(v[0]), int32(v[1]))), true
	case opcUmin:
		return min(v[0], v[1]), true
	case opcUmax:
		return max(v[0], v[1]), true
	default:
		return 0, false
	}
	bits := math.Float32bits(r)
	if isUnusualFloat(bits) {
		return 0, false
	}
	return bits, true
}

// isFloatOp reports whether op reads floating-point operands.
func isFloatOp(op opcode) bool {
	switch op {
	case opcAdd, opcMul, opcMad, opcMin, opcMax, opcEq, opcNe, opcLt, opcGe, opcFtoi, opcFtou, opcDiv:
		return true
	}
	return false
}

// isUnusualFloat reports NaN, infinities, and denormals.
func isUnusualFloat(bits uint32) bool {
	exponent := bits >> 23 & 0xff
	return exponent == 0xff || exponent == 0 && bits&0x7fffff != 0
}

func saturate(bits uint32) uint32 {
	switch f := math.Float32frombits(bits); {
	case f > 1:
		return math.Float32bits(1)
	case f > 0:
		return bits
	}
	return 0
}
