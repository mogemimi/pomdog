// Copyright mogemimi. Distributed under the MIT license.

package metallib

import (
	"cmp"
	"fmt"
	"math"
	"slices"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
)

type imageArguments struct {
	texture, sampler *llvmValue
}

type shaderResource struct {
	variable *spirv.Variable
	slot     uint32
	name     string
}

// bindResources declares the arguments of the uniform buffers, and of the
// textures and samplers of the combined image samplers, in slot order.
func (l *lowerer) bindResources() error {
	m := l.m
	var buffers, images []shaderResource
	for _, v := range m.Globals {
		if v.Storage != spirv.StorageClassUniform && v.Storage != spirv.StorageClassUniformConstant {
			continue
		}
		slot, hasBinding := m.Decoration(v.ID, spirv.DecorationBinding)
		_, hasSet := m.Decoration(v.ID, spirv.DecorationDescriptorSet)
		if !hasBinding || !hasSet {
			return fmt.Errorf("missing Binding or DescriptorSet for resource ID %d", v.ID)
		}
		name := m.Name(v.ID)
		if name == "" {
			name = fmt.Sprintf("resource%d", v.ID)
		}
		r := shaderResource{variable: v, slot: slot, name: name}
		if v.Storage == spirv.StorageClassUniform {
			buffers = append(buffers, r)
		} else {
			images = append(images, r)
		}
	}
	sortSlots := func(a, b shaderResource) int { return cmp.Compare(a.slot, b.slot) }
	slices.SortFunc(buffers, sortSlots)
	slices.SortFunc(images, sortSlots)

	for i, r := range buffers {
		t := r.variable.Type
		_, block := m.Decoration(t.ID, spirv.DecorationBlock)
		if r.slot >= maxBuffers || !block || t.Op != spirv.OpTypeStruct {
			return fmt.Errorf("unsupported uniform block %q at buffer slot %d", r.name, r.slot)
		}
		if i > 0 && buffers[i-1].slot == r.slot {
			return fmt.Errorf("multiple uniform blocks use Metal buffer slot %d", r.slot)
		}
		layout, err := uniformLayoutOf(m, t, 0, false)
		if err != nil {
			return fmt.Errorf("uniform block %q: %w", r.name, err)
		}
		arg := l.addArgument(l.ir.pointer(l.ir.integer(8), 2),
			airArgument{kind: kindBuffer, name: r.name, typeName: layout.typeName, location: r.slot, layout: layout})
		l.pointers[r.variable.ID] = &pointer{typ: t, storage: r.variable.Storage, memory: arg, layout: layout}
	}
	for i, r := range images {
		if r.variable.Type.Op != spirv.OpTypeSampledImage || r.slot >= maxTextures || r.slot >= maxSamplers {
			return fmt.Errorf("unsupported combined 2D texture/sampler %q at slot %d", r.name, r.slot)
		}
		if i > 0 && images[i-1].slot == r.slot {
			return fmt.Errorf("multiple combined images use Metal texture and sampler slot %d", r.slot)
		}
		t := l.ir.addType(llvmType{code: llvmOpaque, name: "struct._texture_2d_t"})
		arg := l.addArgument(l.ir.pointer(t, 1),
			airArgument{kind: kindTexture, name: r.name, typeName: "texture2d<float, sample>", location: r.slot})
		l.pointers[r.variable.ID] = &pointer{typ: r.variable.Type, storage: r.variable.Storage, image: imageArguments{texture: arg}}
	}
	// Metal declares the samplers after all textures.
	for _, r := range images {
		t := l.ir.addType(llvmType{code: llvmOpaque, name: "struct._sampler_t"})
		l.pointers[r.variable.ID].image.sampler = l.addArgument(l.ir.pointer(t, 2),
			airArgument{kind: kindSampler, name: r.name + "Sampler", typeName: "sampler", location: r.slot})
	}
	return nil
}

type uniformField struct {
	offset uint64
	layout *uniformLayout
	name   string
}

