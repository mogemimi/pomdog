// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import (
	"bytes"
	"encoding/binary"
	"encoding/hex"
	"slices"
	"strings"
	"testing"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
	"github.com/mogemimi/pomdog/tools/pkg/spvparse"
)

type spvWords []uint32

func (w *spvWords) emit(op uint32, operands ...uint32) {
	*w = append(*w, uint32(1+len(operands))<<16|op)
	*w = append(*w, operands...)
}

// triangleSPIRV returns the triangle shaders of the feature showcase as slangc
// compiles them. The vertex shader reads a float3 position at location 0 and a
// float4 color at location 1, and passes the color to location 0.
func triangleSPIRV(fragment bool) spvWords {
	w := spvWords{0x07230203, 0x00010500, 0, 22, 0}
	w.emit(spirv.OpCapability, spirv.CapabilityShader)
	w.emit(spirv.OpMemoryModel, spirv.AddressingModelLogical, spirv.MemoryModelGLSL450)
	entry := spvparse.EncodeString("main")
	if fragment {
		w.emit(spirv.OpEntryPoint, append(append([]uint32{4, 2}, entry...), 11, 9)...)
		w.emit(spirv.OpExecutionMode, 2, spirv.ExecutionModeOriginUpperLeft)
		w.emit(spirv.OpDecorate, 9, spirv.DecorationLocation, 0)
		w.emit(spirv.OpDecorate, 11, spirv.DecorationLocation, 0)
	} else {
		w.emit(spirv.OpEntryPoint, append(append([]uint32{0, 2}, entry...), 18, 13, 9, 20)...)
		w.emit(spirv.OpDecorate, 9, spirv.DecorationLocation, 1)
		w.emit(spirv.OpDecorate, 13, spirv.DecorationLocation, 0)
		w.emit(spirv.OpDecorate, 18, spirv.DecorationBuiltIn, spirv.BuiltInPosition)
		w.emit(spirv.OpDecorate, 20, spirv.DecorationLocation, 0)
	}
	w.emit(spirv.OpTypeVoid, 1)
	w.emit(spirv.OpTypeFunction, 3, 1)
	w.emit(spirv.OpTypeFloat, 5, 32)
	w.emit(spirv.OpTypeVector, 6, 5, 4)
	w.emit(spirv.OpTypePointer, 8, spirv.StorageClassInput, 6)
	if fragment {
		w.emit(spirv.OpTypePointer, 10, spirv.StorageClassOutput, 6)
		w.emit(spirv.OpVariable, 8, 9, spirv.StorageClassInput)
		w.emit(spirv.OpVariable, 10, 11, spirv.StorageClassOutput)
	} else {
		w.emit(spirv.OpTypeVector, 10, 5, 3)
		w.emit(spirv.OpTypePointer, 12, spirv.StorageClassInput, 10)
		w.emit(spirv.OpConstant, 5, 16, 0x3f800000)
		w.emit(spirv.OpTypePointer, 17, spirv.StorageClassOutput, 6)
		w.emit(spirv.OpVariable, 8, 9, spirv.StorageClassInput)
		w.emit(spirv.OpVariable, 12, 13, spirv.StorageClassInput)
		w.emit(spirv.OpVariable, 17, 18, spirv.StorageClassOutput)
		w.emit(spirv.OpVariable, 17, 20, spirv.StorageClassOutput)
	}
	w.emit(spirv.OpFunction, 1, 2, 0, 3)
	w.emit(spirv.OpLabel, 4)
	w.emit(spirv.OpLoad, 6, 7, 9)
	if fragment {
		w.emit(spirv.OpStore, 11, 7)
	} else {
		w.emit(spirv.OpLoad, 10, 11, 13)
		w.emit(spirv.OpVectorShuffle, 10, 14, 11, 11, 0, 1, 2)
		w.emit(spirv.OpCompositeConstruct, 6, 15, 14, 16)
		w.emit(spirv.OpStore, 18, 15)
		w.emit(spirv.OpStore, 20, 7)
	}
	w.emit(spirv.OpReturn)
	w.emit(spirv.OpFunctionEnd)
	return w
}

