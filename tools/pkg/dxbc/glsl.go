// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import (
	"fmt"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
)

// Constants of the expansions that fxc emits for HLSL intrinsics.
const (
	bitsOne      = 0x3f800000
	bitsLog2E    = 0x3fb8aa3b // 1.442695
	bitsLn2      = 0x3f317218 // 0.693147
	bitsHalfPi   = 0x3fc90fdb // 1.570796
	bitsAtanC0   = 0x3caaae5f // 0.020835
	bitsAtanC1   = 0xbdae5a36 // -0.085133
	bitsAtanC2   = 0x3e3876e2 // 0.180141
	bitsAtanC3   = 0xbea91d04 // -0.330299
	bitsAtanC4   = 0x3f7ff738 // 0.999866
	bitsDegToRad = 0x3c8efa35 // 0.0174533
	bitsRadToDeg = 0x42652ee1 // 57.2958
	bitsMinusTwo = 0xc0000000
	bitsThree    = 0x40400000
	bitsZero     = 0
)

func (l *lowerer) lowerGLSL(i spirv.Instruction) error {
	a := i.Args
	vs, err := l.values2(i, a[4:]...)
	if err != nil {
		return err
	}
	t := l.m.Type(a[0])
	if t == nil {
		return i.Errorf("invalid result type")
	}
	n := t.Size
	arg := func(k int) []comp {
		if k >= len(vs) {
			return nil
		}
		return vs[k].comps
	}
	x, y, z := arg(0), arg(1), arg(2)
	need := func(count int) bool {
		if len(vs) != count {
			return false
		}
		for _, v := range vs {
			if len(v.comps) != len(vs[0].comps) {
				return false
			}
		}
		return true
	}
	imm := func(bits uint32) []comp {
		return splat(immediate(bits), n)
	}
	unary := map[uint32]opcode{
		spirv.GLSLstd450Round: opcRoundNe, spirv.GLSLstd450RoundEven: opcRoundNe, spirv.GLSLstd450Trunc: opcRoundZ, spirv.GLSLstd450Floor: opcRoundNi,
		spirv.GLSLstd450Ceil: opcRoundPi, spirv.GLSLstd450Fract: opcFrc, spirv.GLSLstd450Exp2: opcExp, spirv.GLSLstd450Log2: opcLog, spirv.GLSLstd450Sqrt: opcSqrt,
		spirv.GLSLstd450InverseSqrt: opcRsq,
	}
	binary := map[uint32]opcode{
		spirv.GLSLstd450FMin: opcMin, spirv.GLSLstd450NMin: opcMin, spirv.GLSLstd450UMin: opcUmin, spirv.GLSLstd450SMin: opcImin,
		spirv.GLSLstd450FMax: opcMax, spirv.GLSLstd450NMax: opcMax, spirv.GLSLstd450UMax: opcUmax, spirv.GLSLstd450SMax: opcImax,
	}
	op := a[3]
	var cs []comp
	switch {
	case unary[op] != 0 && need(1):
		cs = l.alu(unary[op], n, src(x))
	case binary[op] != 0 && need(2):
		cs = l.alu(binary[op], n, src(x), src(y))
	case op == spirv.GLSLstd450FAbs && need(1):
		cs = l.alu(opcMov, n, absArg(x))
	case op == spirv.GLSLstd450SAbs && need(1):
		cs = l.alu(opcImax, n, ineg(x), src(x))
	case (op == spirv.GLSLstd450FSign || op == spirv.GLSLstd450Normalize && n == 1) && need(1):
		// spirv-cross writes sign(x) for the Normalize of a scalar, which
		// gives 0 for 0.
		p := l.alu(opcLt, n, src(imm(bitsZero)), src(x))
		q := l.alu(opcLt, n, src(x), src(imm(bitsZero)))
		cs = l.alu(opcItof, n, src(l.alu(opcIadd, n, ineg(p), src(q))))
	case op == spirv.GLSLstd450SSign && need(1):
		p := l.alu(opcIlt, n, src(imm(0)), src(x))
		q := l.alu(opcIlt, n, src(x), src(imm(0)))
		cs = l.alu(opcIadd, n, ineg(p), src(q))
	case op == spirv.GLSLstd450Radians && need(1):
		cs = l.alu(opcMul, n, src(x), src(imm(bitsDegToRad)))
	case op == spirv.GLSLstd450Degrees && need(1):
		cs = l.alu(opcMul, n, src(x), src(imm(bitsRadToDeg)))
	case (op == spirv.GLSLstd450Sin || op == spirv.GLSLstd450Cos || op == spirv.GLSLstd450Tan) && need(1):
		// NOTE: One sincos computes both results, and dead code elimination
		// removes the result that no instruction reads.
		both := l.pure(fmt.Sprint("sincos", x), func() []comp {
			sin, cos := l.newTemp(), l.newTemp()
			mask := uint8(1<<n - 1)
			dsts := []operand{dstOperand(fileTemp, sin, mask), dstOperand(fileTemp, cos, mask)}
			l.emit(instr{op: opcSincos, dsts: dsts, srcs: []operand{l.source(src(x), positions(n))}})
			return append(tempComps(sin, n), tempComps(cos, n)...)
		})
		switch op {
		case spirv.GLSLstd450Sin:
			cs = both[:n]
		case spirv.GLSLstd450Cos:
			cs = both[n:]
		default:
			cs = l.alu(opcDiv, n, src(both[:n]), src(both[n:]))
		}
	case op == spirv.GLSLstd450Atan && need(1):
		cs = l.atan(x)
	case op == spirv.GLSLstd450Pow && need(2):
		e := l.alu(opcLog, n, src(x))
		cs = l.alu(opcExp, n, src(l.alu(opcMul, n, src(e), src(y))))
	case op == spirv.GLSLstd450Exp && need(1):
		cs = l.alu(opcExp, n, src(l.alu(opcMul, n, src(x), src(imm(bitsLog2E)))))
	case op == spirv.GLSLstd450Log && need(1):
		cs = l.alu(opcMul, n, src(l.alu(opcLog, n, src(x))), src(imm(bitsLn2)))
	case (op == spirv.GLSLstd450FClamp || op == spirv.GLSLstd450NClamp) && need(3):
		if isConstant(y, bitsZero) && isConstant(z, bitsOne) {
			cs = l.aluControl(opcMov, opcSaturateBit, n, src(x))
		} else {
			cs = l.alu(opcMin, n, src(l.alu(opcMax, n, src(x), src(y))), src(z))
		}
	case op == spirv.GLSLstd450UClamp && need(3):
		cs = l.alu(opcUmin, n, src(l.alu(opcUmax, n, src(x), src(y))), src(z))
	case op == spirv.GLSLstd450SClamp && need(3):
		cs = l.alu(opcImin, n, src(l.alu(opcImax, n, src(x), src(y))), src(z))
	case op == spirv.GLSLstd450FMix && need(3):
		d := l.alu(opcAdd, n, neg(x), src(y))
		cs = l.alu(opcMad, n, src(z), src(d), src(x))
	case op == spirv.GLSLstd450Step && need(2):
		cs = l.alu(opcAnd, n, src(l.alu(opcGe, n, src(y), src(x))), src(imm(bitsOne)))
	case op == spirv.GLSLstd450SmoothStep && need(3):
		r := l.alu(opcAdd, n, neg(x), src(y))
		d := l.alu(opcAdd, n, src(z), neg(x))
		r = l.alu(opcDiv, n, src(imm(bitsOne)), src(r))
		r = l.aluControl(opcMul, opcSaturateBit, n, src(r), src(d))
		d = l.alu(opcMad, n, src(r), src(imm(bitsMinusTwo)), src(imm(bitsThree)))
		r = l.alu(opcMul, n, src(r), src(r))
		cs = l.alu(opcMul, n, src(r), src(d))
	case op == spirv.GLSLstd450Fma && need(3):
		cs = l.alu(opcMad, n, src(x), src(y), src(z))
	case op == spirv.GLSLstd450Length && need(1):
		cs = l.length(x)
	case op == spirv.GLSLstd450Distance && need(2):
		cs = l.length(l.alu(opcAdd, len(x), src(x), neg(y)))
	case op == spirv.GLSLstd450Cross && need(2) && n == 3:
		swizzle := func(v []comp, a, b, c int) []comp { return []comp{v[a], v[b], v[c]} }
		p := l.alu(opcMul, 3, src(swizzle(x, 2, 0, 1)), src(swizzle(y, 1, 2, 0)))
		cs = l.alu(opcMad, 3, src(swizzle(x, 1, 2, 0)), src(swizzle(y, 2, 0, 1)), neg(p))
	case op == spirv.GLSLstd450Normalize && need(1):
		r := l.alu(opcRsq, 1, src(l.dotValue(x, x)))
		cs = l.alu(opcMul, n, src(splat(r[0], n)), src(x))
	case op == spirv.GLSLstd450Reflect && need(2):
		d := l.dotValue(y, x)
		d = l.alu(opcAdd, 1, src(d), src(d))
		cs = l.alu(opcMad, n, src(y), neg(splat(d[0], n)), src(x))
	default:
		return i.Errorf("unsupported GLSL.std.450 instruction %d", op)
	}
	return l.define(i, a[0], a[1], cs)
}

