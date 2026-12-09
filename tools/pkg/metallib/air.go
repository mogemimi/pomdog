// Copyright mogemimi. Distributed under the MIT license.

package metallib

import (
	"fmt"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
	"github.com/mogemimi/pomdog/tools/pkg/spvparse"
)

const (
	airMajor = 2
	airMinor = 5
	mslMajor = 2
	mslMinor = 1

	airTriple     = "air64_v25-apple-macosx13.0.0"
	airDataLayout = "e-p:64:64:64-i1:8:8-i8:8:8-i16:16:16-i32:32:32-i64:64:64-f32:32:32-f64:64:64-" +
		"v16:16:16-v24:32:32-v32:32:32-v48:64:64-v64:64:64-v96:128:128-v128:128:128-" +
		"v192:256:256-v256:256:256-v512:512:512-v1024:1024:1024-n8:16:32"

	maxStageLocations = 31
	maxColorTargets   = 8
	maxBuffers        = 31
	maxTextures       = 128
	maxRWTextures     = 8
	maxSamplers       = 16

	// MTLDataType values of vertex attributes. Vectors follow their scalar.
	metalFloat = 3
	metalInt   = 29
	metalUInt  = 33
)

// argumentKind is the AIR kind of an argument or a result member of the entry
// function.
type argumentKind uint8

const (
	kindVertexInput argumentKind = iota
	kindVertexOutput
	kindFragmentInput
	kindRenderTarget

	// Built-ins follow the user varyings in this order.
	kindBaseInstance
	kindBaseVertex
	kindFrontFacing
	kindInstanceID
	kindPosition
	kindVertexID

	kindBuffer
	kindTexture
	kindSampler
)

var argumentKindNames = [...]string{
	kindVertexInput:   "air.vertex_input",
	kindVertexOutput:  "air.vertex_output",
	kindFragmentInput: "air.fragment_input",
	kindRenderTarget:  "air.render_target",
	kindBaseInstance:  "air.base_instance",
	kindBaseVertex:    "air.base_vertex",
	kindFrontFacing:   "air.front_facing",
	kindInstanceID:    "air.instance_id",
	kindPosition:      "air.position",
	kindVertexID:      "air.vertex_id",
	kindBuffer:        "air.buffer",
	kindTexture:       "air.texture",
	kindSampler:       "air.sampler",
}

func (k argumentKind) String() string { return argumentKindNames[k] }

func (k argumentKind) isBuiltIn() bool { return k >= kindBaseInstance && k <= kindVertexID }

// airArgument describes an argument or a result member of the entry function.
type airArgument struct {
	kind          argumentKind
	name          string
	typeName      string
	location      uint32         // location, or the slot of a resource
	attributeType byte           // MTLDataType of a vertex input
	interpolation []string       // qualifiers of a fragment input
	layout        *uniformLayout // storage layout of a uniform buffer
}

// airShader is the entry function of a library and its AIR module.
type airShader struct {
	stage     spvparse.ExecutionModel
	name      string
	arguments []airArgument
	results   []airArgument
	module    llvmModule
}

const (
	metadataString = 1
	metadataValue  = 2
	metadataNode   = 3
	metadataName   = 4
	metadataNamed  = 10
)

type metadataRecord struct {
	code     uint64
	text     string
	operands []uint64
	value    *llvmValue
}

// Tuple operands use one-based metadata IDs. Named metadata lists use
// zero-based IDs. Name records do not allocate metadata IDs.
type airMetadata struct {
	ir      *llvmModule
	records []metadataRecord
	count   uint64
}

func (m *airMetadata) string(s string) uint64 {
	m.records = append(m.records, metadataRecord{code: metadataString, text: s})
	m.count++
	return m.count
}

func (m *airMetadata) value(v *llvmValue) uint64 {
	m.records = append(m.records, metadataRecord{code: metadataValue, value: v})
	m.count++
	return m.count
}

func (m *airMetadata) integer(n uint64) uint64 {
	return m.value(m.ir.int32(uint32(n)))
}

func (m *airMetadata) tuple(operands ...uint64) uint64 {
	m.records = append(m.records, metadataRecord{code: metadataNode, operands: operands})
	m.count++
	return m.count
}

func (m *airMetadata) named(name string, nodes ...uint64) {
	ids := make([]uint64, len(nodes))
	for i, node := range nodes {
		ids[i] = node - 1
	}
	m.records = append(m.records, metadataRecord{code: metadataName, text: name},
		metadataRecord{code: metadataNamed, operands: ids})
}

func (m *airMetadata) argument(v airArgument, fields []uint64) uint64 {
	return m.tuple(append(fields, m.string("air.arg_type_name"), m.string(v.typeName),
		m.string("air.arg_name"), m.string(v.name))...)
}

func (m *airMetadata) structMetadata(layout *uniformLayout) uint64 {
	var fields []uint64
	for _, field := range layout.fields {
		member := field.layout
		size, count := member.size, uint64(0)
		if member.typ.Op == spirv.OpTypeArray {
			size, count = member.stride, uint64(member.typ.Count)
			member = member.elem
		}
		if len(member.fields) > 0 {
			fields = append(fields, m.string("air.struct_type_info"), m.structMetadata(member))
		}
		fields = append(fields, m.integer(field.offset), m.integer(size), m.integer(count),
			m.string(member.typeName), m.string(field.name))
	}
	return m.tuple(fields...)
}