func decodeHex(t *testing.T, s string) []byte {
	t.Helper()
	data, err := hex.DecodeString(strings.Join(strings.Fields(s), ""))
	if err != nil {
		t.Fatal(err)
	}
	return data
}

// readChunks returns the chunks of a DXBC container by their four-character codes.
func readChunks(t *testing.T, data []byte) map[string][]byte {
	t.Helper()
	le := binary.LittleEndian
	if string(data[:4]) != "DXBC" || le.Uint32(data[20:]) != 1 || int(le.Uint32(data[24:])) != len(data) {
		t.Fatal("invalid DXBC header")
	}
	chunks := make(map[string][]byte)
	for i := range int(le.Uint32(data[28:])) {
		offset := int(le.Uint32(data[32+4*i:]))
		size := int(le.Uint32(data[offset+4:]))
		chunks[string(data[offset:offset+4])] = data[offset+8 : offset+8+size]
	}
	return chunks
}

func checkChecksum(t *testing.T, data []byte) {
	t.Helper()
	for i, sum := range computeChecksum(data) {
		if got := binary.LittleEndian.Uint32(data[4+4*i:]); got != sum {
			t.Fatalf("checksum word %d is %#08x, want %#08x", i, got, sum)
		}
	}
}

func TestCompileTriangle(t *testing.T) {
	// NOTE: The signatures and the pixel shader are those that fxc compiles from
	// the HLSL of spirv-cross. fxc writes the two vertex shader outputs in the
	// opposite order.
	for _, tc := range []struct {
		name     string
		fragment bool
		chunks   map[string]string
	}{
		{"vertex", false, map[string]string{
			"ISGN": `02000000 08000000 38000000 00000000 00000000 03000000 00000000 07070000
				38000000 01000000 00000000 03000000 01000000 0f0f0000 544558434f4f524400ababab`,
			"OSGN": `02000000 08000000 38000000 00000000 00000000 03000000 00000000 0f000000
				41000000 00000000 01000000 03000000 01000000 0f000000 544558434f4f52440053565f506f736974696f6e00ababab`,
			"SHDR": `40000100 1f000000 5f000003 72101000 00000000 5f000003 f2101000 01000000
				65000003 f2201000 00000000 67000004 f2201000 01000000 01000000
				36000005 72201000 01000000 46121000 00000000
				36000005 82201000 01000000 01400000 0000803f
				36000005 f2201000 00000000 461e1000 01000000 3e000001`,
		}},
		{"fragment", true, map[string]string{
			"ISGN": `01000000 08000000 20000000 00000000 00000000 03000000 00000000 0f0f0000 544558434f4f524400ababab`,
			"OSGN": `01000000 08000000 20000000 00000000 00000000 03000000 00000000 0f000000 53565f54617267657400abab`,
			"SHDR": `40000000 0e000000 62100003 f2101000 00000000 65000003 f2201000 00000000
				36000005 f2201000 00000000 461e1000 00000000 3e000001`,
		}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			input := spvparse.FromWords(triangleSPIRV(tc.fragment))
			data, err := Compile(input)
			if err != nil {
				t.Fatal(err)
			}
			again, err := Compile(input)
			if err != nil || !bytes.Equal(data, again) {
				t.Fatal("output changed between compilations", err)
			}
			checkChecksum(t, data)
			chunks := readChunks(t, data)
			if len(chunks) != len(tc.chunks) {
				t.Fatalf("got %d chunks, want %d", len(chunks), len(tc.chunks))
			}
			for fourCC, want := range tc.chunks {
				if got := chunks[fourCC]; !bytes.Equal(got, decodeHex(t, want)) {
					t.Errorf("%s is %x", fourCC, got)
				}
			}
		})
	}
}

