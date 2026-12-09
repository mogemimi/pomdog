// Copyright mogemimi. Distributed under the MIT license.

package spirv

import (
	"slices"
	"strings"
	"testing"

	"github.com/mogemimi/pomdog/tools/pkg/spvparse"
)

type words []uint32

func (w *words) emit(op uint32, operands ...uint32) {
	*w = append(*w, uint32(1+len(operands))<<16|op)
	*w = append(*w, operands...)
}

// testModule returns a fragment shader that reads the float4 input %9 at
// location 1, multiplies it by the second float4 of the uniform array %15 at
// binding 2, and writes the product to the color output %20. Its function
// variable %21 holds the product between the entry block and the next block.
// The float4 constant %23 has four float constants %30.
func testModule() words {
	w := words{MagicNumber, 0x00010500, 0, 40, 0}
	w.emit(OpCapability, CapabilityShader)
	w.emit(OpMemoryModel, AddressingModelLogical, MemoryModelGLSL450)
	w.emit(OpEntryPoint, append(append([]uint32{uint32(spvparse.ExecutionModelFragment), 2},
		spvparse.EncodeString("main")...), 9, 20, 15)...)
	w.emit(OpExecutionMode, 2, ExecutionModeOriginUpperLeft)
	w.emit(OpName, append([]uint32{15}, spvparse.EncodeString("Constants")...)...)
	w.emit(OpMemberName, append([]uint32{13, 0}, spvparse.EncodeString("colors")...)...)
	w.emit(OpDecorate, 9, DecorationLocation, 1)
	w.emit(OpDecorate, 20, DecorationLocation, 0)
	w.emit(OpDecorate, 12, DecorationArrayStride, 16)
	w.emit(OpMemberDecorate, 13, 0, DecorationOffset, 0)
	w.emit(OpDecorate, 13, DecorationBlock)
	w.emit(OpDecorate, 15, DecorationBinding, 2)
	w.emit(OpDecorate, 15, DecorationDescriptorSet, 0)
	w.emit(OpTypeVoid, 1)
	w.emit(OpTypeFunction, 3, 1)
	w.emit(OpTypeFloat, 5, 32)
	w.emit(OpTypeVector, 6, 5, 4)
	w.emit(OpTypeInt, 10, 32, 1)
	w.emit(OpConstant, 10, 11, 2)
	w.emit(OpConstantNull, 10, 16)
	w.emit(OpTypeArray, 12, 6, 11)
	w.emit(OpTypeStruct, 13, 12)
	w.emit(OpTypePointer, 8, StorageClassInput, 6)
	w.emit(OpTypePointer, 14, StorageClassUniform, 13)
	w.emit(OpTypePointer, 17, StorageClassOutput, 6)
	w.emit(OpTypePointer, 18, StorageClassUniform, 6)
	w.emit(OpTypePointer, 19, StorageClassFunction, 6)
	w.emit(OpConstant, 10, 22, 1)
	w.emit(OpConstant, 5, 30, 0x3f800000)
	w.emit(OpConstantComposite, 6, 23, 30, 30, 30, 30)
	w.emit(OpVariable, 8, 9, StorageClassInput)
	w.emit(OpVariable, 14, 15, StorageClassUniform)
	w.emit(OpVariable, 17, 20, StorageClassOutput)
	w.emit(OpFunction, 1, 2, 0, 3)
	w.emit(OpLabel, 4)
	w.emit(OpVariable, 19, 21, StorageClassFunction)
	w.emit(OpLoad, 6, 7, 9)
	w.emit(OpAccessChain, 18, 24, 15, 16, 22)
	w.emit(OpLoad, 6, 25, 24)
	w.emit(OpFMul, 6, 26, 7, 25)
	w.emit(OpStore, 21, 26)
	w.emit(OpBranch, 27)
	w.emit(OpLabel, 27)
	w.emit(OpLoad, 6, 28, 21)
	w.emit(OpStore, 20, 28)
	w.emit(OpReturn)
	w.emit(OpFunctionEnd)
	return w
}

