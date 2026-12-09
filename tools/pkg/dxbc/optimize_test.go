// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import (
	"fmt"
	"math"
	"slices"
	"strconv"
	"strings"
	"testing"
)

// The helpers below build and print instructions in the syntax of the fxc
// disassembler.

func swizzleOf(s string) [4]uint8 {
	var sw [4]uint8
	for i := range sw {
		sw[i] = uint8(strings.IndexByte("xyzw", s[min(i, len(s)-1)]))
	}
	return sw
}

func maskOf(s string) uint8 {
	var m uint8
	for _, c := range s {
		m |= 1 << strings.IndexRune("xyzw", c)
	}
	return m
}

func srcOf(file regFile, reg uint32, s string) operand {
	return operand{file: file, reg: reg, swizzle: swizzleOf(s), select1: len(s) == 1}
}

func tmp(reg uint32, s string) operand { return srcOf(fileTemp, reg, s) }
func in(reg uint32, s string) operand  { return srcOf(fileInput, reg, s) }

func tmpDst(reg uint32, mask string) operand { return dstOperand(fileTemp, reg, maskOf(mask)) }
func outDst(reg uint32, mask string) operand { return dstOperand(fileOutput, reg, maskOf(mask)) }

func lit(fs ...float32) operand {
	o := operand{file: fileImmediate}
	for _, f := range fs {
		o.imm = append(o.imm, math.Float32bits(f))
	}
	return o
}

func negated(o operand) operand {
	o.modifier = operandModifierNeg
	return o
}

func negatedAbs(o operand) operand {
	o.modifier = operandModifierNeg | operandModifierAbs
	return o
}

func op(code opcode, dst operand, srcs ...operand) instr {
	return instr{op: code, dsts: []operand{dst}, srcs: srcs}
}

func ifNonZero(cond operand) instr {
	return instr{op: opcIf, control: opcTestNonZeroBit, srcs: []operand{cond}}
}

func control(code opcode) instr { return instr{op: code} }

func discardNonZero(cond operand) instr {
	return instr{op: opcDiscard, control: opcTestNonZeroBit, srcs: []operand{cond}}
}

var opNames = map[opcode]string{
	opcAdd: "add", opcBreak: "break", opcDiscard: "discard_nz", opcElse: "else", opcEndif: "endif", opcEndloop: "endloop",
	opcLoop: "loop", opcLt: "lt", opcMad: "mad", opcMov: "mov", opcMovc: "movc", opcMul: "mul", opcRet: "ret",
}

func formatOperand(o operand, dst bool) string {
	if o.file == fileImmediate {
		var vs []string
		for _, bits := range o.imm {
			vs = append(vs, strconv.FormatFloat(float64(math.Float32frombits(bits)), 'g', -1, 32))
		}
		return "l(" + strings.Join(vs, ", ") + ")"
	}
	s := fmt.Sprintf("%c%d.", "rvo"[o.file], o.reg)
	switch {
	case dst:
		s += maskString(o.mask)
	case o.select1:
		s += string("xyzw"[o.swizzle[0]])
	default:
		for _, c := range o.swizzle {
			s += string("xyzw"[c])
		}
	}
	switch o.modifier {
	case operandModifierNeg:
		s = "-" + s
	case operandModifierAbs:
		s = "|" + s + "|"
	}
	return s
}

func formatInstr(in instr) string {
	name := opNames[in.op]
	if in.op == opcIf {
		name = "if_z"
		if in.control&opcTestNonZeroBit != 0 {
			name = "if_nz"
		}
	}
	var operands []string
	for _, o := range in.dsts {
		operands = append(operands, formatOperand(o, true))
	}
	for _, o := range in.srcs {
		operands = append(operands, formatOperand(o, false))
	}
	if len(operands) == 0 {
		return name
	}
	return name + " " + strings.Join(operands, ", ")
}

func formatCode(code []instr) []string {
	var lines []string
	for _, in := range code {
		lines = append(lines, formatInstr(in))
	}
	return lines
}

func newTestLowerer(temps uint32, code ...instr) *lowerer {
	return &lowerer{code: code, temps: temps, variables: make(map[uint32]bool)}
}

