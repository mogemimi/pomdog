// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import "github.com/mogemimi/pomdog/tools/pkg/spirv"

// constant is a SPIR-V constant flattened to the bits of its scalars. True is
// all ones, and undefined values are zero.
type constant struct {
	typ  *spirv.Type
	bits []uint32
}

// flattenConstants flattens the constants and the undefined values of m.
func flattenConstants(m *spirv.Module) map[uint32]*constant {
	constants := make(map[uint32]*constant, len(m.Constants))
	for _, c := range m.Constants {
		flat := &constant{typ: c.Type}
		switch c.Op {
		case spirv.OpUndef, spirv.OpConstantNull:
			flat.bits = make([]uint32, c.Type.Size)
		case spirv.OpConstantTrue:
			flat.bits = []uint32{0xffffffff}
		case spirv.OpConstantFalse:
			flat.bits = []uint32{0}
		case spirv.OpConstant:
			flat.bits = []uint32{c.Value}
		case spirv.OpConstantComposite:
			for _, part := range c.Constituents {
				flat.bits = append(flat.bits, constants[part.ID].bits...)
			}
		}
		constants[c.ID] = flat
	}
	return constants
}

// componentOffset returns the first flattened scalar and the type of the component of
// t at index.
func componentOffset(t *spirv.Type, index uint32) (int, *spirv.Type, bool) {
	elem := t.Component(index)
	if elem == nil {
		return 0, nil, false
	}
	return t.ScalarOffset(index), elem, true
}
