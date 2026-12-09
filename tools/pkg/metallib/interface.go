// Copyright mogemimi. Distributed under the MIT license.

package metallib

import (
	"cmp"
	"fmt"
	"slices"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
	"github.com/mogemimi/pomdog/tools/pkg/spvparse"
)

// stagePort binds a SPIR-V stage variable to an argument or a result member of
// the entry function.
type stagePort struct {
	variable *spirv.Variable
	arg      airArgument
}

// stageSlot identifies a stage variable by its location or its BuiltIn.
type stageSlot struct {
	storage, location uint32
	builtIn           bool
}

// comparePorts orders user varyings by location, followed by built-ins in the
// order of their kinds.
func comparePorts(a, b stagePort) int {
	builtInA, builtInB := a.arg.kind.isBuiltIn(), b.arg.kind.isBuiltIn()
	switch {
	case builtInA != builtInB && builtInA:
		return 1
	case builtInA != builtInB:
		return -1
	case builtInA:
		return cmp.Compare(a.arg.kind, b.arg.kind)
	}
	return cmp.Compare(a.arg.location, b.arg.location)
}

// bindInterface declares the arguments and the result of the entry function:
// the stage inputs, then the resources, and a structure of the stage outputs.
func (l *lowerer) bindInterface() error {
	m := l.m
	slots := make(map[stageSlot]bool)
	var inputs []stagePort
	// spirv.Parse checks that the interface lists every stage variable once.
	for _, id := range m.Interface {
		v := m.Variable(id)
		if v.Storage != spirv.StorageClassInput && v.Storage != spirv.StorageClassOutput {
			continue
		}
		p, err := newStagePort(m, v)
		if err != nil {
			return fmt.Errorf("stage variable %d: %w", id, err)
		}
		slot := stageSlot{storage: v.Storage, location: p.arg.location, builtIn: p.arg.kind.isBuiltIn()}
		if slot.builtIn {
			slot.location, _ = m.Decoration(id, spirv.DecorationBuiltIn)
		}
		if slots[slot] {
			return fmt.Errorf("duplicate stage interface slot on ID %d", id)
		}
		slots[slot] = true
		if v.Storage == spirv.StorageClassInput {
			inputs = append(inputs, p)
		} else {
			l.outputs = append(l.outputs, p)
		}
	}
	slices.SortFunc(inputs, comparePorts)
	slices.SortFunc(l.outputs, comparePorts)

	var resultTypes []*llvmType
	writesPosition := false
	for _, p := range l.outputs {
		resultTypes = append(resultTypes, l.irType(p.variable.Type))
		l.shader.results = append(l.shader.results, p.arg)
		writesPosition = writesPosition || p.arg.kind == kindPosition
	}
	if len(resultTypes) == 0 || (m.Stage == spvparse.ExecutionModelVertex && !writesPosition) {
		return fmt.Errorf("missing stage output or vertex Position")
	}

	// Stage outputs only need a stack slot when stores can occur on
	// different paths or through an address.
	for _, p := range l.outputs {
		v := p.variable
		out := &pointer{typ: v.Type, storage: v.Storage}
		if l.ir.blocks > 1 || l.addressable[v.ID] {
			out.memory = l.ir.alloca(l.irType(v.Type))
		}
		l.pointers[v.ID] = out
	}
	for _, p := range inputs {
		v := p.variable
		t := l.irType(v.Type)
		in := &pointer{typ: v.Type, storage: v.Storage, value: l.addArgument(t, p.arg)}
		if l.addressable[v.ID] {
			in.memory = l.ir.alloca(t)
			l.ir.store(in.memory, in.value, 4)
		}
		l.pointers[v.ID] = in
	}
	if err := l.bindResources(); err != nil {
		return err
	}
	l.result = l.ir.structure(true, resultTypes...)
	var params []*llvmType
	for _, p := range l.ir.params {
		params = append(params, p.typ)
	}
	l.ir.declare(l.shader.name, l.result, params)
	return nil
}

// addArgument appends an argument of type t to the entry function.
func (l *lowerer) addArgument(t *llvmType, arg airArgument) *llvmValue {
	p := &llvmValue{typ: t}
	l.ir.params = append(l.ir.params, p)
	l.shader.arguments = append(l.shader.arguments, arg)
	return p
}