// Storage offsets are independent of LLVM's value layout. In particular, a
// logical SPIR-V matrix column can have strided components inside a UBO.
type uniformLayout struct {
	typ                 *spirv.Type
	size, align, stride uint64
	elem                *uniformLayout
	fields              []uniformField
	typeName            string
}

func (p *uniformLayout) packVector() {
	p.size = p.stride * uint64(p.typ.Count)
	p.align = p.elem.align
	p.typeName = "packed_" + p.typeName
}

// uniformLayoutOf returns the storage layout of a uniform block member of
// type t. A matrix takes the MatrixStride and RowMajor of its member.
func uniformLayoutOf(m *spirv.Module, t *spirv.Type, matrixStride uint32, rowMajor bool) (*uniformLayout, error) {
	name, _ := stageTypeName(t)
	p := &uniformLayout{typ: t, typeName: name}
	switch t.Op {
	case spirv.OpTypeFloat, spirv.OpTypeInt:
		p.size, p.align = 4, 4
	case spirv.OpTypeVector:
		elem, err := uniformLayoutOf(m, t.Elem, 0, false)
		if err != nil {
			return nil, err
		}
		p.elem, p.stride = elem, elem.size
		p.align = 8
		if t.Count >= 3 {
			p.align = 16
		}
		// Metal stores an unpacked three-component vector in a 16-byte slot.
		p.size = p.align
	case spirv.OpTypeMatrix:
		rows, cols := t.Elem.Count, t.Count
		width, storageCount := rows, cols
		if rowMajor {
			width, storageCount = cols, rows
		}
		p.typeName = fmt.Sprintf("float%dx%d", storageCount, width)
		if matrixStride < 4*width || matrixStride%4 != 0 {
			return nil, fmt.Errorf("missing or invalid MatrixStride for type %d", t.ID)
		}
		p.size = uint64(matrixStride) * uint64(storageCount)
		p.align = 16
		if width == 2 || matrixStride%16 != 0 {
			p.align = 8
		}
		if matrixStride%8 != 0 {
			p.align = 4
		}
		column, err := uniformLayoutOf(m, t.Elem, 0, false)
		if err != nil {
			return nil, err
		}
		p.elem, p.stride = column, uint64(matrixStride)
		if rowMajor {
			column.stride = uint64(matrixStride)
			p.stride = 4
		}
	case spirv.OpTypeArray:
		if t.Elem.Op == spirv.OpTypeArray {
			return nil, fmt.Errorf("multidimensional uniform arrays are unsupported")
		}
		stride, ok := m.Decoration(t.ID, spirv.DecorationArrayStride)
		elem, err := uniformLayoutOf(m, t.Elem, matrixStride, rowMajor)
		if err != nil {
			return nil, err
		}
		if t.Elem.Op == spirv.OpTypeVector && uint64(stride)%elem.align != 0 {
			elem.packVector()
		}
		if !ok || uint64(stride) < elem.size || stride%4 != 0 {
			return nil, fmt.Errorf("missing or invalid ArrayStride for type %d", t.ID)
		}
		p.elem, p.stride = elem, uint64(stride)
		p.align = elem.align
		for p.stride%p.align != 0 {
			p.align /= 2
		}
		p.size = p.stride * uint64(t.Count)
	case spirv.OpTypeStruct:
		p.typeName = m.Name(t.ID)
		if p.typeName == "" {
			p.typeName = fmt.Sprintf("UniformStruct%d", t.ID)
		}
		for index, field := range t.Members {
			member := uint32(index)
			offset, ok := m.MemberDecoration(t.ID, member, spirv.DecorationOffset)
			if !ok || offset%4 != 0 {
				return nil, fmt.Errorf("missing or unaligned Offset for type %d member %d", t.ID, index)
			}
			stride, _ := m.MemberDecoration(t.ID, member, spirv.DecorationMatrixStride)
			_, row := m.MemberDecoration(t.ID, member, spirv.DecorationRowMajor)
			layout, err := uniformLayoutOf(m, field, stride, row)
			if err != nil {
				return nil, err
			}
			if field.Op == spirv.OpTypeVector {
				next, hasNext := m.MemberDecoration(t.ID, member+1, spirv.DecorationOffset)
				overlapsNext := index+1 < len(t.Members) && hasNext && uint64(offset)+layout.size > uint64(next)
				if uint64(offset)%layout.align != 0 || overlapsNext {
					layout.packVector()
				}
			}
			if uint64(offset) < p.size {
				return nil, fmt.Errorf("overlapping uniform block members")
			}
			name := m.MemberName(t.ID, member)
			if name == "" {
				name = fmt.Sprintf("member%d", index)
			}
			p.fields = append(p.fields, uniformField{offset: uint64(offset), layout: layout, name: name})
			align := layout.align
			for uint64(offset)%align != 0 {
				align /= 2
			}
			p.align = max(p.align, align)
			p.size = uint64(offset) + layout.size
		}
		p.size = (p.size + p.align - 1) &^ (p.align - 1)
	default:
		return nil, fmt.Errorf("unsupported buffer member type %d", t.ID)
	}
	if p.size == 0 || p.size > math.MaxInt32 {
		return nil, fmt.Errorf("uniform block storage size out of range")
	}
	return p, nil
}

