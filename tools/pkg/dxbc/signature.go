// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import (
	"cmp"
	"encoding/binary"
	"fmt"
	"slices"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
	"github.com/mogemimi/pomdog/tools/pkg/spvparse"
)

// Component types of signature elements (D3D_REGISTER_COMPONENT_TYPE).
const (
	componentUint32  = 1
	componentSint32  = 2
	componentFloat32 = 3
)

// element is a signature element bound to a SPIR-V interface variable.
type element struct {
	variable *spirv.Variable
	name     string
	index    uint32 // semantic index
	sysValue uint32 // system value name stored in the signature
	dclName  uint32 // system value name of a dcl_*_siv or dcl_*_sgv declaration
	compType uint32
	interp   uint32 // interpolation mode of a pixel shader input
	register uint32
	start    uint8 // first component within the register
	count    uint8
	rwMask   uint8 // components read by an input or never written by an output
}

func (e *element) mask() uint8 {
	return uint8((1<<e.count)-1) << e.start
}

type signatures struct {
	inputs, outputs []*element
}

// buildSignatures assigns signature elements to the stage interface in the
// order and register layout that spirv-cross and fxc produce for the same
// shader, so that a converted shader links with an fxc-compiled one.
func buildSignatures(m *spirv.Module) (*signatures, error) {
	var inputs, outputs []*element
	// spirv.Parse checks that the interface lists distinct global variables.
	for _, id := range m.Interface {
		v := m.Variable(id)
		if v.Storage != spirv.StorageClassInput && v.Storage != spirv.StorageClassOutput {
			continue
		}
		e, err := newElement(m, v)
		if err != nil {
			return nil, err
		}
		if v.Storage == spirv.StorageClassInput {
			inputs = append(inputs, e)
		} else {
			outputs = append(outputs, e)
		}
	}
	// spirv-cross sorts user varyings by location and then appends built-in
	// variables in the order of their SPIR-V enumerants.
	order := func(a, b *element) int {
		return cmp.Compare(a.index, b.index)
	}
	slices.SortStableFunc(inputs, order)
	slices.SortStableFunc(outputs, order)

	vertex := m.Stage == spvparse.ExecutionModelVertex
	if vertex {
		for i, e := range inputs {
			e.register = uint32(i)
		}
		packVaryings(outputs)
	} else {
		packVaryings(inputs)
		for _, e := range outputs {
			e.register = e.index
		}
	}
	if err := checkOverlaps(inputs); err != nil {
		return nil, err
	}
	if err := checkOverlaps(outputs); err != nil {
		return nil, err
	}
	return &signatures{inputs: inputs, outputs: outputs}, nil
}