// stageTypeName returns the MSL name of a scalar or vector type and the
// MTLDataType of a vertex attribute of the type, which is zero for bool.
func stageTypeName(t *spirv.Type) (string, byte) {
	var name string
	var metal byte
	switch scalar := t.Scalar(); scalar.Op {
	case spirv.OpTypeFloat:
		name, metal = "float", metalFloat
	case spirv.OpTypeInt:
		name, metal = "uint", metalUInt
		if scalar.Signed {
			name, metal = "int", metalInt
		}
	case spirv.OpTypeBool:
		name = "bool"
	}
	if name != "" && t.Op == spirv.OpTypeVector {
		name = fmt.Sprintf("%s%d", name, t.Count)
		if metal != 0 {
			metal += byte(t.Count - 1)
		}
	}
	return name, metal
}

func newStagePort(m *spirv.Module, v *spirv.Variable) (stagePort, error) {
	p := stagePort{variable: v}
	t := v.Type
	typeName, attributeType := stageTypeName(t)
	if typeName == "" {
		return p, fmt.Errorf("expected a scalar or vector stage type")
	}
	vertex := m.Stage == spvparse.ExecutionModelVertex
	input := v.Storage == spirv.StorageClassInput
	builtIn, isBuiltIn := m.Decoration(v.ID, spirv.DecorationBuiltIn)
	location, located := m.Decoration(v.ID, spirv.DecorationLocation)
	p.arg = airArgument{location: location, typeName: typeName, attributeType: attributeType}
	if isBuiltIn {
		if located {
			return p, fmt.Errorf("a built-in cannot also declare a location")
		}
		switch {
		case vertex && !input && builtIn == spirv.BuiltInPosition && typeName == "float4":
			p.arg.kind, p.arg.name = kindPosition, "position"
		case vertex && input && builtIn == spirv.BuiltInVertexIndex && t.Op == spirv.OpTypeInt:
			p.arg.kind, p.arg.name, p.arg.typeName = kindVertexID, "vertex_id", "uint"
		case vertex && input && builtIn == spirv.BuiltInInstanceIndex && t.Op == spirv.OpTypeInt:
			p.arg.kind, p.arg.name, p.arg.typeName = kindInstanceID, "instance_id", "uint"
		case vertex && input && builtIn == spirv.BuiltInBaseVertex && t.Op == spirv.OpTypeInt:
			p.arg.kind, p.arg.name, p.arg.typeName = kindBaseVertex, "base_vertex", "uint"
		case vertex && input && builtIn == spirv.BuiltInBaseInstance && t.Op == spirv.OpTypeInt:
			p.arg.kind, p.arg.name, p.arg.typeName = kindBaseInstance, "base_instance", "uint"
		case !vertex && input && builtIn == spirv.BuiltInFrontFacing && typeName == "bool":
			p.arg.kind, p.arg.name = kindFrontFacing, "front_facing"
		case !vertex && input && builtIn == spirv.BuiltInFragCoord && typeName == "float4":
			p.arg.kind, p.arg.name = kindPosition, "position"
			p.arg.interpolation = []string{"air.center", "air.no_perspective"}
		default:
			return p, fmt.Errorf("unsupported BuiltIn %d for %s", builtIn, typeName)
		}
		return p, nil
	}
	if !located || location >= maxStageLocations || attributeType == 0 {
		return p, fmt.Errorf("expected a supported stage location and type")
	}
	_, flat := m.Decoration(v.ID, spirv.DecorationFlat)
	_, linear := m.Decoration(v.ID, spirv.DecorationNoPerspective)
	_, centroid := m.Decoration(v.ID, spirv.DecorationCentroid)
	_, sample := m.Decoration(v.ID, spirv.DecorationSample)
	switch {
	case vertex && input:
		p.arg.kind, p.arg.name = kindVertexInput, fmt.Sprintf("attribute%d", location)
	case vertex:
		p.arg.kind, p.arg.name = kindVertexOutput, fmt.Sprintf("locn%d", location)
	case input:
		p.arg.kind, p.arg.name = kindFragmentInput, fmt.Sprintf("locn%d", location)
		if flat {
			p.arg.interpolation = []string{"air.flat"}
			break
		}
		if t.Scalar().Op == spirv.OpTypeInt {
			return p, fmt.Errorf("integer fragment inputs require Flat interpolation")
		}
		position, interpolation := "air.center", "air.perspective"
		if centroid {
			position = "air.centroid"
		}
		if sample {
			position = "air.sample"
		}
		if linear {
			interpolation = "air.no_perspective"
		}
		p.arg.interpolation = []string{position, interpolation}
	default:
		if location >= maxColorTargets {
			return p, fmt.Errorf("color location %d exceeds the Metal render target limit", location)
		}
		p.arg.kind, p.arg.name = kindRenderTarget, fmt.Sprintf("color%d", location)
	}
	return p, nil
}
