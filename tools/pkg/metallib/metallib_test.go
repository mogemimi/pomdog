// Copyright mogemimi. Distributed under the MIT license.

package metallib

import (
	"bytes"
	"crypto/sha256"
	"encoding/binary"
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

func lowerWords(words spvWords) (*airShader, error) {
	m, err := spirv.Parse(spvparse.FromWords(words))
	if err != nil {
		return nil, err
	}
	return lower(m)
}

// parseDeclarations parses a fragment shader with an empty entry function,
// whose type and decoration instructions come from declare. IDs from 10 up to
// 63 are free for declare to use.
func parseDeclarations(t *testing.T, declare func(w *spvWords)) *spirv.Module {
	t.Helper()
	w := spvWords{0x07230203, 0x00010500, 0, 64, 0}
	w.emit(spirv.OpCapability, spirv.CapabilityShader)
	w.emit(spirv.OpMemoryModel, spirv.AddressingModelLogical, spirv.MemoryModelGLSL450)
	w.emit(spirv.OpEntryPoint, append([]uint32{4, 2}, spvparse.EncodeString("main")...)...)
	w.emit(spirv.OpExecutionMode, 2, spirv.ExecutionModeOriginUpperLeft)
	declare(&w)
	w.emit(spirv.OpTypeVoid, 1)
	w.emit(spirv.OpTypeFunction, 3, 1)
	w.emit(spirv.OpFunction, 1, 2, 0, 3)
	w.emit(spirv.OpLabel, 4)
	w.emit(spirv.OpReturn)
	w.emit(spirv.OpFunctionEnd)
	m, err := spirv.Parse(spvparse.FromWords(w))
	if err != nil {
		t.Fatal(err)
	}
	return m
}

// Use a vertex output and a fragment input at location 2 to exercise nonzero
// stage locations. Deliberately list the vertex inputs out of location order.
func triangleSPIRV(fragment bool) spvWords {
	w := spvWords{0x07230203, 0x00010500, 0, 22, 0}
	w.emit(spirv.OpCapability, spirv.CapabilityShader)
	w.emit(spirv.OpMemoryModel, spirv.AddressingModelLogical, spirv.MemoryModelGLSL450)
	entry := spvparse.EncodeString("triangle")
	if fragment {
		w.emit(spirv.OpEntryPoint, append(append([]uint32{4, 2}, entry...), 9, 20)...)
		w.emit(spirv.OpExecutionMode, 2, spirv.ExecutionModeOriginUpperLeft)
		w.emit(spirv.OpDecorate, 9, spirv.DecorationLocation, 2)
		w.emit(spirv.OpDecorate, 20, spirv.DecorationLocation, 0)
	} else {
		w.emit(spirv.OpEntryPoint, append(append([]uint32{0, 2}, entry...), 9, 13, 18, 20)...)
		w.emit(spirv.OpDecorate, 9, spirv.DecorationLocation, 5)
		w.emit(spirv.OpDecorate, 13, spirv.DecorationLocation, 0)
		w.emit(spirv.OpDecorate, 18, spirv.DecorationBuiltIn, spirv.BuiltInPosition)
		w.emit(spirv.OpDecorate, 20, spirv.DecorationLocation, 2)
	}
	w.emit(spirv.OpTypeVoid, 1)
	w.emit(spirv.OpTypeFunction, 3, 1)
	w.emit(spirv.OpTypeFloat, 5, 32)
	w.emit(spirv.OpTypeVector, 6, 5, 4)
	w.emit(spirv.OpTypePointer, 8, spirv.StorageClassInput, 6)
	w.emit(spirv.OpTypePointer, 17, spirv.StorageClassOutput, 6)
	if !fragment {
		w.emit(spirv.OpTypeVector, 10, 5, 3)
		w.emit(spirv.OpTypePointer, 12, spirv.StorageClassInput, 10)
		w.emit(spirv.OpConstant, 5, 16, 0x3f800000)
	}
	w.emit(spirv.OpVariable, 8, 9, spirv.StorageClassInput)
	if !fragment {
		w.emit(spirv.OpVariable, 12, 13, spirv.StorageClassInput)
		w.emit(spirv.OpVariable, 17, 18, spirv.StorageClassOutput)
	}
	w.emit(spirv.OpVariable, 17, 20, spirv.StorageClassOutput)
	w.emit(spirv.OpFunction, 1, 2, 0, 3)
	w.emit(spirv.OpLabel, 4)
	w.emit(spirv.OpLoad, 6, 7, 9)
	if !fragment {
		w.emit(spirv.OpLoad, 10, 11, 13)
		w.emit(spirv.OpVectorShuffle, 10, 14, 11, 11, 0, 1, 2)
		w.emit(spirv.OpCompositeConstruct, 6, 15, 14, 16)
		w.emit(spirv.OpStore, 18, 15)
	}
	w.emit(spirv.OpStore, 20, 7)
	w.emit(spirv.OpReturn)
	w.emit(spirv.OpFunctionEnd)
	return w
}

func TestCompile(t *testing.T) {
	for _, tc := range []struct {
		name string
		kind byte
	}{
		{"vertex", 0},
		{"fragment", 1},
	} {
		t.Run(tc.name, func(t *testing.T) {
			input := spvparse.FromWords(triangleSPIRV(tc.kind == 1))
			library, err := Compile(input)
			if err != nil {
				t.Fatal(err)
			}
			again, err := Compile(input)
			if err != nil || !bytes.Equal(library, again) {
				t.Fatal("output changed between compilations", err)
			}
			checkLibrary(t, library, tc.kind)
		})
	}
}

func checkLibrary(t *testing.T, data []byte, kind byte) {
	t.Helper()
	u16, u32, u64 := binary.LittleEndian.Uint16, binary.LittleEndian.Uint32, binary.LittleEndian.Uint64
	if len(data) < 88 || string(data[:4]) != "MTLB" || u64(data[16:]) != uint64(len(data)) {
		t.Fatal("invalid Metal library header")
	}
	if u16(data[4:]) != 0x8001 || u16(data[6:]) != 2 || u16(data[8:]) != 7 || data[11] != 0x81 || u16(data[12:]) != 13 {
		t.Fatal("expected a macOS 13 Metal library v2.7")
	}
	start, size := int(u64(data[24:])), int(u64(data[32:]))
	public, private, air := int(u64(data[40:])), int(u64(data[56:])), int(u64(data[72:]))
	if start != 88 || public != start+size+8 || private != public+int(u64(data[48:])) ||
		air != private+int(u64(data[64:])) || air+int(u64(data[80:])) != len(data) {
		t.Fatal("inconsistent section sizes or offsets")
	}
	if u32(data[start:]) != 1 || int(u32(data[start+4:])) != size || string(data[public-8:public]) != "ENDTENDT" {
		t.Fatal("invalid function list")
	}
	tags := readTags(t, data[start+8:public-4])
	if string(tags["NAME"]) != "triangle\x00" || !bytes.Equal(tags["TYPE"], []byte{kind}) ||
		len(tags["MDSZ"]) != 8 || u64(tags["MDSZ"]) != uint64(len(data)-air) ||
		!bytes.Equal(tags["OFFT"], make([]byte, 24)) || !bytes.Equal(tags["VERS"], []byte{2, 0, 5, 0, 2, 0, 1, 0}) {
		t.Fatal("invalid function tags")
	}
	if u32(data[public:]) != uint32(private-public-4) || u32(data[private:]) != 4 || string(data[private+4:air]) != "ENDT" {
		t.Fatal("invalid metadata record lengths")
	}
	publicTags := readTags(t, data[public+4:private])
	if kind == 0 {
		if !bytes.Equal(publicTags["VATT"], []byte("\x02\x00attribute0\x00\x00\x80attribute5\x00\x05\x80")) ||
			!bytes.Equal(publicTags["VATY"], []byte{2, 0, 5, 6}) {
			t.Fatal("vertex attributes are missing or out of order")
		}
	} else if len(publicTags) != 0 {
		t.Fatal("unexpected public fragment metadata")
	}
	bitcode := data[air:]
	hash := sha256.Sum256(bitcode)
	if !bytes.Equal(tags["HASH"], hash[:]) || len(bitcode) < 24 || len(bitcode)%16 != 0 || u32(bitcode) != 0x0b17c0de ||
		u32(bitcode[8:]) != 20 || string(bitcode[20:24]) != "BC\xc0\xde" {
		t.Fatal("invalid AIR wrapper or hash")
	}
	end := 20 + int(u32(bitcode[12:]))
	if end > len(bitcode) || len(bitcode)-end >= 16 || bytes.Count(bitcode[end:], []byte{0}) != len(bitcode)-end {
		t.Fatal("invalid AIR wrapper padding")
	}
}

func readTags(t *testing.T, data []byte) map[string][]byte {
	t.Helper()
	tags := make(map[string][]byte)
	for len(data) >= 6 {
		n := int(binary.LittleEndian.Uint16(data[4:]))
		if n > len(data)-6 {
			t.Fatal("tag payload extends past the record")
		}
		tags[string(data[:4])] = data[6 : 6+n]
		data = data[6+n:]
	}
	if string(data) != "ENDT" {
		t.Fatal("missing tag group terminator")
	}
	return tags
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
		{"compute entry point", spirv.OpEntryPoint, 1, 5, "unsupported execution model compute"},
		{"storage buffer pointer", spirv.OpTypePointer, 2, 12, "unsupported type declaration"},
		{"unknown built-in", spirv.OpDecorate, 2, spirv.DecorationBuiltIn, "unsupported BuiltIn 2"},
		{"invalid Flat operands", spirv.OpDecorate, 2, spirv.DecorationFlat, "invalid operands for decoration 14"},
		{"missing branch destination", spirv.OpReturn, 0, 1<<16 | spirv.OpBranch, "invalid branch destination"},
		{"undefined store operand", spirv.OpStore, 2, 21, "invalid output value ID 21"},
		{"truncated block", spirv.OpLabel, 0, 0xffff0000 | spirv.OpLabel, "invalid SPIR-V instruction length"},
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

func TestCompileLoopWithPhi(t *testing.T) {
	words := triangleSPIRV(true)
	for i := 5; i < len(words); i += int(words[i] >> 16) {
		if words[i]&0xffff == spirv.OpFunction {
			words = words[:i]
			break
		}
	}
	words[3] = 30
	words.emit(spirv.OpTypeBool, 22)
	words.emit(spirv.OpConstantFalse, 22, 23)
	words.emit(spirv.OpFunction, 1, 2, 0, 3)
	words.emit(spirv.OpLabel, 4)
	words.emit(spirv.OpLoad, 6, 7, 9)
	words.emit(spirv.OpBranch, 25)
	words.emit(spirv.OpLabel, 25)
	words.emit(spirv.OpPhi, 6, 28, 7, 4, 29, 26)
	words.emit(spirv.OpLoopMerge, 27, 26, 0)
	words.emit(spirv.OpBranchConditional, 23, 26, 27)
	words.emit(spirv.OpLabel, 26)
	words.emit(spirv.OpFAdd, 6, 29, 28, 7)
	words.emit(spirv.OpBranch, 25)
	words.emit(spirv.OpLabel, 27)
	words.emit(spirv.OpStore, 20, 28)
	words.emit(spirv.OpReturn)
	words.emit(spirv.OpFunctionEnd)

	shader, err := lowerWords(words)
	if err != nil {
		t.Fatal(err)
	}
	if shader.module.blocks != 4 {
		t.Fatalf("got %d blocks, want 4", shader.module.blocks)
	}
	code := encodeAIR(shader)
	phi := slices.IndexFunc(shader.module.body, func(inst *llvmInstruction) bool { return inst.code == llvmPhi })
	if phi < 0 {
		t.Fatal("missing phi instruction")
	}
	inst := shader.module.body[phi]
	if len(inst.operands) != 5 || inst.operands[3].kind != operandSignedRelative ||
		inst.operands[3].value.id <= inst.value.id {
		t.Fatal("phi must refer to the later value on the loop back edge")
	}
	checkLibrary(t, encodeLibrary(shader, wrapBitcode(code)), 1)
}

func TestUniformLayoutForArrayAndRowMajorMatrix(t *testing.T) {
	m := parseDeclarations(t, func(w *spvWords) {
		w.emit(spirv.OpMemberDecorate, 12, 0, spirv.DecorationOffset, 0)
		w.emit(spirv.OpMemberDecorate, 12, 1, spirv.DecorationOffset, 16)
		w.emit(spirv.OpDecorate, 15, spirv.DecorationArrayStride, 32)
		w.emit(spirv.OpMemberDecorate, 18, 0, spirv.DecorationOffset, 0)
		w.emit(spirv.OpMemberDecorate, 18, 1, spirv.DecorationOffset, 128)
		w.emit(spirv.OpMemberDecorate, 18, 1, spirv.DecorationRowMajor)
		w.emit(spirv.OpMemberDecorate, 18, 1, spirv.DecorationMatrixStride, 16)
		w.emit(spirv.OpTypeFloat, 10, 32)
		w.emit(spirv.OpTypeVector, 11, 10, 4)
		w.emit(spirv.OpTypeStruct, 12, 11, 10)
		w.emit(spirv.OpTypeInt, 13, 32, 0)
		w.emit(spirv.OpConstant, 13, 14, 4)
		w.emit(spirv.OpTypeArray, 15, 12, 14)
		w.emit(spirv.OpTypeVector, 16, 10, 2)
		w.emit(spirv.OpTypeMatrix, 17, 16, 3)
		w.emit(spirv.OpTypeStruct, 18, 15, 17)
	})
	layout, err := uniformLayoutOf(m, m.Type(18), 0, false)
	if err != nil {
		t.Fatal(err)
	}
	if layout.size != 160 || layout.align != 16 || layout.fields[0].layout.stride != 32 {
		t.Fatalf("unexpected uniform block layout %#v", layout)
	}
	field := layout.fields[1]
	if field.offset != 128 || field.layout.stride != 4 || field.layout.elem.stride != 16 {
		t.Fatalf("row-major matrix must step by one float between columns and one stride between rows")
	}
}

func TestUniformVectorLayouts(t *testing.T) {
	// The IDs of the member types that each case declares.
	const scalar, float2, float3, array = 10, 11, 12, 15
	tests := []struct {
		name             string
		members          []uint32
		offsets          []uint32
		arrayStride      uint32
		vectorMember     int
		blockSize, align uint64
		vectorSize       uint64
		vectorType       string
	}{
		{
			name: "aligned float3", members: []uint32{float3, float3}, offsets: []uint32{0, 16},
			blockSize: 32, align: 16, vectorSize: 16, vectorType: "float3",
		},
		{
			name:    "float3 followed by a scalar at offset 12",
			members: []uint32{float3, scalar, scalar}, offsets: []uint32{0, 12, 16},
			blockSize: 20, align: 4, vectorSize: 12, vectorType: "packed_float3",
		},
		{
			name: "float2 at offset 4", members: []uint32{scalar, float2, scalar}, offsets: []uint32{0, 4, 12},
			vectorMember: 1, blockSize: 16, align: 4, vectorSize: 8, vectorType: "packed_float2",
		},
		{
			name: "float3 array with 12-byte stride", members: []uint32{array, scalar}, offsets: []uint32{0, 24},
			arrayStride: 12, blockSize: 28, align: 4, vectorSize: 12, vectorType: "packed_float3",
		},
		{
			name: "float3 array with 16-byte stride", members: []uint32{array}, offsets: []uint32{0},
			arrayStride: 16, blockSize: 32, align: 16, vectorSize: 16, vectorType: "float3",
		},
	}
	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			const block = 16
			m := parseDeclarations(t, func(w *spvWords) {
				for i, offset := range tt.offsets {
					w.emit(spirv.OpMemberDecorate, block, uint32(i), spirv.DecorationOffset, offset)
				}
				if tt.arrayStride != 0 {
					w.emit(spirv.OpDecorate, array, spirv.DecorationArrayStride, tt.arrayStride)
				}
				w.emit(spirv.OpTypeFloat, scalar, 32)
				w.emit(spirv.OpTypeVector, float2, scalar, 2)
				w.emit(spirv.OpTypeVector, float3, scalar, 3)
				w.emit(spirv.OpTypeInt, 13, 32, 0)
				w.emit(spirv.OpConstant, 13, 14, 2)
				w.emit(spirv.OpTypeArray, array, float3, 14)
				w.emit(spirv.OpTypeStruct, append([]uint32{block}, tt.members...)...)
			})
			layout, err := uniformLayoutOf(m, m.Type(block), 0, false)
			if err != nil {
				t.Fatal(err)
			}
			if layout.size != tt.blockSize || layout.align != tt.align {
				t.Fatalf("block size and alignment = %d, %d, want %d, %d", layout.size, layout.align, tt.blockSize, tt.align)
			}
			vector := layout.fields[tt.vectorMember].layout
			if tt.arrayStride != 0 {
				vector = vector.elem
			}
			if vector.size != tt.vectorSize || vector.typeName != tt.vectorType {
				t.Errorf("vector size and type = %d, %s, want %d, %s", vector.size, vector.typeName, tt.vectorSize, tt.vectorType)
			}
		})
	}
}