// accessChain lowers an access chain to an address. Uniform buffer addresses
// follow the storage layout, and other addresses follow the LLVM types.
func (l *lowerer) accessChain(i spirv.Instruction) error {
	a := i.Args
	if len(a) < 4 {
		return i.Errorf("invalid access chain")
	}
	base := l.pointers[a[2]]
	result := l.m.Type(a[0])
	if base == nil || base.memory == nil || result == nil || result.Op != spirv.OpTypePointer || result.Storage != base.storage {
		return i.Errorf("invalid access chain pointer or storage class")
	}
	t := base.typ
	layout, address := base.layout, base.memory
	indices := []*llvmValue{l.ir.int32(0)}
	for _, id := range a[3:] {
		index := l.values[id]
		if index == nil || index.typ != l.ir.integer(32) {
			return i.Errorf("expected an integer index")
		}
		n, constant := l.m.IntConstant(id)
		var elem *spirv.Type
		switch t.Op {
		case spirv.OpTypeStruct:
			if constant {
				elem = t.Component(n)
			}
		case spirv.OpTypeVector, spirv.OpTypeMatrix, spirv.OpTypeArray:
			if !constant || n < t.Count {
				elem = t.Elem
			}
		}
		if elem == nil {
			return i.Errorf("invalid subscript of type %d", t.ID)
		}
		if layout != nil {
			if t.Op == spirv.OpTypeStruct {
				field := layout.fields[n]
				address = l.byteOffset(address, field.offset)
				layout = field.layout
			} else {
				if constant {
					address = l.byteOffset(address, uint64(n)*layout.stride)
				} else {
					offset := l.ir.binary(llvmMul, index, l.ir.int32(uint32(layout.stride)))
					address = l.ir.gep(address, l.ir.integer(8), offset)
				}
				layout = layout.elem
			}
		} else {
			indices = append(indices, index)
		}
		t = elem
	}
	if t != result.Elem || l.irType(t) == nil {
		return i.Errorf("mismatched access chain result type")
	}
	if layout == nil {
		address = l.ir.gep(address, l.irType(t), indices...)
	}
	l.pointers[a[1]] = &pointer{typ: t, storage: base.storage, memory: address, layout: layout}
	return nil
}

func (l *lowerer) byteOffset(address *llvmValue, offset uint64) *llvmValue {
	if offset != 0 {
		return l.ir.gep(address, l.ir.integer(8), l.ir.int32(uint32(offset)))
	}
	return address
}

