// Copyright mogemimi. Distributed under the MIT license.

package metallib

import (
	"math"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
)

type glslIntrinsic struct {
	air   string
	arity int
}

// floatIntrinsics maps GLSL.std.450 instructions to the AIR functions that
// Metal emits for the MSL of spirv-cross with fast math. NMin, NMax, and
// NClamp follow --relax-nan-checks.
var floatIntrinsics = map[uint32]glslIntrinsic{
	spirv.GLSLstd450Round: {"fast_round", 1}, spirv.GLSLstd450RoundEven: {"fast_rint", 1}, spirv.GLSLstd450Trunc: {"fast_trunc", 1},
	spirv.GLSLstd450FAbs: {"fast_fabs", 1}, spirv.GLSLstd450FSign: {"sign", 1},
	spirv.GLSLstd450Floor: {"fast_floor", 1}, spirv.GLSLstd450Ceil: {"fast_ceil", 1}, spirv.GLSLstd450Fract: {"fast_fract", 1},
	spirv.GLSLstd450Sin: {"fast_sin", 1}, spirv.GLSLstd450Cos: {"fast_cos", 1}, spirv.GLSLstd450Tan: {"fast_tan", 1}, spirv.GLSLstd450Atan: {"fast_atan", 1},
	spirv.GLSLstd450Pow: {"fast_powr", 2}, spirv.GLSLstd450Exp: {"fast_exp", 1}, spirv.GLSLstd450Log: {"fast_log", 1},
	spirv.GLSLstd450Exp2: {"fast_exp2", 1}, spirv.GLSLstd450Log2: {"fast_log2", 1},
	spirv.GLSLstd450Sqrt: {"fast_sqrt", 1}, spirv.GLSLstd450InverseSqrt: {"fast_rsqrt", 1},
	spirv.GLSLstd450FMin: {"fast_fmin", 2}, spirv.GLSLstd450FMax: {"fast_fmax", 2}, spirv.GLSLstd450FClamp: {"fast_clamp", 3},
	spirv.GLSLstd450FMix: {"mix", 3}, spirv.GLSLstd450Fma: {"fma", 3},
	spirv.GLSLstd450NMin: {"fast_fmin", 2}, spirv.GLSLstd450NMax: {"fast_fmax", 2}, spirv.GLSLstd450NClamp: {"fast_clamp", 3},
}

// intIntrinsics maps integer GLSL.std.450 instructions to AIR functions.
var intIntrinsics = map[uint32]glslIntrinsic{
	spirv.GLSLstd450SAbs: {"abs.s", 1},
	spirv.GLSLstd450SMin: {"min.s", 2}, spirv.GLSLstd450UMin: {"min.u", 2},
	spirv.GLSLstd450SMax: {"max.s", 2}, spirv.GLSLstd450UMax: {"max.u", 2},
	spirv.GLSLstd450SClamp: {"clamp.s", 3}, spirv.GLSLstd450UClamp: {"clamp.u", 3},
}