// fragmentSPIRV returns a fragment shader that loads the float4 input %7,
// runs the instructions of body to compute the float4 %22, and writes %22 to
// the color output. The module imports GLSL.std.450 as %21 and declares a
// combined image sampler %34 at binding 0, the bool4 type %11, the float2
// type %30, the float3 type %38, the int4 type %40, and the float2 constant
// %36. IDs from 41 up to 63 are free for body to use.
func fragmentSPIRV(body func(w *spvWords)) spvWords {
	w := spvWords{0x07230203, 0x00010500, 0, 64, 0}
	w.emit(spirv.OpCapability, spirv.CapabilityShader)
	w.emit(spirv.OpExtInstImport, append([]uint32{21}, spvparse.EncodeString("GLSL.std.450")...)...)
	w.emit(spirv.OpMemoryModel, spirv.AddressingModelLogical, spirv.MemoryModelGLSL450)
	w.emit(spirv.OpEntryPoint, append(append([]uint32{4, 2}, spvparse.EncodeString("triangle")...), 9, 20, 34)...)
	w.emit(spirv.OpExecutionMode, 2, spirv.ExecutionModeOriginUpperLeft)
	w.emit(spirv.OpDecorate, 9, spirv.DecorationLocation, 0)
	w.emit(spirv.OpDecorate, 20, spirv.DecorationLocation, 0)
	w.emit(spirv.OpDecorate, 34, spirv.DecorationBinding, 0)
	w.emit(spirv.OpDecorate, 34, spirv.DecorationDescriptorSet, 0)
	w.emit(spirv.OpTypeVoid, 1)
	w.emit(spirv.OpTypeFunction, 3, 1)
	w.emit(spirv.OpTypeFloat, 5, 32)
	w.emit(spirv.OpTypeVector, 6, 5, 4)
	w.emit(spirv.OpTypeVector, 30, 5, 2)
	w.emit(spirv.OpTypeVector, 38, 5, 3)
	w.emit(spirv.OpTypeInt, 39, 32, 1)
	w.emit(spirv.OpTypeVector, 40, 39, 4)
	w.emit(spirv.OpTypeBool, 10)
	w.emit(spirv.OpTypeVector, 11, 10, 4)
	w.emit(spirv.OpTypeImage, 31, 5, 1, 0, 0, 0, 1, 0)
	w.emit(spirv.OpTypeSampledImage, 32, 31)
	w.emit(spirv.OpTypePointer, 8, spirv.StorageClassInput, 6)
	w.emit(spirv.OpTypePointer, 17, spirv.StorageClassOutput, 6)
	w.emit(spirv.OpTypePointer, 33, spirv.StorageClassUniformConstant, 32)
	w.emit(spirv.OpConstant, 5, 35, 0)
	w.emit(spirv.OpConstantComposite, 30, 36, 35, 35)
	w.emit(spirv.OpVariable, 8, 9, spirv.StorageClassInput)
	w.emit(spirv.OpVariable, 17, 20, spirv.StorageClassOutput)
	w.emit(spirv.OpVariable, 33, 34, spirv.StorageClassUniformConstant)
	w.emit(spirv.OpFunction, 1, 2, 0, 3)
	w.emit(spirv.OpLabel, 4)
	w.emit(spirv.OpLoad, 6, 7, 9)
	body(&w)
	w.emit(spirv.OpStore, 20, 22)
	w.emit(spirv.OpReturn)
	w.emit(spirv.OpFunctionEnd)
	return w
}