func TestFoldComponent(t *testing.T) {
	x := arg{comps: []comp{{file: fileTemp, reg: 7}}}
	imm := func(f float32) arg { return arg{comps: []comp{immediate(math.Float32bits(f))}} }
	for _, tc := range []struct {
		name    string
		op      opcode
		control uint32
		args    []arg
		want    comp
		ok      bool
	}{
		{"add zero", opcAdd, 0, []arg{x, imm(0)}, x.comps[0], true},
		{"multiply by zero", opcMul, 0, []arg{imm(0), x}, immediate(0), true},
		{"multiply by one", opcMul, 0, []arg{x, imm(1)}, x.comps[0], true},
		{"mad with a zero factor", opcMad, 0, []arg{x, imm(0), imm(3)}, immediate(math.Float32bits(3)), true},
		{"constant mad", opcMad, 0, []arg{imm(2), imm(3), imm(4)}, immediate(math.Float32bits(10)), true},
		{"saturated constant", opcMov, opcSaturateBit, []arg{imm(2)}, immediate(math.Float32bits(1)), true},
		{"saturated register", opcMov, opcSaturateBit, []arg{x}, comp{}, false},
		{"negated register", opcMov, 0, []arg{{comps: x.comps, modifier: operandModifierNeg}}, comp{}, false},
		{"overflow", opcMul, 0, []arg{imm(1e30), imm(1e30)}, comp{}, false},
		{"less than", opcLt, 0, []arg{imm(1), imm(2)}, immediate(0xffffffff), true},
		{"constant division", opcDiv, 0, []arg{imm(1), imm(-0.95)}, immediate(0xbf86bca2), true},
		{"division by zero", opcDiv, 0, []arg{imm(1), imm(0)}, comp{}, false},
	} {
		t.Run(tc.name, func(t *testing.T) {
			got, ok := foldComponent(tc.op, tc.control, tc.args, 0)
			if ok != tc.ok || got != tc.want {
				t.Errorf("got %v %v, want %v %v", got, ok, tc.want, tc.ok)
			}
		})
	}
}