// extended lowers a GLSL.std.450 instruction.
func (l *lowerer) extended(i spirv.Instruction, t *spirv.Type) (*llvmValue, error) {
	a := i.Args
	dst := l.irType(t)
	if len(a) < 5 || a[2] == 0 || a[2] != l.m.GLSLImport || dst == nil {
		return nil, i.Errorf("expected a GLSL.std.450 instruction")
	}
	args, err := l.operands(i, a[4:])
	if err != nil {
		return nil, err
	}
	code, m := a[3], l.ir
	invalid := func() error { return i.Errorf("invalid operands for GLSL.std.450 instruction %d", code) }
	switch code {
	case spirv.GLSLstd450Length, spirv.GLSLstd450Normalize:
		if len(args) != 1 {
			return nil, invalid()
		}
		v := args[0]
		if v.typ == m.float() && dst == v.typ {
			// spirv-cross writes abs(x) and sign(x) for scalars.
			if code == spirv.GLSLstd450Length {
				return m.call("air.fast_fabs.f32", dst, v), nil
			}
			return m.call("air.sign.f32", dst, v), nil
		}
		if !isFloatVector(v.typ) {
			return nil, invalid()
		}
		squared := m.dot(v, v)
		if code == spirv.GLSLstd450Length && dst == m.float() {
			return m.call("air.fast_sqrt.f32", dst, squared), nil
		}
		if code == spirv.GLSLstd450Normalize && dst == v.typ {
			reciprocal := m.call("air.fast_rsqrt.f32", m.float(), squared)
			return m.binary(llvmMul, v, m.splat(dst, reciprocal)), nil
		}
		return nil, invalid()
	case spirv.GLSLstd450Distance:
		if len(args) != 2 || args[0].typ != args[1].typ || dst != m.float() ||
			(args[0].typ != dst && !isFloatVector(args[0].typ)) {
			return nil, invalid()
		}
		d := m.binary(llvmSub, args[0], args[1])
		if d.typ == dst {
			return m.call("air.fast_fabs.f32", dst, d), nil
		}
		return m.call("air.fast_sqrt.f32", dst, m.dot(d, d)), nil
	}
	for _, arg := range args {
		if arg.typ != dst {
			return nil, invalid()
		}
	}
	if scalarType(dst) == m.integer(32) {
		suffix := intSuffix(dst)
		if code == spirv.GLSLstd450SSign {
			if len(args) != 1 {
				return nil, invalid()
			}
			// Clamping an integer to [-1, 1] yields its sign.
			minusOne := m.splat(dst, m.int32(math.MaxUint32))
			one := m.splat(dst, m.int32(1))
			return m.call("air.clamp.s."+suffix, dst, args[0], minusOne, one), nil
		}
		fn, ok := intIntrinsics[code]
		if !ok {
			return nil, i.Errorf("unsupported integer GLSL.std.450 instruction %d", code)
		}
		if len(args) != fn.arity {
			return nil, invalid()
		}
		return m.call("air."+fn.air+"."+suffix, dst, args...), nil
	}
	if scalarType(dst) != m.float() {
		return nil, invalid()
	}
	if fn, ok := floatIntrinsics[code]; ok {
		if len(args) != fn.arity {
			return nil, invalid()
		}
		return m.call("air."+fn.air+"."+floatSuffix(dst), dst, args...), nil
	}
	switch code {
	case spirv.GLSLstd450Step:
		if len(args) != 2 {
			return nil, invalid()
		}
		// HLSL and MSL define step(edge, x) as x >= edge. Like the Metal
		// compiler, convert the comparison to 0 or 1 instead of selecting.
		ge := m.compare(fcmpOGE, args[1], args[0])
		return m.call("air.convert.f."+floatSuffix(dst)+".u."+intSuffix(ge.typ), dst, ge), nil
	case spirv.GLSLstd450SmoothStep:
		if len(args) != 3 {
			return nil, invalid()
		}
		zero := m.zero(dst)
		one := m.splat(dst, m.floatBits(math.Float32bits(1)))
		distance := m.binary(llvmSub, args[2], args[0])
		width := m.binary(llvmSub, args[1], args[0])
		x := m.call("air.fast_clamp."+floatSuffix(dst), dst, m.binary(llvmSDiv, distance, width), zero, one)
		x2 := m.binary(llvmMul, x, x)
		two := m.splat(dst, m.floatBits(math.Float32bits(2)))
		three := m.splat(dst, m.floatBits(math.Float32bits(3)))
		return m.binary(llvmMul, x2, m.binary(llvmSub, three, m.binary(llvmMul, two, x))), nil
	case spirv.GLSLstd450Radians, spirv.GLSLstd450Degrees:
		if len(args) != 1 {
			return nil, invalid()
		}
		factor := float32(math.Pi / 180)
		if code == spirv.GLSLstd450Degrees {
			factor = float32(180 / math.Pi)
		}
		return m.binary(llvmMul, args[0], m.splat(dst, m.floatBits(math.Float32bits(factor)))), nil
	case spirv.GLSLstd450Cross:
		if len(args) != 2 || dst != m.vector(m.float(), 3) {
			return nil, invalid()
		}
		// cross(x, y) = x.yzx * y.zxy - x.zxy * y.yzx
		yzx, zxy := []uint32{1, 2, 0}, []uint32{2, 0, 1}
		x, y, undef := args[0], args[1], m.undef(dst)
		left := m.binary(llvmMul, m.shuffle(dst, x, undef, yzx), m.shuffle(dst, y, undef, zxy))
		right := m.binary(llvmMul, m.shuffle(dst, x, undef, zxy), m.shuffle(dst, y, undef, yzx))
		return m.binary(llvmSub, left, right), nil
	case spirv.GLSLstd450Reflect:
		if len(args) != 2 {
			return nil, invalid()
		}
		// reflect(i, n) = i - n * (2 * dot(n, i))
		incident, normal := args[0], args[1]
		var d *llvmValue
		if dst == m.float() {
			d = m.binary(llvmMul, normal, incident)
		} else {
			d = m.dot(normal, incident)
		}
		scale := m.binary(llvmMul, d, m.floatBits(math.Float32bits(2)))
		return m.binary(llvmSub, incident, m.binary(llvmMul, normal, m.splat(dst, scale))), nil
	}
	return nil, i.Errorf("unsupported GLSL.std.450 instruction %d", code)
}