// glslInstruction returns a body that applies a float4 GLSL.std.450
// instruction to operands copies of %7.
func glslInstruction(code uint32, operands int) func(w *spvWords) {
	return func(w *spvWords) {
		args := []uint32{6, 22, 21, code}
		for range operands {
			args = append(args, 7)
		}
		w.emit(spirv.OpExtInst, args...)
	}
}

// intInstruction returns a body that converts %7 to int4, applies an int4
// GLSL.std.450 instruction to operands copies of it, and converts the result
// back to float4.
func intInstruction(code uint32, operands int) func(w *spvWords) {
	return func(w *spvWords) {
		w.emit(spirv.OpConvertFToS, 40, 41, 7)
		args := []uint32{40, 42, 21, code}
		for range operands {
			args = append(args, 41)
		}
		w.emit(spirv.OpExtInst, args...)
		w.emit(spirv.OpConvertSToF, 6, 22, 42)
	}
}

const (
	airFloatToInt = "air.convert.s.v4i32.f.v4f32"
	airIntToFloat = "air.convert.f.v4f32.s.v4i32"
)

func TestLowerGLSLInstructions(t *testing.T) {
	for _, tc := range []struct {
		name string
		body func(w *spvWords)
		want []string
	}{
		{"Sin", glslInstruction(spirv.GLSLstd450Sin, 1), []string{"air.fast_sin.v4f32"}},
		{"Pow", glslInstruction(spirv.GLSLstd450Pow, 2), []string{"air.fast_powr.v4f32"}},
		{"FMix", glslInstruction(spirv.GLSLstd450FMix, 3), []string{"air.mix.v4f32"}},
		{"NClamp", glslInstruction(spirv.GLSLstd450NClamp, 3), []string{"air.fast_clamp.v4f32"}},
		{"Normalize", glslInstruction(spirv.GLSLstd450Normalize, 1), []string{"air.dot.v4f32", "air.fast_rsqrt.f32"}},
		{"Length and Normalize of scalars", func(w *spvWords) {
			w.emit(spirv.OpCompositeExtract, 5, 41, 7, 0)
			w.emit(spirv.OpExtInst, 5, 42, 21, spirv.GLSLstd450Length, 41)
			w.emit(spirv.OpExtInst, 5, 43, 21, spirv.GLSLstd450Normalize, 41)
			w.emit(spirv.OpCompositeConstruct, 6, 22, 42, 43, 42, 43)
		}, []string{"air.fast_fabs.f32", "air.sign.f32"}},
		{"Step", glslInstruction(spirv.GLSLstd450Step, 2), []string{"air.convert.f.v4f32.u.v4i1"}},
		{"SmoothStep", glslInstruction(spirv.GLSLstd450SmoothStep, 3), []string{"air.fast_clamp.v4f32"}},
		{"Round", glslInstruction(spirv.GLSLstd450Round, 1), []string{"air.fast_round.v4f32"}},
		{"RoundEven", glslInstruction(spirv.GLSLstd450RoundEven, 1), []string{"air.fast_rint.v4f32"}},
		{"Trunc", glslInstruction(spirv.GLSLstd450Trunc, 1), []string{"air.fast_trunc.v4f32"}},
		{"Ceil", glslInstruction(spirv.GLSLstd450Ceil, 1), []string{"air.fast_ceil.v4f32"}},
		{"FSign", glslInstruction(spirv.GLSLstd450FSign, 1), []string{"air.sign.v4f32"}},
		{"Log", glslInstruction(spirv.GLSLstd450Log, 1), []string{"air.fast_log.v4f32"}},
		{"Exp2", glslInstruction(spirv.GLSLstd450Exp2, 1), []string{"air.fast_exp2.v4f32"}},
		{"Log2", glslInstruction(spirv.GLSLstd450Log2, 1), []string{"air.fast_log2.v4f32"}},
		{"Fma", glslInstruction(spirv.GLSLstd450Fma, 3), []string{"air.fma.v4f32"}},
		{"Radians", glslInstruction(spirv.GLSLstd450Radians, 1), nil},
		{"Degrees", glslInstruction(spirv.GLSLstd450Degrees, 1), nil},
		{"Reflect", glslInstruction(spirv.GLSLstd450Reflect, 2), []string{"air.dot.v4f32"}},
		{"Distance of vectors", func(w *spvWords) {
			w.emit(spirv.OpExtInst, 5, 41, 21, spirv.GLSLstd450Distance, 7, 7)
			w.emit(spirv.OpCompositeConstruct, 6, 22, 41, 41, 41, 41)
		}, []string{"air.dot.v4f32", "air.fast_sqrt.f32"}},
		{"Distance of scalars", func(w *spvWords) {
			w.emit(spirv.OpCompositeExtract, 5, 41, 7, 0)
			w.emit(spirv.OpCompositeExtract, 5, 42, 7, 1)
			w.emit(spirv.OpExtInst, 5, 43, 21, spirv.GLSLstd450Distance, 41, 42)
			w.emit(spirv.OpCompositeConstruct, 6, 22, 43, 43, 43, 43)
		}, []string{"air.fast_fabs.f32"}},
		{"Cross", func(w *spvWords) {
			w.emit(spirv.OpVectorShuffle, 38, 41, 7, 7, 0, 1, 2)
			w.emit(spirv.OpVectorShuffle, 38, 42, 7, 7, 3, 2, 1)
			w.emit(spirv.OpExtInst, 38, 43, 21, spirv.GLSLstd450Cross, 41, 42)
			w.emit(spirv.OpVectorShuffle, 6, 22, 43, 43, 0, 1, 2, 0)
		}, nil},
		{"SMin", intInstruction(spirv.GLSLstd450SMin, 2), []string{airFloatToInt, "air.min.s.v4i32", airIntToFloat}},
		{"SMax", intInstruction(spirv.GLSLstd450SMax, 2), []string{airFloatToInt, "air.max.s.v4i32", airIntToFloat}},
		{"UMin", intInstruction(spirv.GLSLstd450UMin, 2), []string{airFloatToInt, "air.min.u.v4i32", airIntToFloat}},
		{"UMax", intInstruction(spirv.GLSLstd450UMax, 2), []string{airFloatToInt, "air.max.u.v4i32", airIntToFloat}},
		{"UClamp", intInstruction(spirv.GLSLstd450UClamp, 3), []string{airFloatToInt, "air.clamp.u.v4i32", airIntToFloat}},
		{"SSign", intInstruction(spirv.GLSLstd450SSign, 1), []string{airFloatToInt, "air.clamp.s.v4i32", airIntToFloat}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			shader, err := lowerWords(fragmentSPIRV(tc.body))
			if err != nil {
				t.Fatal(err)
			}
			var calls []string
			for _, fn := range shader.module.functions[1:] {
				calls = append(calls, fn.name)
			}
			if !slices.Equal(calls, tc.want) {
				t.Errorf("got intrinsics %v, want %v", calls, tc.want)
			}
			checkLibrary(t, encodeLibrary(shader, wrapBitcode(encodeAIR(shader))), 1)
		})
	}
}