func TestChecksumMatchesFXC(t *testing.T) {
	// NOTE: fxc compiled these shaders of the engine. After the full 64-byte
	// blocks, 16 and 60 bytes remain, so the final block holds the bit count
	// with the data or in a block of its own.
	for name, container := range map[string]string{
		"triangle_ps": `
			445842435d3ed3d54e962b6a95cc2e9678f704f601000000a4010000050000003400000080000000b4000000e8000000
			2801000052444546440000000000000000000000000000001c0000000004ffff000100001c0000004d6963726f736f66
			742028522920484c534c2053686164657220436f6d70696c65722031302e31004953474e2c0000000100000008000000
			20000000000000000000000003000000000000000f0f0000544558434f4f524400ababab4f53474e2c00000001000000
			0800000020000000000000000000000003000000000000000f00000053565f54617267657400abab5348445238000000
			400000000e00000062100003f21010000000000065000003f22010000000000036000005f220100000000000461e1000
			000000003e00000153544154740000000200000000000000000000000200000000000000000000000000000001000000
			000000000000000000000000000000000000000000000000000000000000000000000000000000000000000001000000
			000000000000000000000000000000000000000000000000000000000000000000000000`,
		"sprite_batch_ps": `
			445842437555f853616e887ca855ecffdf31a19e01000000900200000500000034000000e00000004401000078010000
			1402000052444546a40000000000000000000000020000001c0000000004ffff000100007b0000005c00000003000000
			00000000000000000000000000000000010000000100000070000000020000000500000004000000ffffffff00000000
			010000000d0000005f696e5f546578747572655f73616d706c657200696e5f54657874757265004d6963726f736f6674
			2028522920484c534c2053686164657220436f6d70696c65722031302e3100ab4953474e5c0000000300000008000000
			50000000000000000000000003000000000000000f0f0000500000000100000000000000030000000100000003030000
			500000000200000000000000030000000100000004000000544558434f4f524400ababab4f53474e2c00000001000000
			0800000020000000000000000000000003000000000000000f00000053565f54617267657400abab5348445294000000
			40000000250000005a00000300601000000000005818000400701000000000005555000062100003f210100000000000
			62100003321010000100000065000003f220100000000000680000020100000045000009f20010000000000046101000
			01000000467e100000000000006010000000000038000007f220100000000000460e100000000000461e100000000000
			3e0000015354415474000000030000000100000000000000030000000100000000000000000000000100000000000000
			000000000000000000000000000000000000000001000000000000000000000000000000000000000000000000000000
			0000000000000000000000000000000000000000000000000000000000000000`,
	} {
		t.Run(name, func(t *testing.T) {
			checkChecksum(t, decodeHex(t, container))
		})
	}
}

func TestPackVaryings(t *testing.T) {
	type varying struct {
		count    uint8
		compType uint32
		interp   uint32
		sysValue uint32
	}
	float := func(count uint8) varying {
		return varying{count, componentFloat32, interpolationLinear, nameUndefined}
	}
	position := varying{4, componentFloat32, interpolationNoPerspective, namePosition}

	// NOTE: The expected registers and components are those that fxc assigns.
	for _, tc := range []struct {
		name     string
		varyings []varying
		want     [][2]int
	}{
		{"most free components", []varying{float(3), float(2), float(1), float(1)}, [][2]int{{0, 0}, {1, 0}, {1, 2}, {0, 3}}},
		{"lowest register on a tie", []varying{float(2), float(3), float(1)}, [][2]int{{0, 0}, {1, 0}, {0, 2}}},
		{"new register when full", []varying{float(3), float(2), float(2), float(1), float(1), float(1)}, [][2]int{{0, 0}, {1, 0}, {1, 2}, {0, 3}, {2, 0}, {2, 1}}},
		{"component types", []varying{float(2), {2, componentSint32, interpolationConstant, nameUndefined}}, [][2]int{{0, 0}, {1, 0}}},
		{"interpolation modes", []varying{float(2), {2, componentFloat32, interpolationConstant, nameUndefined}}, [][2]int{{0, 0}, {1, 0}}},
		{"system values", []varying{float(1), position, float(1)}, [][2]int{{0, 0}, {1, 0}, {0, 1}}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			elements := make([]*element, len(tc.varyings))
			for i, v := range tc.varyings {
				elements[i] = &element{count: v.count, compType: v.compType, interp: v.interp, sysValue: v.sysValue}
			}
			packVaryings(elements)
			for i, e := range elements {
				if got := [2]int{int(e.register), int(e.start)}; got != tc.want[i] {
					t.Errorf("varying %d is at register %d component %d, want %v", i, got[0], got[1], tc.want[i])
				}
			}
			if err := checkOverlaps(elements); err != nil {
				t.Error(err)
			}
		})
	}
}