func TestOptimize(t *testing.T) {
	for _, tc := range []struct {
		name  string
		temps uint32
		code  []instr
		want  []string
	}{
		{
			"dead code and copies",
			3,
			[]instr{
				op(opcMov, tmpDst(0, "xy"), in(0, "xyxx")),
				op(opcAdd, tmpDst(1, "x"), tmp(0, "x"), tmp(0, "y")),
				op(opcMul, tmpDst(2, "x"), tmp(0, "x"), lit(2)),
				op(opcMov, outDst(0, "x"), tmp(1, "x")),
			},
			[]string{"add o0.x, v0.x, v0.y"},
		},
		{
			"branches selected with movc",
			2,
			[]instr{
				op(opcLt, tmpDst(0, "x"), in(0, "x"), lit(0)),
				ifNonZero(tmp(0, "x")),
				op(opcMov, tmpDst(1, "x"), in(0, "y")),
				control(opcElse),
				op(opcMov, tmpDst(1, "x"), in(0, "z")),
				control(opcEndif),
				op(opcMov, outDst(0, "x"), tmp(1, "x")),
			},
			[]string{"lt r0.x, v0.x, l(0)", "movc o0.x, r0.x, v0.y, v0.z"},
		},
		{
			"loop that runs once",
			1,
			[]instr{
				control(opcLoop),
				op(opcLt, tmpDst(0, "x"), in(0, "x"), lit(0)),
				ifNonZero(tmp(0, "x")),
				op(opcMov, outDst(0, "x"), lit(1)),
				control(opcBreak),
				control(opcEndif),
				op(opcMov, outDst(0, "x"), lit(2)),
				control(opcBreak),
				control(opcEndloop),
			},
			[]string{"lt r0.x, v0.x, l(0)", "if_nz r0.x", "mov o0.x, l(1)", "else", "mov o0.x, l(2)", "endif"},
		},
		{
			"mul read by adds",
			1,
			[]instr{
				op(opcMul, tmpDst(0, "xy"), in(0, "xyxx"), in(1, "xyxx")),
				op(opcAdd, outDst(0, "xy"), tmp(0, "xyxx"), in(2, "xyxx")),
				op(opcAdd, outDst(1, "xy"), negated(tmp(0, "xyxx")), in(2, "zwzz")),
			},
			[]string{"mad o0.xy, v0.xyxx, v1.xyxx, v2.xyxx", "mad o1.xy, -v0.xyxx, v1.xyxx, v2.zwzz"},
		},
		{
			"add reading another writer",
			1,
			[]instr{
				op(opcMul, tmpDst(0, "xyz"), in(0, "xyzx"), in(1, "xyzx")),
				op(opcMov, tmpDst(0, "w"), in(0, "w")),
				op(opcAdd, outDst(0, "xyzw"), tmp(0, "xyzw"), in(2, "xyzw")),
			},
			[]string{"mul r0.xyz, v0.xyzx, v1.xyzx", "mov r0.w, v0.w", "add o0.xyzw, r0.xyzw, v2.xyzw"},
		},
		{
			"value returned early",
			3,
			[]instr{
				op(opcAdd, tmpDst(0, "x"), in(0, "x"), in(0, "y")),
				op(opcLt, tmpDst(1, "x"), in(0, "z"), lit(0)),
				ifNonZero(tmp(1, "x")),
				op(opcMov, tmpDst(2, "x"), tmp(0, "x")),
				control(opcElse),
				discardNonZero(tmp(0, "x")),
				op(opcMul, tmpDst(2, "x"), tmp(0, "x"), lit(2)),
				control(opcEndif),
				op(opcMov, outDst(0, "x"), tmp(2, "x")),
			},
			[]string{"add r0.x, v0.x, v0.y", "lt r1.x, v0.z, l(0)", "if_z r1.x", "discard_nz r0.x", "mul r0.x, r0.x, l(2)", "endif", "mov o0.x, r0.x"},
		},
		{
			"copy of a value that changes",
			2,
			[]instr{
				op(opcAdd, tmpDst(0, "x"), in(0, "x"), in(0, "y")),
				op(opcMov, tmpDst(1, "x"), tmp(0, "x")),
				op(opcAdd, tmpDst(0, "x"), tmp(0, "x"), lit(1)),
				op(opcAdd, outDst(0, "x"), tmp(0, "x"), tmp(1, "x")),
			},
			[]string{"add r0.x, v0.x, v0.y", "mov r1.x, r0.x", "add r0.x, r0.x, l(1)", "add o0.x, r0.x, r1.x"},
		},
		{
			"constant factor multiplied last",
			2,
			[]instr{
				op(opcMul, tmpDst(0, "xy"), in(0, "xyxx"), lit(-3)),
				op(opcMul, tmpDst(1, "xy"), tmp(0, "xyxx"), in(1, "xxxx")),
				op(opcAdd, outDst(0, "xy"), tmp(1, "xyxx"), in(2, "xyxx")),
			},
			[]string{"mul r2.xy, v0.xyxx, v1.xxxx", "mad o0.xy, r2.xyxx, l(-3), v2.xyxx"},
		},
		{
			"constant factors folded",
			1,
			[]instr{
				op(opcMul, tmpDst(0, "x"), in(0, "x"), lit(0.5)),
				op(opcMul, outDst(0, "x"), negated(tmp(0, "x")), lit(4)),
			},
			[]string{"mul o0.x, v0.x, l(-2)"},
		},
		{
			"like terms collected",
			2,
			[]instr{
				op(opcMul, tmpDst(0, "x"), lit(2), in(0, "x")),
				op(opcMul, tmpDst(1, "x"), lit(3), in(0, "x")),
				op(opcAdd, outDst(0, "x"), tmp(0, "x"), tmp(1, "x")),
				op(opcAdd, outDst(1, "x"), tmp(0, "x"), in(1, "x")),
			},
			[]string{"mul o0.x, l(5), v0.x", "mad o1.x, l(2), v0.x, v1.x"},
		},
		{
			"like term subtracted",
			2,
			[]instr{
				op(opcMul, tmpDst(0, "xy"), in(0, "xyxx"), lit(0.5, 1, 0, 0)),
				op(opcMul, tmpDst(1, "xy"), in(0, "xyxx"), lit(0.25)),
				op(opcAdd, outDst(0, "xy"), tmp(0, "xyxx"), negated(tmp(1, "xyxx"))),
			},
			[]string{"mul o0.xy, v0.xyxx, l(0.25, 0.75, 0, 0)"},
		},
		{
			"unlike terms",
			2,
			[]instr{
				op(opcMul, tmpDst(0, "x"), lit(2), in(0, "x")),
				op(opcMul, tmpDst(1, "x"), lit(3), in(0, "y")),
				op(opcAdd, outDst(0, "x"), tmp(0, "x"), tmp(1, "x")),
			},
			[]string{"mul r1.x, l(3), v0.y", "mad o0.x, l(2), v0.x, r1.x"},
		},
		{
			"constant factor moved once",
			2,
			[]instr{
				op(opcMul, tmpDst(0, "x"), in(0, "x"), lit(3)),
				op(opcMul, tmpDst(1, "x"), in(1, "x"), tmp(0, "x")),
				op(opcMul, outDst(0, "x"), tmp(1, "x"), in(2, "x")),
			},
			[]string{"mul r2.x, v0.x, v1.x", "mul r1.x, r2.x, l(3)", "mul o0.x, r1.x, v2.x"},
		},
		{
			"added constants folded",
			1,
			[]instr{
				op(opcAdd, tmpDst(0, "x"), in(0, "x"), lit(1)),
				op(opcAdd, outDst(0, "x"), lit(2), tmp(0, "x")),
				op(opcAdd, outDst(1, "x"), tmp(0, "x"), in(1, "x")),
			},
			[]string{"add r0.x, v0.x, l(1)", "add o0.x, l(3), v0.x", "add o1.x, r0.x, v1.x"},
		},
		{
			"added constants cancel",
			3,
			[]instr{
				op(opcMul, tmpDst(0, "x"), in(0, "x"), lit(0.5)),
				op(opcAdd, tmpDst(1, "x"), tmp(0, "x"), lit(0.5)),
				op(opcAdd, tmpDst(2, "x"), tmp(1, "x"), lit(-0.5)),
				op(opcMul, outDst(0, "x"), tmp(2, "x"), in(1, "x")),
				op(opcMov, outDst(1, "x"), tmp(1, "x")),
			},
			[]string{"mul r0.x, v0.x, l(0.5)", "add o1.x, r0.x, l(0.5)", "mul o0.x, r0.x, v1.x"},
		},
		{
			"added constant subtracted",
			1,
			[]instr{
				op(opcAdd, tmpDst(0, "xy"), in(0, "xyxx"), lit(1, 2, 0, 0)),
				op(opcAdd, outDst(0, "xy"), negated(tmp(0, "xyxx")), lit(4)),
			},
			[]string{"add o0.xy, -v0.xyxx, l(3, 2, 0, 0)"},
		},
		{
			"negated absolute immediate",
			1,
			[]instr{
				op(opcMov, tmpDst(0, "x"), lit(2)),
				op(opcMul, outDst(0, "x"), negatedAbs(tmp(0, "x")), in(0, "x")),
			},
			[]string{"mul o0.x, l(-2), v0.x"},
		},
		{
			"mov that overwrites its source",
			1,
			[]instr{
				op(opcAdd, tmpDst(0, "xz"), in(0, "xxyx"), in(1, "xxyx")),
				op(opcMov, tmpDst(0, "xy"), tmp(0, "zxzz")),
				op(opcMul, outDst(0, "x"), tmp(0, "y"), tmp(0, "x")),
			},
			[]string{"add r0.xz, v0.xxyx, v1.xxyx", "mov r0.xy, r0.zxzz", "mul o0.x, r0.y, r0.x"},
		},
		{
			"add that overwrites its operand",
			1,
			[]instr{
				op(opcAdd, tmpDst(0, "y"), in(0, "x"), in(1, "x")),
				op(opcAdd, tmpDst(0, "yzw"), tmp(0, "yyyy"), lit(-2)),
				op(opcAdd, outDst(0, "x"), tmp(0, "w"), lit(-0.5)),
				op(opcMul, outDst(1, "xy"), tmp(0, "yzyy"), in(2, "xyxx")),
			},
			[]string{"add r0.y, v0.x, v1.x", "add r0.yzw, r0.yyyy, l(-2)", "add o0.x, r0.w, l(-0.5)", "mul o1.xy, r0.yzyy, v2.xyxx"},
		},
		{
			"mul that overwrites its operand",
			1,
			[]instr{
				op(opcAdd, tmpDst(0, "w"), in(0, "x"), in(1, "x")),
				op(opcMul, tmpDst(0, "yzw"), tmp(0, "wwww"), lit(-2)),
				op(opcAdd, outDst(0, "x"), tmp(0, "z"), tmp(0, "y")),
				op(opcMul, outDst(1, "x"), tmp(0, "w"), in(2, "x")),
			},
			[]string{"add r0.w, v0.x, v1.x", "mul r0.yzw, r0.wwww, l(-2)", "add o0.x, r0.z, r0.y", "mul o1.x, r0.w, v2.x"},
		},
	} {
		t.Run(tc.name, func(t *testing.T) {
			l := newTestLowerer(tc.temps, tc.code...)
			l.optimize()
			if got := formatCode(l.code); !slices.Equal(got, tc.want) {
				t.Errorf("got\n%s\nwant\n%s", strings.Join(got, "\n"), strings.Join(tc.want, "\n"))
			}
		})
	}
}