func TestRejectUnsupportedInstructions(t *testing.T) {
	for _, tc := range []struct {
		name string
		body func(w *spvWords)
		want string
	}{
		{"GLSL Asin", glslInstruction(16, 1), "unsupported GLSL.std.450 instruction 16"},
		{"GLSL Sin with two operands", glslInstruction(spirv.GLSLstd450Sin, 2), "invalid operands for GLSL.std.450 instruction 13"},
		{"GLSL Length of a vector result", glslInstruction(spirv.GLSLstd450Length, 1), "invalid operands for GLSL.std.450 instruction 66"},
		{"GLSL Normalize of an integer", func(w *spvWords) {
			w.emit(spirv.OpConvertFToS, 40, 41, 7)
			w.emit(spirv.OpCompositeExtract, 39, 42, 41, 0)
			w.emit(spirv.OpExtInst, 39, 43, 21, spirv.GLSLstd450Normalize, 42)
		}, "invalid operands for GLSL.std.450 instruction 69"},
		{"IsNan of an integer", func(w *spvWords) {
			w.emit(spirv.OpConvertFToS, 40, 41, 7)
			w.emit(spirv.OpIsNan, 11, 42, 41)
		}, "SPIR-V opcode 156"},
		{"GLSL Distance of a vector result", glslInstruction(spirv.GLSLstd450Distance, 2), "invalid operands for GLSL.std.450 instruction 67"},
		{"GLSL Cross of float4", glslInstruction(spirv.GLSLstd450Cross, 2), "invalid operands for GLSL.std.450 instruction 68"},
		{"GLSL integer Floor", intInstruction(spirv.GLSLstd450Floor, 1), "unsupported integer GLSL.std.450 instruction 8"},
		{"FMod", func(w *spvWords) { w.emit(141, 6, 22, 7, 7) }, "SPIR-V opcode 141 at word 134: unsupported instruction"},
		{"sample with MinLod", func(w *spvWords) {
			w.emit(spirv.OpLoad, 32, 41, 34)
			w.emit(spirv.OpImageSampleImplicitLod, 6, 22, 41, 36, 0x80, 35)
		}, "unsupported image operands 0x80"},
		{"explicit LOD sample with a bias", func(w *spvWords) {
			w.emit(spirv.OpLoad, 32, 41, 34)
			w.emit(spirv.OpImageSampleExplicitLod, 6, 22, 41, 36, spirv.ImageOperandsBias|spirv.ImageOperandsLod, 35, 35)
		}, "invalid image sampling operands"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			_, err := Compile(spvparse.FromWords(fragmentSPIRV(tc.body)))
			if err == nil || !strings.Contains(err.Error(), tc.want) {
				t.Fatalf("expected %q, got %v", tc.want, err)
			}
		})
	}
}