func TestParse(t *testing.T) {
	m, err := Parse(spvparse.FromWords(testModule()))
	if err != nil {
		t.Fatal(err)
	}
	if m.Stage != spvparse.ExecutionModelFragment || m.EntryName != "main" || m.EntryID != 2 ||
		!slices.Equal(m.Interface, []uint32{9, 20, 15}) || m.Bound != 40 {
		t.Fatalf("unexpected entry point %v %q %d %v", m.Stage, m.EntryName, m.EntryID, m.Interface)
	}
	var ids []uint32
	for _, typ := range m.Types {
		ids = append(ids, typ.ID)
	}
	if !slices.Equal(ids, []uint32{1, 3, 5, 6, 10, 12, 13, 8, 14, 17, 18, 19}) {
		t.Errorf("types are not in module order: %v", ids)
	}
	block := m.Type(13)
	if block.Size != 8 || block.Length() != 1 || block.Component(0) != m.Type(12) || block.Component(1) != nil {
		t.Errorf("unexpected structure type %+v", block)
	}
	array := m.Type(12)
	if array.Count != 2 || array.Size != 8 || array.ScalarOffset(1) != 4 || !m.Type(10).Signed {
		t.Errorf("unexpected array type %+v", array)
	}
	if n, ok := m.IntConstant(11); !ok || n != 2 {
		t.Errorf("IntConstant(11) = %d, %v", n, ok)
	}
	if n, ok := m.IntConstant(16); !ok || n != 0 {
		t.Errorf("IntConstant(16) = %d, %v", n, ok)
	}
	if _, ok := m.IntConstant(30); ok {
		t.Error("a float constant must not be an integer constant")
	}
	if c := m.Constant(23); c == nil || len(c.Constituents) != 4 || c.Constituents[0] != m.Constant(30) {
		t.Errorf("unexpected composite constant %+v", c)
	}
	if stride, ok := m.Decoration(12, DecorationArrayStride); !ok || stride != 16 {
		t.Errorf("ArrayStride = %d, %v", stride, ok)
	}
	if _, ok := m.MemberDecoration(13, 0, DecorationOffset); !ok {
		t.Error("missing member Offset")
	}
	if _, ok := m.Decoration(13, DecorationBlock); !ok {
		t.Error("missing Block")
	}
	if m.Name(15) != "Constants" || m.MemberName(13, 0) != "colors" {
		t.Errorf("unexpected names %q, %q", m.Name(15), m.MemberName(13, 0))
	}
	if len(m.Globals) != 3 || m.Variable(15).Storage != StorageClassUniform || m.Variable(15).Type != block {
		t.Errorf("unexpected global variables %v", m.Globals)
	}
	if v := m.Variable(21); v == nil || v.Storage != StorageClassFunction || v.Type != m.Type(6) {
		t.Errorf("unexpected function variable %+v", v)
	}
	if len(m.Blocks) != 2 || m.Block(27) != m.Blocks[1] || len(m.Blocks[0].Body) != 6 ||
		m.Blocks[0].Term.Op != OpBranch || m.Blocks[1].Term.Op != OpReturn {
		t.Errorf("unexpected blocks %+v", m.Blocks)
	}
}

func TestRejectUnsupportedSPIRV(t *testing.T) {
	module := testModule()
	for _, tc := range []struct {
		name       string
		op         uint32
		wordOffset int
		word       uint32
		want       string
	}{
		{"big-endian module", OpNop, -5, 0x03022307, "expected a little-endian SPIR-V module"},
		{"truncated instruction", OpLabel, 0, 0xffff0000 | OpLabel, "invalid SPIR-V instruction length"},
		{"unknown capability", OpCapability, 1, 5, "unsupported capability 5"},
		{"compute entry point", OpEntryPoint, 1, 5, "unsupported execution model compute"},
		{"lower-left origin", OpExecutionMode, 2, 8, "unsupported execution mode 8"},
		{"unknown decoration", OpDecorate, 2, 3, "unsupported decoration 3"},
		{"64-bit float", OpTypeFloat, 2, 64, "unsupported type declaration"},
		{"storage buffer pointer", OpTypePointer, 2, 12, "unsupported type declaration"},
		{"long array", OpConstant, 3, 4097, "unsupported type declaration"},
		{"mistyped constituent", OpConstantComposite, 6, 11, "invalid composite constituent 11"},
		{"storage buffer variable", OpVariable, 3, 12, "unsupported global variable"},
		{"function control", OpFunction, 3, 1, "expected a parameterless entry function returning void"},
		{"duplicate result", OpFMul, 2, 25, "invalid or duplicate result ID 25"},
		{"missing interface", OpEntryPoint, 5, 15, "invalid or duplicate entry point interface ID 15"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			w := slices.Clone(module)
			for i := 5; i < len(w); i += int(w[i] >> 16) {
				if tc.op == OpNop || w[i]&0xffff == tc.op {
					w[i+tc.wordOffset] = tc.word
					break
				}
			}
			if _, err := Parse(spvparse.FromWords(w)); err == nil || !strings.Contains(err.Error(), tc.want) {
				t.Fatalf("expected %q, got %v", tc.want, err)
			}
		})
	}
}

func TestRejectFunctionVariableOutsideEntryBlock(t *testing.T) {
	w := testModule()
	for i := 5; i < len(w); i += int(w[i] >> 16) {
		if w[i]&0xffff == OpReturn {
			w = slices.Insert(w, i, 4<<16|OpVariable, 19, 29, StorageClassFunction)
			break
		}
	}
	if _, err := Parse(spvparse.FromWords(w)); err == nil || !strings.Contains(err.Error(), "expected a function variable in the entry block") {
		t.Fatalf("got %v", err)
	}
}

func TestRejectStageVariableMissingFromInterface(t *testing.T) {
	w := testModule()
	for i := 5; i < len(w); i += int(w[i] >> 16) {
		if w[i]&0xffff == OpEntryPoint {
			// Drop the output %20 and keep the input %9 and the uniform %15.
			w = slices.Delete(w, i+6, i+7)
			w[i] -= 1 << 16
			break
		}
	}
	if _, err := Parse(spvparse.FromWords(w)); err == nil || !strings.Contains(err.Error(), "stage variable 20 is missing from OpEntryPoint") {
		t.Fatalf("got %v", err)
	}
}