func TestVectorize(t *testing.T) {
	for _, tc := range []struct {
		name  string
		temps uint32
		code  []instr
		want  []string
	}{
		{
			"independent scalars",
			4,
			[]instr{
				op(opcAdd, tmpDst(0, "x"), in(0, "x"), in(1, "x")),
				op(opcMul, tmpDst(1, "x"), tmp(0, "x"), lit(0.5)),
				op(opcAdd, tmpDst(2, "x"), in(0, "y"), in(1, "y")),
				op(opcMul, tmpDst(3, "x"), tmp(2, "x"), lit(0.5)),
				op(opcMov, outDst(0, "x"), tmp(1, "x")),
				op(opcMov, outDst(0, "y"), tmp(3, "x")),
			},
			[]string{"add r0.xy, v0.xyxx, v1.xyxx", "mul r1.xy, r0.xyxx, l(0.5, 0.5, 0, 0)", "mov o0.xy, r1.xyxx"},
		},
		{
			"dependent scalars",
			2,
			[]instr{
				op(opcAdd, tmpDst(0, "x"), in(0, "x"), in(1, "x")),
				op(opcAdd, tmpDst(1, "x"), tmp(0, "x"), in(1, "y")),
				op(opcMov, outDst(0, "x"), tmp(1, "x")),
			},
			[]string{"add r0.x, v0.x, v1.x", "add r1.x, r0.x, v1.y", "mov o0.x, r1.x"},
		},
	} {
		t.Run(tc.name, func(t *testing.T) {
			l := newTestLowerer(tc.temps, tc.code...)
			l.vectorize()
			if got := formatCode(l.code); !slices.Equal(got, tc.want) {
				t.Errorf("got\n%s\nwant\n%s", strings.Join(got, "\n"), strings.Join(tc.want, "\n"))
			}
		})
	}
}