func TestCompileSampledFragment(t *testing.T) {
	words := fragmentSPIRV(func(w *spvWords) {
		w.emit(spirv.OpLoad, 32, 41, 34)
		w.emit(spirv.OpImageSampleExplicitLod, 6, 22, 41, 36, spirv.ImageOperandsLod, 35)
	})
	library, err := Compile(spvparse.FromWords(words))
	if err != nil {
		t.Fatal(err)
	}
	checkLibrary(t, library, 1)
}

func TestSampleWithBias(t *testing.T) {
	shader, err := lowerWords(fragmentSPIRV(func(w *spvWords) {
		w.emit(spirv.OpLoad, 32, 41, 34)
		w.emit(spirv.OpCompositeExtract, 5, 42, 7, 3)
		w.emit(spirv.OpImageSampleImplicitLod, 6, 22, 41, 36, spirv.ImageOperandsBias, 42)
	}))
	if err != nil {
		t.Fatal(err)
	}
	m := shader.module
	sample := slices.IndexFunc(m.body, func(inst *llvmInstruction) bool { return inst.code == llvmCall })
	if sample < 0 {
		t.Fatal("missing sample call")
	}
	// The call operands are the flags, the function type and value, and the
	// texture, sampler, coordinates, offset flag, offset, explicit LOD flag,
	// and LOD or bias.
	args := m.body[sample].operands[4:]
	bias := args[6].value
	if args[5].value != m.bool(false) || bias.typ != m.float() || bias == m.floatBits(0) {
		t.Fatal("an implicit LOD sample must pass its bias in the LOD argument")
	}
	extract := slices.IndexFunc(m.body, func(inst *llvmInstruction) bool { return inst.value == bias })
	if extract < 0 || m.body[extract].code != llvmExtractElement {
		t.Fatal("the bias must be the extracted input component")
	}
	checkLibrary(t, encodeLibrary(shader, wrapBitcode(encodeAIR(shader))), 1)
}