func buildAIRMetadata(s *airShader) airMetadata {
	m := airMetadata{ir: &s.module}
	var arguments, results []uint64
	for i, v := range s.arguments {
		fields := []uint64{m.integer(uint64(i)), m.string(v.kind.String())}
		switch v.kind {
		case kindVertexInput, kindTexture, kindSampler:
			fields = append(fields, m.string("air.location_index"), m.integer(uint64(v.location)), m.integer(1))
			if v.kind == kindTexture {
				fields = append(fields, m.string("air.sample"))
			}
		case kindBuffer:
			fields = append(fields, m.string("air.buffer_size"), m.integer(v.layout.size),
				m.string("air.location_index"), m.integer(uint64(v.location)), m.integer(1),
				m.string("air.read"), m.string("air.address_space"), m.integer(2),
				m.string("air.struct_type_info"), m.structMetadata(v.layout),
				m.string("air.arg_type_size"), m.integer(v.layout.size),
				m.string("air.arg_type_align_size"), m.integer(v.layout.align))
		case kindFragmentInput:
			fields = append(fields, m.string(varyingSemantic(v.location)))
		}
		for _, qualifier := range v.interpolation {
			fields = append(fields, m.string(qualifier))
		}
		arguments = append(arguments, m.argument(v, fields))
	}
	for _, v := range s.results {
		fields := []uint64{m.string(v.kind.String())}
		switch v.kind {
		case kindVertexOutput:
			fields = append(fields, m.string(varyingSemantic(v.location)))
		case kindRenderTarget:
			fields = append(fields, m.integer(uint64(v.location)), m.integer(0))
		}
		results = append(results, m.argument(v, fields))
	}
	entry := m.tuple(m.value(s.module.functions[0].value), m.tuple(results...), m.tuple(arguments...))
	if s.stage == spvparse.ExecutionModelVertex {
		m.named("air.vertex", entry)
	} else {
		m.named("air.fragment", entry)
	}
	m.named("air.version", m.tuple(m.integer(airMajor), m.integer(airMinor), m.integer(0)))
	m.named("air.language_version", m.tuple(m.string("Metal"), m.integer(mslMajor), m.integer(mslMinor), m.integer(0)))
	m.named("air.compile_options",
		m.tuple(m.string("air.compile.denorms_disable")),
		m.tuple(m.string("air.compile.fast_math_disable")),
		m.tuple(m.string("air.compile.framebuffer_fetch_disable")))
	m.named("llvm.module.flags",
		m.tuple(m.integer(moduleFlagMaximum), m.string("air.max_device_buffers"), m.integer(maxBuffers)),
		m.tuple(m.integer(moduleFlagMaximum), m.string("air.max_constant_buffers"), m.integer(maxBuffers)),
		m.tuple(m.integer(moduleFlagMaximum), m.string("air.max_threadgroup_buffers"), m.integer(maxBuffers)),
		m.tuple(m.integer(moduleFlagMaximum), m.string("air.max_textures"), m.integer(maxTextures)),
		m.tuple(m.integer(moduleFlagMaximum), m.string("air.max_read_write_textures"), m.integer(maxRWTextures)),
		m.tuple(m.integer(moduleFlagMaximum), m.string("air.max_samplers"), m.integer(maxSamplers)))
	return m
}

func encodeAIR(s *airShader) []byte {
	metadata := buildAIRMetadata(s)
	m := &s.module
	m.assignIDs()
	w := bitstream{data: []byte{'B', 'C', 0xc0, 0xde}}
	w.block(blockModule, func() {
		w.record(moduleVersion, 1) // relative value IDs
		w.stringRecord(moduleTriple, airTriple)
		w.stringRecord(moduleDataLayout, airDataLayout)
		m.writeTypes(&w)
		for i, function := range m.functions {
			prototype := uint64(0)
			if i > 0 {
				prototype = 1
			}
			// Function type, calling convention, prototype, linkage,
			// attributes, alignment, section, and visibility.
			w.record(moduleFunction, function.value.typ.elem.id, 0, prototype, 0, 0, 0, 0, 0)
		}
		m.writeConstants(&w)
		w.block(blockMetadata, func() {
			for _, record := range metadata.records {
				switch record.code {
				case metadataName, metadataString:
					w.stringRecord(record.code, record.text)
				case metadataValue:
					w.record(record.code, record.value.typ.id, record.value.id)
				default:
					w.record(record.code, record.operands...)
				}
			}
		})
		w.block(blockSymbolTable, func() {
			for _, function := range m.functions {
				w.stringRecord(symbolTableEntry, function.name, function.value.id)
			}
		})
		m.writeFunction(&w)
	})
	return w.data
}

func varyingSemantic(location uint32) string {
	return fmt.Sprintf("user(locn%d)", location)
}