func TestEncodeInstr(t *testing.T) {
	xyzw := [4]uint8{0, 1, 2, 3}
	for _, tc := range []struct {
		name string
		in   instr
		want []uint32
	}{
		{
			"add r0.x, -r1.y, l(1.0)",
			instr{op: opcAdd, dsts: []operand{dstOperand(fileTemp, 0, 0x1)}, srcs: []operand{
				{file: fileTemp, reg: 1, swizzle: [4]uint8{1, 1, 1, 1}, select1: true, modifier: operandModifierNeg},
				{file: fileImmediate, imm: []uint32{0x3f800000}},
			}},
			[]uint32{0x08000000, 0x00100012, 0, 0x8010001a, 0x41, 1, 0x4001, 0x3f800000},
		},
		{
			"mov_sat o0.xyzw, |cb0[2].xyzw|",
			instr{op: opcMov, control: opcSaturateBit, dsts: []operand{dstOperand(fileOutput, 0, 0xf)}, srcs: []operand{
				{file: fileConstantBuffer, reg: 0, row: 2, swizzle: xyzw, modifier: operandModifierAbs},
			}},
			[]uint32{0x07002036, 0x001020f2, 0, 0x80208e46, 0x81, 0, 2},
		},
		{
			"mov r0.xyzw, l(0, 1.0, 2, 3)",
			instr{op: opcMov, dsts: []operand{dstOperand(fileTemp, 0, 0xf)}, srcs: []operand{
				{file: fileImmediate, imm: []uint32{0, 0x3f800000, 2, 3}},
			}},
			[]uint32{0x08000036, 0x001000f2, 0, 0x4002, 0, 0x3f800000, 2, 3},
		},
		{
			"sample_aoffimmi(1,-1,0) r0.xyzw, v1.xyxx, t0.xyzw, s0",
			instr{op: opcSample, offsets: &[3]int8{1, -1, 0}, dsts: []operand{dstOperand(fileTemp, 0, 0xf)}, srcs: []operand{
				{file: fileInput, reg: 1, swizzle: [4]uint8{0, 1, 0, 0}},
				{file: fileResource, reg: 0, swizzle: xyzw},
				{file: fileSampler, reg: 0, noComps: true},
			}},
			[]uint32{0x8a000045, 0x0001e201, 0x001000f2, 0, 0x00101046, 1, 0x00107e46, 0, 0x00106000, 0},
		},
		{
			"if_nz r0.x",
			instr{op: opcIf, control: opcTestNonZeroBit, srcs: []operand{
				{file: fileTemp, reg: 0, select1: true},
			}},
			[]uint32{0x0304001f, 0x0010000a, 0},
		},
	} {
		t.Run(tc.name, func(t *testing.T) {
			if got := encodeInstr(nil, tc.in); !slices.Equal(got, tc.want) {
				t.Errorf("got %#08x, want %#08x", got, tc.want)
			}
		})
	}
}