// loadUniform loads a value of a uniform buffer component by component when
// its storage layout differs from its LLVM type.
func (l *lowerer) loadUniform(address *llvmValue, layout *uniformLayout) *llvmValue {
	t := layout.typ
	irType := l.irType(t)
	if t.Op == spirv.OpTypeFloat || t.Op == spirv.OpTypeInt || (t.Op == spirv.OpTypeVector && layout.stride == 4) {
		p := l.ir.cast(llvmBitcast, l.ir.pointer(irType, 2), address)
		return l.ir.load(p, 4)
	}
	result := l.ir.undef(irType)
	for index, field := range layout.fields {
		value := l.loadUniform(l.byteOffset(address, field.offset), field.layout)
		result = l.ir.insert(result, value, uint64(index))
	}
	if layout.elem != nil {
		for index := range t.Count {
			value := l.loadUniform(l.byteOffset(address, uint64(index)*layout.stride), layout.elem)
			result = l.ir.insert(result, value, uint64(index))
		}
	}
	return result
}

func (l *lowerer) sample(i spirv.Instruction, t *spirv.Type) (*llvmValue, error) {
	invalid := func() error { return i.Errorf("invalid image sampling operands or undefined value ID") }
	a := i.Args[2:]
	if len(a) < 2 || t.Op != spirv.OpTypeVector || t.Count != 4 || t.Elem.Op != spirv.OpTypeFloat {
		return nil, invalid()
	}
	args := l.images[a[0]]
	m := l.ir
	uv := l.values[a[1]]
	v2f := m.vector(m.float(), 2)
	if args.texture == nil || uv == nil || uv.typ != v2f {
		return nil, invalid()
	}
	zero := m.floatBits(0)
	offset := m.zero(m.vector(m.integer(32), 2))
	var bias, lod, dx, dy *llvmValue
	var mask uint32
	if len(a) > 2 {
		mask = a[2]
		a = a[3:]
	} else {
		a = nil
	}
	const lodOrGrad = spirv.ImageOperandsLod | spirv.ImageOperandsGrad
	if mask&^(spirv.ImageOperandsBias|lodOrGrad|spirv.ImageOperandsConstOffset) != 0 {
		return nil, i.Errorf("unsupported image operands 0x%x", mask)
	}
	if mask&lodOrGrad == lodOrGrad || (i.Op == spirv.OpImageSampleExplicitLod) != (mask&lodOrGrad != 0) ||
		(mask&spirv.ImageOperandsBias != 0 && mask&lodOrGrad != 0) {
		return nil, invalid()
	}
	if mask&spirv.ImageOperandsBias != 0 {
		if len(a) == 0 {
			return nil, invalid()
		}
		bias = l.values[a[0]]
		if bias == nil || bias.typ != m.float() {
			return nil, invalid()
		}
		a = a[1:]
	}
	if mask&spirv.ImageOperandsLod != 0 {
		if len(a) == 0 {
			return nil, invalid()
		}
		lod = l.values[a[0]]
		if lod == nil || lod.typ != m.float() {
			return nil, invalid()
		}
		a = a[1:]
	}
	if mask&spirv.ImageOperandsGrad != 0 {
		if len(a) < 2 {
			return nil, invalid()
		}
		dx, dy = l.values[a[0]], l.values[a[1]]
		if dx == nil || dy == nil || dx.typ != v2f || dy.typ != v2f {
			return nil, invalid()
		}
		a = a[2:]
	}
	if mask&spirv.ImageOperandsConstOffset != 0 {
		if len(a) == 0 {
			return nil, invalid()
		}
		o := l.values[a[0]]
		if o == nil || o.typ != offset.typ {
			return nil, invalid()
		}
		offset = o
		a = a[1:]
	}
	if len(a) != 0 {
		return nil, invalid()
	}
	result := m.structure(false, l.irType(t), m.integer(8))
	var sampled *llvmValue
	if dx != nil {
		sampled = m.call("air.sample_texture_2d_grad.v4f32", result,
			args.texture, args.sampler, uv, dx, dy, zero, m.bool(true), offset, m.int32(0))
	} else {
		// The same argument holds an explicit LOD or an implicit LOD bias.
		explicit := lod != nil
		if !explicit {
			lod = zero
			if bias != nil {
				lod = bias
			}
		}
		sampled = m.call("air.sample_texture_2d.v4f32", result,
			args.texture, args.sampler, uv, m.bool(true), offset, m.bool(explicit), lod, zero, m.int32(0))
	}
	return m.extract(sampled, 0), nil
}