func TestAllocateRegistersFreesComponents(t *testing.T) {
	l := newTestLowerer(3,
		op(opcMov, tmpDst(0, "xyzw"), in(0, "xyzw")),
		op(opcMul, tmpDst(1, "x"), tmp(0, "x"), tmp(0, "y")),
		op(opcMad, tmpDst(2, "x"), tmp(1, "x"), tmp(0, "z"), tmp(0, "w")),
		op(opcMov, outDst(0, "x"), tmp(2, "x")),
	)
	if temps := l.allocateRegisters(); temps != 1 {
		t.Errorf("got %d temporaries, want 1", temps)
	}
	want := []string{"mov r0.xyzw, v0.xyzw", "mul r0.x, r0.x, r0.y", "mad r0.x, r0.x, r0.z, r0.w", "mov o0.x, r0.x"}
	if got := formatCode(l.code); !slices.Equal(got, want) {
		t.Errorf("got\n%s\nwant\n%s", strings.Join(got, "\n"), strings.Join(want, "\n"))
	}
}

func TestAllocateRegistersPacksScalars(t *testing.T) {
	l := newTestLowerer(3,
		op(opcAdd, tmpDst(0, "x"), in(0, "x"), in(0, "y")),
		op(opcAdd, tmpDst(1, "x"), in(0, "z"), in(0, "w")),
		op(opcMul, tmpDst(2, "x"), tmp(0, "x"), tmp(1, "x")),
		op(opcMov, outDst(0, "x"), tmp(2, "x")),
	)
	if temps := l.allocateRegisters(); temps != 1 {
		t.Errorf("got %d temporaries, want 1", temps)
	}
	want := []string{"add r0.x, v0.x, v0.y", "add r0.y, v0.z, v0.w", "mul r0.x, r0.x, r0.y", "mov o0.x, r0.x"}
	if got := formatCode(l.code); !slices.Equal(got, want) {
		t.Errorf("got\n%s\nwant\n%s", strings.Join(got, "\n"), strings.Join(want, "\n"))
	}
}

func TestMergeInstructions(t *testing.T) {
	l := newTestLowerer(1,
		op(opcMov, tmpDst(0, "x"), lit(1)),
		op(opcMov, tmpDst(0, "y"), lit(2)),
		op(opcAdd, tmpDst(0, "z"), in(0, "x"), lit(1)),
		op(opcAdd, tmpDst(0, "w"), tmp(0, "z"), lit(1)),
	)
	l.mergeInstructions()
	want := []string{"mov r0.xy, l(1, 2, 0, 0)", "add r0.z, v0.x, l(1)", "add r0.w, r0.z, l(1)"}
	if got := formatCode(l.code); !slices.Equal(got, want) {
		t.Errorf("got\n%s\nwant\n%s", strings.Join(got, "\n"), strings.Join(want, "\n"))
	}
}