func TestFastMathFlags(t *testing.T) {
	shader, err := lowerWords(fragmentSPIRV(func(w *spvWords) {
		w.emit(spirv.OpFAdd, 6, 41, 7, 7)
		w.emit(spirv.OpExtInst, 6, 22, 21, spirv.GLSLstd450Step, 41, 7)
	}))
	if err != nil {
		t.Fatal(err)
	}
	var binary, compare *llvmInstruction
	for _, inst := range shader.module.body {
		switch inst.code {
		case llvmBinOp:
			binary = inst
		case llvmCompare:
			compare = inst
		}
	}
	if binary == nil || len(binary.operands) != 4 || binary.operands[3].number != fastMath {
		t.Error("a floating-point add must carry the fast-math flags")
	}
	// Like HLSL and MSL, step(edge, x) compares x >= edge.
	if compare == nil || len(compare.operands) != 4 || compare.operands[2].number != fcmpOGE ||
		compare.operands[3].number != fastMath {
		t.Error("Step must compare with oge and carry the fast-math flags")
	}

	shader, err = lowerWords(fragmentSPIRV(glslInstruction(spirv.GLSLstd450Sin, 1)))
	if err != nil {
		t.Fatal(err)
	}
	call := shader.module.body[slices.IndexFunc(shader.module.body, func(inst *llvmInstruction) bool { return inst.code == llvmCall })]
	if call.operands[1].number != callExplicitType|callFastMath || call.operands[2].number != fastMath {
		t.Error("a call that returns a floating-point value must carry the fast-math flags")
	}
}