func newElement(m *spirv.Module, v *spirv.Variable) (*element, error) {
	t := v.Type
	if !t.IsScalar() && t.Op != spirv.OpTypeVector {
		return nil, fmt.Errorf("stage variable %q must be a scalar or a vector", m.Name(v.ID))
	}
	e := &element{variable: v, count: uint8(t.Size), interp: interpolationLinear}
	switch s := t.Scalar(); {
	case s.Op == spirv.OpTypeFloat:
		e.compType = componentFloat32
	case s.Op == spirv.OpTypeInt && s.Signed:
		e.compType = componentSint32
	default:
		e.compType = componentUint32
	}
	vertex := m.Stage == spvparse.ExecutionModelVertex
	if builtIn, ok := m.Decoration(v.ID, spirv.DecorationBuiltIn); ok {
		switch {
		case builtIn == spirv.BuiltInPosition && vertex && v.Storage == spirv.StorageClassOutput:
			e.name, e.sysValue = "SV_Position", namePosition
		case builtIn == spirv.BuiltInFragCoord && !vertex && v.Storage == spirv.StorageClassInput:
			e.name, e.sysValue, e.interp = "SV_Position", namePosition, interpolationNoPerspective
		case builtIn == spirv.BuiltInFrontFacing && !vertex && v.Storage == spirv.StorageClassInput:
			e.name, e.sysValue, e.interp = "SV_IsFrontFace", nameIsFrontFace, interpolationConstant
		case builtIn == spirv.BuiltInVertexIndex && vertex && v.Storage == spirv.StorageClassInput:
			e.name, e.sysValue = "SV_VertexID", nameVertexID
		case builtIn == spirv.BuiltInInstanceIndex && vertex && v.Storage == spirv.StorageClassInput:
			e.name, e.sysValue = "SV_InstanceID", nameInstanceID
		default:
			return nil, fmt.Errorf("unsupported built-in %d on stage variable %q", builtIn, m.Name(v.ID))
		}
		// Sort built-ins after user varyings in the order of their enumerants.
		e.dclName = e.sysValue
		e.index = 1<<16 + builtIn
		if e.sysValue == namePosition && e.count != 4 || e.sysValue != namePosition && e.count != 1 {
			return nil, fmt.Errorf("invalid type of built-in %d", builtIn)
		}
		return e, nil
	}
	location, ok := m.Decoration(v.ID, spirv.DecorationLocation)
	if !ok {
		return nil, fmt.Errorf("stage variable %q has no location", m.Name(v.ID))
	}
	e.index = location
	if !vertex && v.Storage == spirv.StorageClassOutput {
		e.name = "SV_Target"
		if location > 7 {
			return nil, fmt.Errorf("render target location %d is out of range", location)
		}
	} else {
		e.name = "TEXCOORD"
	}
	_, flat := m.Decoration(v.ID, spirv.DecorationFlat)
	_, noPerspective := m.Decoration(v.ID, spirv.DecorationNoPerspective)
	_, centroid := m.Decoration(v.ID, spirv.DecorationCentroid)
	if _, sample := m.Decoration(v.ID, spirv.DecorationSample); sample {
		return nil, fmt.Errorf("stage variable %q uses Sample interpolation, which Shader Model 4.0 lacks", m.Name(v.ID))
	}
	switch {
	case flat || e.compType != componentFloat32:
		e.interp = interpolationConstant
	case noPerspective && centroid:
		e.interp = interpolationNoPerspectiveCent
	case noPerspective:
		e.interp = interpolationNoPerspective
	case centroid:
		e.interp = interpolationLinearCentroid
	}
	return e, nil
}

// packVaryings places each element, in declaration order, in the compatible
// register with the most free components, preferring the lowest register on a
// tie, as fxc packs interpolated stage variables. System values take a register
// of their own.
func packVaryings(elements []*element) {
	type slot struct {
		used     uint8
		compType uint32
		interp   uint32
		shared   bool
	}
	var slots []slot
	for _, e := range elements {
		best := -1
		if e.sysValue == nameUndefined {
			for r, s := range slots {
				if s.shared && s.compType == e.compType && s.interp == e.interp && 4-s.used >= e.count &&
					(best < 0 || s.used < slots[best].used) {
					best = r
				}
			}
		}
		if best < 0 {
			best = len(slots)
			slots = append(slots, slot{compType: e.compType, interp: e.interp, shared: e.sysValue == nameUndefined})
		}
		e.register, e.start = uint32(best), slots[best].used
		slots[best].used += e.count
	}
}

func checkOverlaps(elements []*element) error {
	used := make(map[uint32]uint8)
	for _, e := range elements {
		if used[e.register]&e.mask() != 0 {
			return fmt.Errorf("stage variables overlap at register %d", e.register)
		}
		used[e.register] |= e.mask()
	}
	return nil
}

// encodeSignature writes an ISGN or OSGN chunk.
func encodeSignature(elements []*element) []byte {
	sorted := slices.Clone(elements)
	slices.SortStableFunc(sorted, func(a, b *element) int {
		if c := cmp.Compare(a.register, b.register); c != 0 {
			return c
		}
		return cmp.Compare(a.start, b.start)
	})
	le := binary.LittleEndian
	data := le.AppendUint32(nil, uint32(len(sorted)))
	data = le.AppendUint32(data, 8)
	tableSize := 8 + 24*len(sorted)
	var names []byte
	offsets := make(map[string]int)
	for _, e := range sorted {
		offset, ok := offsets[e.name]
		if !ok {
			offset = tableSize + len(names)
			offsets[e.name] = offset
			names = append(append(names, e.name...), 0)
		}
		data = le.AppendUint32(data, uint32(offset))
		data = le.AppendUint32(data, e.semanticIndex())
		data = le.AppendUint32(data, e.sysValue)
		data = le.AppendUint32(data, e.compType)
		data = le.AppendUint32(data, e.register)
		data = append(data, e.mask(), e.rwMask, 0, 0)
	}
	data = append(data, names...)
	for len(data)%4 != 0 {
		data = append(data, 0xab)
	}
	return data
}

func (e *element) semanticIndex() uint32 {
	if e.sysValue != nameUndefined {
		return 0
	}
	return e.index
}