func isConstant(cs []comp, bits uint32) bool {
	for _, c := range cs {
		if c.file != fileImmediate || c.imm != bits {
			return false
		}
	}
	return true
}

func (l *lowerer) length(x []comp) []comp {
	if len(x) == 1 {
		return l.alu(opcMov, 1, absArg(x))
	}
	return l.alu(opcSqrt, 1, src(l.dotValue(x, x)))
}

// atan evaluates the polynomial approximation that fxc emits for atan.
func (l *lowerer) atan(x []comp) []comp {
	n := len(x)
	imm := func(bits uint32) arg { return src(splat(immediate(bits), n)) }
	a := l.alu(opcMin, n, absArg(x), imm(bitsOne))
	b := l.alu(opcMax, n, absArg(x), imm(bitsOne))
	b = l.alu(opcDiv, n, imm(bitsOne), src(b))
	a = l.alu(opcMul, n, src(b), src(a))
	s := l.alu(opcMul, n, src(a), src(a))
	p := l.alu(opcMad, n, src(s), imm(bitsAtanC0), imm(bitsAtanC1))
	p = l.alu(opcMad, n, src(s), src(p), imm(bitsAtanC2))
	p = l.alu(opcMad, n, src(s), src(p), imm(bitsAtanC3))
	p = l.alu(opcMad, n, src(s), src(p), imm(bitsAtanC4))
	q := l.alu(opcMul, n, src(p), src(a))
	big := l.alu(opcLt, n, imm(bitsOne), absArg(x))
	q = l.alu(opcMad, n, src(q), imm(bitsMinusTwo), imm(bitsHalfPi))
	q = l.alu(opcAnd, n, src(big), src(q))
	a = l.alu(opcMad, n, src(a), src(p), src(q))
	m := l.alu(opcMin, n, src(x), imm(bitsOne))
	m = l.alu(opcLt, n, src(m), neg(m))
	return l.alu(opcMovc, n, src(m), neg(a), src(a))
}