func TestSelectFastMathFlags(t *testing.T) {
	shader, err := lowerWords(fragmentSPIRV(func(w *spvWords) {
		w.emit(spirv.OpCompositeExtract, 5, 41, 7, 0)
		w.emit(spirv.OpFOrdLessThan, 10, 42, 41, 41)
		w.emit(spirv.OpSelect, 5, 43, 42, 41, 41)
		w.emit(spirv.OpSelect, 6, 44, 42, 7, 7)
		w.emit(spirv.OpVectorTimesScalar, 6, 45, 44, 43)
		w.emit(spirv.OpFOrdLessThan, 11, 46, 7, 7)
		w.emit(spirv.OpSelect, 6, 22, 46, 7, 45)
	}))
	if err != nil {
		t.Fatal(err)
	}
	// The flags follow the MSL of spirv-cross: c ? a : b for a scalar, which
	// has every flag, c ? a : b for a vector with a scalar condition, which
	// has none, and select() for a vector condition, which keeps NaNs and
	// infinities.
	var flags []uint64
	for _, inst := range shader.module.body {
		if inst.code != llvmSelect {
			continue
		}
		switch len(inst.operands) {
		case 3:
			flags = append(flags, 0)
		case 4:
			flags = append(flags, inst.operands[3].number)
		}
	}
	want := []uint64{fastMath, 0, fastMath &^ (fastMathNoNaNs | fastMathNoInfs)}
	if !slices.Equal(flags, want) {
		t.Errorf("got select flags %#x, want %#x", flags, want)
	}
	checkLibrary(t, encodeLibrary(shader, wrapBitcode(encodeAIR(shader))), 1)
}

func TestIsNanAndIsInf(t *testing.T) {
	shader, err := lowerWords(fragmentSPIRV(func(w *spvWords) {
		w.emit(spirv.OpIsNan, 11, 41, 7)
		w.emit(spirv.OpIsInf, 11, 42, 7)
		w.emit(spirv.OpLogicalOr, 11, 43, 41, 42)
		w.emit(spirv.OpSelect, 6, 22, 43, 7, 7)
	}))
	if err != nil {
		t.Fatal(err)
	}
	// The fast-math flags let the GPU compiler assume that no float is NaN
	// or infinite, so the tests must compare the bits as integers.
	var predicates []uint64
	for _, inst := range shader.module.body {
		if inst.code != llvmCompare {
			continue
		}
		if len(inst.operands) != 3 {
			t.Error("the comparisons must not carry fast-math flags")
		}
		predicates = append(predicates, inst.operands[2].number)
	}
	if !slices.Equal(predicates, []uint64{icmpUGT, icmpEQ}) {
		t.Errorf("got predicates %v, want ugt for IsNan and eq for IsInf", predicates)
	}
	checkLibrary(t, encodeLibrary(shader, wrapBitcode(encodeAIR(shader))), 1)
}