func TestRejectUnsupportedSPIRV(t *testing.T) {
	fragment := triangleSPIRV(true)
	for _, tc := range []struct {
		name       string
		op         uint32
		wordOffset int
		word       uint32
		want       string
	}{
		{"compute entry point", spirv.OpEntryPoint, 1, 5, "unsupported execution model"},
		{"lower-left origin", spirv.OpExecutionMode, 2, 8, "unsupported execution mode 8"},
		{"unknown built-in", spirv.OpDecorate, 2, spirv.DecorationBuiltIn, "unsupported built-in 0 on stage variable"},
		{"truncated block", spirv.OpLabel, 0, 0xffff0000 | spirv.OpLabel, "invalid SPIR-V instruction length"},
		{"storage buffer", spirv.OpVariable, 3, 12, "unsupported global variable"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			words := slices.Clone(fragment)
			for i := 5; i < len(words); i += int(words[i] >> 16) {
				if words[i]&0xffff != tc.op {
					continue
				}
				words[i+tc.wordOffset] = tc.word
				break
			}
			if data, err := Compile(spvparse.FromWords(words)); data != nil || err == nil || !strings.Contains(err.Error(), tc.want) {
				t.Fatalf("expected %q, got %v", tc.want, err)
			}
		})
	}
}

func TestRejectSampleInterpolation(t *testing.T) {
	words := triangleSPIRV(true)
	for i := 5; i < len(words); i += int(words[i] >> 16) {
		if words[i]&0xffff == spirv.OpDecorate {
			words = slices.Insert(words, i, 3<<16|spirv.OpDecorate, 9, spirv.DecorationSample)
			break
		}
	}
	if _, err := Compile(spvparse.FromWords(words)); err == nil || !strings.Contains(err.Error(), "Sample interpolation") {
		t.Fatalf("got %v", err)
	}
}

// constantSPIRV returns a fragment shader whose body computes the float4 %30
// and %31 from the float4 constant %19 = (NaN, +Inf, -Inf, -2), and writes
// them to the color outputs at locations 0 and 1. The module imports
// GLSL.std.450 as %22, and declares the bool4 type %11, the float constants
// 0 as %16 and 1 as %18, and the float4 constants (1, 1, 1, 1) as %23 and
// (0, 0, 0, 0) as %24. IDs from 25 up to 29 are free for body to use.
func constantSPIRV(body func(w *spvWords)) spvWords {
	w := spvWords{0x07230203, 0x00010500, 0, 32, 0}
	w.emit(spirv.OpCapability, spirv.CapabilityShader)
	w.emit(spirv.OpExtInstImport, append([]uint32{22}, spvparse.EncodeString("GLSL.std.450")...)...)
	w.emit(spirv.OpMemoryModel, spirv.AddressingModelLogical, spirv.MemoryModelGLSL450)
	w.emit(spirv.OpEntryPoint, append(append([]uint32{4, 2}, spvparse.EncodeString("main")...), 20, 21)...)
	w.emit(spirv.OpExecutionMode, 2, spirv.ExecutionModeOriginUpperLeft)
	w.emit(spirv.OpDecorate, 20, spirv.DecorationLocation, 0)
	w.emit(spirv.OpDecorate, 21, spirv.DecorationLocation, 1)
	w.emit(spirv.OpTypeVoid, 1)
	w.emit(spirv.OpTypeFunction, 3, 1)
	w.emit(spirv.OpTypeFloat, 5, 32)
	w.emit(spirv.OpTypeVector, 6, 5, 4)
	w.emit(spirv.OpTypeBool, 10)
	w.emit(spirv.OpTypeVector, 11, 10, 4)
	w.emit(spirv.OpTypePointer, 17, spirv.StorageClassOutput, 6)
	w.emit(spirv.OpConstant, 5, 12, 0x7fc00000)
	w.emit(spirv.OpConstant, 5, 13, 0x7f800000)
	w.emit(spirv.OpConstant, 5, 14, 0xff800000)
	w.emit(spirv.OpConstant, 5, 15, 0xc0000000)
	w.emit(spirv.OpConstant, 5, 16, 0)
	w.emit(spirv.OpConstant, 5, 18, 0x3f800000)
	w.emit(spirv.OpConstantComposite, 6, 19, 12, 13, 14, 15)
	w.emit(spirv.OpConstantComposite, 6, 23, 18, 18, 18, 18)
	w.emit(spirv.OpConstantComposite, 6, 24, 16, 16, 16, 16)
	w.emit(spirv.OpVariable, 17, 20, spirv.StorageClassOutput)
	w.emit(spirv.OpVariable, 17, 21, spirv.StorageClassOutput)
	w.emit(spirv.OpFunction, 1, 2, 0, 3)
	w.emit(spirv.OpLabel, 4)
	body(&w)
	w.emit(spirv.OpStore, 20, 30)
	w.emit(spirv.OpStore, 21, 31)
	w.emit(spirv.OpReturn)
	w.emit(spirv.OpFunctionEnd)
	return w
}

func TestLowerConstantInstructions(t *testing.T) {
	for _, tc := range []struct {
		name string
		body func(w *spvWords)
		want []string
	}{
		{"IsNan and IsInf", func(w *spvWords) {
			w.emit(spirv.OpIsNan, 11, 25, 19)
			w.emit(spirv.OpSelect, 6, 30, 25, 23, 24)
			w.emit(spirv.OpIsInf, 11, 26, 19)
			w.emit(spirv.OpSelect, 6, 31, 26, 23, 24)
		}, []string{"mov o0.xyzw, l(1, 0, 0, 0)", "mov o1.xyzw, l(0, 1, 1, 0)", "ret"}},
		{"Normalize and Length of scalars", func(w *spvWords) {
			// Like sign(x), the Normalize of a scalar gives 0 for 0.
			w.emit(spirv.OpCompositeExtract, 5, 25, 19, 3)
			w.emit(spirv.OpExtInst, 5, 26, 22, spirv.GLSLstd450Normalize, 25)
			w.emit(spirv.OpExtInst, 5, 27, 22, spirv.GLSLstd450Normalize, 16)
			w.emit(spirv.OpExtInst, 5, 28, 22, spirv.GLSLstd450Length, 25)
			w.emit(spirv.OpCompositeConstruct, 6, 30, 26, 27, 28, 18)
			w.emit(spirv.OpCopyObject, 6, 31, 24)
		}, []string{"mov o0.xyzw, l(-1, 0, 2, 1)", "mov o1.xyzw, l(0)", "ret"}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			m, err := spirv.Parse(spvparse.FromWords(constantSPIRV(tc.body)))
			if err != nil {
				t.Fatal(err)
			}
			sig, err := buildSignatures(m)
			if err != nil {
				t.Fatal(err)
			}
			l := newLowerer(m, sig)
			if err := l.bindInterface(); err != nil {
				t.Fatal(err)
			}
			if err := l.lowerFunction(); err != nil {
				t.Fatal(err)
			}
			l.optimize()
			if got := formatCode(l.code); !slices.Equal(got, tc.want) {
				t.Errorf("got\n%s\nwant\n%s", strings.Join(got, "\n"), strings.Join(tc.want, "\n"))
			}
		})
	}
}

func TestCompileIsNanOfInput(t *testing.T) {
	// Replace the store of the triangle fragment shader with one that writes
	// the input where it is NaN or infinite, and 0 elsewhere.
	var words spvWords
	fragment := triangleSPIRV(true)
	words = append(words, fragment[:5]...)
	words[3] = 32
	for i := 5; i < len(fragment); i += int(fragment[i] >> 16) {
		inst := fragment[i : i+int(fragment[i]>>16)]
		switch inst[0] & 0xffff {
		case spirv.OpTypePointer:
			if inst[1] == 8 {
				words.emit(spirv.OpTypeBool, 12)
				words.emit(spirv.OpTypeVector, 13, 12, 4)
				words.emit(spirv.OpConstant, 5, 18, 0)
				words.emit(spirv.OpConstantComposite, 6, 19, 18, 18, 18, 18)
			}
		case spirv.OpStore:
			words.emit(spirv.OpIsNan, 13, 14, 7)
			words.emit(spirv.OpIsInf, 13, 15, 7)
			words.emit(spirv.OpLogicalOr, 13, 16, 14, 15)
			words.emit(spirv.OpSelect, 6, 17, 16, 7, 19)
			words.emit(spirv.OpStore, 11, 17)
			continue
		}
		words = append(words, inst...)
	}
	data, err := Compile(spvparse.FromWords(words))
	if err != nil {
		t.Fatal(err)
	}
	checkChecksum(t, data)
}
