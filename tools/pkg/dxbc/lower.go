// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import (
	"fmt"
	"math"
	"slices"
	"strings"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
	"github.com/mogemimi/pomdog/tools/pkg/spvparse"
)

// value is a lowered SPIR-V result. Its components may live in different
// registers until an instruction needs them in one register.
type value struct {
	typ   *spirv.Type
	comps []comp
	image *imageBinding // set for loaded combined image samplers
}

type imageBinding struct {
	texture, sampler uint32
}

type pointer struct {
	typ     *spirv.Type
	storage uint32
	comps   []comp
	image   *imageBinding
}

// region scopes cached materializations to the structured code that dominates
// their later uses.
type region struct {
	parent *region
	loop   bool // the region of a loop, whose code may run again
}

// stored is the value that a store wrote to a component of a function
// variable, and the region of the store.
type stored struct {
	value  comp
	region *region
}

func (r *region) encloses(o *region) bool {
	for ; o != nil; o = o.parent {
		if o == r {
			return true
		}
	}
	return false
}

type cached struct {
	comps  []comp
	region *region
}

type lowerer struct {
	m           *spirv.Module
	constants   map[uint32]*constant
	sig         *signatures
	code        []instr
	values      map[uint32]*value
	pointers    map[uint32]*pointer
	temps       uint32
	variables   map[uint32]bool // virtual temporaries backing function variables
	region      *region
	cache       map[string]cached
	constructs  []*construct
	emitted     map[uint32]int
	continueIDs map[uint32]bool
	negated     map[comp]comp // logical negations of booleans to their operands
	stores      map[comp]stored
}

func newLowerer(m *spirv.Module, sig *signatures) *lowerer {
	return &lowerer{
		m:           m,
		constants:   flattenConstants(m),
		sig:         sig,
		values:      make(map[uint32]*value),
		pointers:    make(map[uint32]*pointer),
		variables:   make(map[uint32]bool),
		region:      &region{},
		cache:       make(map[string]cached),
		emitted:     make(map[uint32]int),
		continueIDs: make(map[uint32]bool),
		negated:     make(map[comp]comp),
		stores:      make(map[comp]stored),
	}
}

func (l *lowerer) emit(in instr) {
	l.code = append(l.code, in)
}

func (l *lowerer) newTemp() uint32 {
	l.temps++
	return l.temps - 1
}

func tempComps(reg uint32, n int) []comp {
	cs := make([]comp, n)
	for i := range cs {
		cs[i] = comp{file: fileTemp, reg: reg, c: uint8(i)}
	}
	return cs
}

func positions(n int) []uint8 {
	pos := make([]uint8, n)
	for i := range pos {
		pos[i] = uint8(i)
	}
	return pos
}

func splat(c comp, n int) []comp {
	cs := make([]comp, n)
	for i := range cs {
		cs[i] = c
	}
	return cs
}

func floatComp(f float32) comp {
	return immediate(math.Float32bits(f))
}

// bindInterface creates pointers for the global variables of the module.
func (l *lowerer) bindInterface() error {
	m := l.m
	elements := make(map[uint32]*element)
	for _, e := range l.sig.inputs {
		elements[e.variable.ID] = e
	}
	for _, e := range l.sig.outputs {
		elements[e.variable.ID] = e
	}
	textures := make(map[uint32]uint32)
	cbuffers := make(map[uint32]uint32)
	for _, v := range m.Globals {
		name := m.Name(v.ID)
		switch v.Storage {
		case spirv.StorageClassInput, spirv.StorageClassOutput:
			// spirv.Parse checks that the interface lists every stage variable.
			e := elements[v.ID]
			file := fileInput
			if v.Storage == spirv.StorageClassOutput {
				file = fileOutput
			}
			cs := make([]comp, e.count)
			for i := range cs {
				cs[i] = comp{file: file, reg: e.register, c: e.start + uint8(i)}
			}
			l.pointers[v.ID] = &pointer{typ: v.Type, storage: v.Storage, comps: cs}
		case spirv.StorageClassUniform:
			if _, ok := m.Decoration(v.Type.ID, spirv.DecorationBlock); !ok || v.Type.Op != spirv.OpTypeStruct {
				return fmt.Errorf("uniform buffer %q must be a block", name)
			}
			binding, ok := m.Decoration(v.ID, spirv.DecorationBinding)
			if !ok || binding >= 14 {
				return fmt.Errorf("uniform buffer %q needs a binding below 14", name)
			}
			if other, ok := cbuffers[binding]; ok {
				return fmt.Errorf("uniform buffers %q and %q share binding %d", m.Name(other), name, binding)
			}
			cbuffers[binding] = v.ID
			cs, err := l.uniformComps(nil, v.Type, v.Type.ID, 0, 0, false, binding)
			if err != nil {
				return fmt.Errorf("uniform buffer %q: %w", name, err)
			}
			l.pointers[v.ID] = &pointer{typ: v.Type, storage: v.Storage, comps: cs}
		case spirv.StorageClassUniformConstant:
			if v.Type.Op != spirv.OpTypeSampledImage {
				return fmt.Errorf("unsupported uniform constant %q", name)
			}
			binding, ok := m.Decoration(v.ID, spirv.DecorationBinding)
			if !ok || binding >= 16 {
				return fmt.Errorf("sampled image %q needs a binding below 16", name)
			}
			if other, ok := textures[binding]; ok {
				return fmt.Errorf("sampled images %q and %q share binding %d", m.Name(other), name, binding)
			}
			textures[binding] = v.ID
			l.pointers[v.ID] = &pointer{typ: v.Type, storage: v.Storage, image: &imageBinding{texture: binding, sampler: binding}}
		}
	}
	return nil
}

// uniformComps flattens a uniform buffer member at a byte offset to the
// components of the constant buffer registers that hold it.
func (l *lowerer) uniformComps(dst []comp, t *spirv.Type, parent, member, offset uint32, rowMajor bool, slot uint32) ([]comp, error) {
	m := l.m
	switch t.Op {
	case spirv.OpTypeFloat, spirv.OpTypeInt, spirv.OpTypeBool:
		if offset%4 != 0 {
			return nil, fmt.Errorf("misaligned scalar at offset %d", offset)
		}
		return append(dst, comp{file: fileConstantBuffer, reg: slot, row: offset / 16, c: uint8(offset % 16 / 4)}), nil
	case spirv.OpTypeVector:
		for i := range t.Count {
			dst, _ = l.uniformComps(dst, t.Elem, 0, 0, offset+4*i, false, slot)
		}
		if offset%4 != 0 {
			return nil, fmt.Errorf("misaligned vector at offset %d", offset)
		}
		return dst, nil
	case spirv.OpTypeMatrix:
		stride, ok := m.MemberDecoration(parent, member, spirv.DecorationMatrixStride)
		if !ok {
			return nil, fmt.Errorf("matrix at offset %d has no matrix stride", offset)
		}
		rows := t.Elem.Count
		for c := range t.Count {
			for r := range rows {
				o := offset + c*stride + r*4
				if rowMajor {
					o = offset + r*stride + c*4
				}
				dst, _ = l.uniformComps(dst, t.Elem.Elem, 0, 0, o, false, slot)
			}
		}
		return dst, nil
	case spirv.OpTypeArray:
		stride, ok := m.Decoration(t.ID, spirv.DecorationArrayStride)
		if !ok {
			return nil, fmt.Errorf("array at offset %d has no array stride", offset)
		}
		var err error
		for i := range t.Count {
			if dst, err = l.uniformComps(dst, t.Elem, parent, member, offset+i*stride, rowMajor, slot); err != nil {
				return nil, err
			}
		}
		return dst, nil
	case spirv.OpTypeStruct:
		for i, mt := range t.Members {
			index := uint32(i)
			o, ok := m.MemberDecoration(t.ID, index, spirv.DecorationOffset)
			if !ok {
				return nil, fmt.Errorf("structure member %d has no offset", i)
			}
			_, row := m.MemberDecoration(t.ID, index, spirv.DecorationRowMajor)
			var err error
			if dst, err = l.uniformComps(dst, mt, t.ID, index, offset+o, row, slot); err != nil {
				return nil, err
			}
		}
		return dst, nil
	}
	return nil, fmt.Errorf("unsupported uniform type")
}

// storage allocates virtual temporaries for a function variable, one register
// per scalar, vector, or matrix column.
func (l *lowerer) storage(t *spirv.Type, variable bool) []comp {
	switch t.Op {
	case spirv.OpTypeFloat, spirv.OpTypeInt, spirv.OpTypeBool, spirv.OpTypeVector:
		reg := l.newTemp()
		if variable {
			l.variables[reg] = true
		}
		return tempComps(reg, t.Size)
	}
	var cs []comp
	switch t.Op {
	case spirv.OpTypeMatrix, spirv.OpTypeArray:
		for range t.Count {
			cs = append(cs, l.storage(t.Elem, variable)...)
		}
	case spirv.OpTypeStruct:
		for _, mt := range t.Members {
			cs = append(cs, l.storage(mt, variable)...)
		}
	}
	return cs
}

func (l *lowerer) value(id uint32) (*value, error) {
	if v, ok := l.values[id]; ok {
		return v, nil
	}
	if c, ok := l.constants[id]; ok {
		cs := make([]comp, len(c.bits))
		for i, b := range c.bits {
			cs[i] = immediate(b)
		}
		return &value{typ: c.typ, comps: cs}, nil
	}
	return nil, fmt.Errorf("undefined value %d", id)
}

func (l *lowerer) values2(i spirv.Instruction, ids ...uint32) ([]*value, error) {
	vs := make([]*value, len(ids))
	for k, id := range ids {
		v, err := l.value(id)
		if err != nil {
			return nil, i.Errorf("%v", err)
		}
		if v.image != nil {
			return nil, i.Errorf("unexpected sampled image operand %d", id)
		}
		vs[k] = v
	}
	return vs, nil
}

func (l *lowerer) define(i spirv.Instruction, typeID, id uint32, cs []comp) error {
	t := l.m.Type(typeID)
	if t == nil || t.Size != len(cs) {
		return i.Errorf("invalid result type %d", typeID)
	}
	l.values[id] = &value{typ: t, comps: cs}
	return nil
}

// arg is a source of a component-wise instruction.
type arg struct {
	comps    []comp
	modifier uint32
	integer  bool
}

func src(cs []comp) arg    { return arg{comps: cs} }
func neg(cs []comp) arg    { return arg{comps: cs, modifier: operandModifierNeg} }
func absArg(cs []comp) arg { return arg{comps: cs, modifier: operandModifierAbs} }
func ineg(cs []comp) arg   { return arg{comps: cs, modifier: operandModifierNeg, integer: true} }

// source builds an operand that reads cs[i] at destination component pos[i].
func (l *lowerer) source(a arg, pos []uint8) operand {
	cs := a.comps
	allImm := true
	for _, c := range cs {
		allImm = allImm && c.file == fileImmediate
	}
	if allImm {
		bits := make([]uint32, len(cs))
		for i, c := range cs {
			bits[i] = applyModifier(c.imm, a.modifier, a.integer)
		}
		if slices.Max(bits) == slices.Min(bits) {
			return operand{file: fileImmediate, imm: bits[:1]}
		}
		imm := make([]uint32, 4)
		for i, p := range pos {
			imm[p] = bits[i]
		}
		return operand{file: fileImmediate, imm: imm}
	}
	same := true
	for _, c := range cs[1:] {
		same = same && c.sameRegister(cs[0])
	}
	if !same {
		cs = l.materialize(cs)
	}
	c := cs[0]
	o := operand{file: c.file, reg: c.reg, row: c.row, modifier: a.modifier}
	for i := range o.swizzle {
		o.swizzle[i] = c.c
	}
	for i, p := range pos {
		o.swizzle[p] = cs[i].c
	}
	if len(cs) == 1 {
		o.select1, o.swizzle[0] = true, c.c
	}
	return o
}

func applyModifier(bits, modifier uint32, integer bool) uint32 {
	switch {
	case modifier == 0:
		return bits
	case integer && modifier == operandModifierNeg:
		return -bits
	case modifier == operandModifierNeg:
		return bits ^ 0x80000000
	case modifier == operandModifierAbs:
		return bits &^ 0x80000000
	case modifier == operandModifierNeg|operandModifierAbs:
		return bits | 0x80000000
	}
	return bits
}

// materialize copies components from several registers into one temporary.
func (l *lowerer) materialize(cs []comp) []comp {
	key := fmt.Sprint(cs)
	if e, ok := l.cache[key]; ok && e.region.encloses(l.region) {
		return e.comps
	}
	out := tempComps(l.newTemp(), len(cs))
	l.assign(out, cs)
	l.cache[key] = cached{comps: out, region: l.region}
	return out
}

// assign copies from to dst with one mov per pair of registers.
func (l *lowerer) assign(dst, from []comp) {
	type group struct {
		dst, src comp
		indices  []int
	}
	var groups []*group
	for i := range dst {
		var g *group
		for _, o := range groups {
			sameSrc := o.src.sameRegister(from[i]) || o.src.file == fileImmediate && from[i].file == fileImmediate
			if o.dst.sameRegister(dst[i]) && sameSrc {
				g = o
				break
			}
		}
		if g == nil {
			g = &group{dst: dst[i], src: from[i]}
			groups = append(groups, g)
		}
		g.indices = append(g.indices, i)
	}
	for _, g := range groups {
		var mask uint8
		cs := make([]comp, len(g.indices))
		pos := make([]uint8, len(g.indices))
		for k, i := range g.indices {
			mask |= 1 << dst[i].c
			cs[k], pos[k] = from[i], dst[i].c
		}
		l.emit(instr{op: opcMov, dsts: []operand{dstOperand(g.dst.file, g.dst.reg, mask)}, srcs: []operand{l.source(src(cs), pos)}})
	}
}

// alu emits a component-wise instruction with an n-component result.
func (l *lowerer) alu(op opcode, n int, args ...arg) []comp {
	return l.aluControl(op, 0, n, args...)
}

// aluControl folds the components whose result is known without the GPU and
// emits one instruction for the others, unless an instruction that dominates
// this one already computes them.
func (l *lowerer) aluControl(op opcode, control uint32, n int, args ...arg) []comp {
	out := make([]comp, n)
	var pos []uint8
	for k := range n {
		if c, ok := foldComponent(op, control, args, k); ok {
			out[k] = c
		} else {
			pos = append(pos, uint8(k))
		}
	}
	if len(pos) == 0 {
		return out
	}
	picked := make([]arg, len(args))
	for i, a := range args {
		cs := make([]comp, len(pos))
		for j, p := range pos {
			cs[j] = a.comps[p]
		}
		picked[i] = arg{comps: cs, modifier: a.modifier, integer: a.integer}
	}
	if op == opcMad && control&^opcSaturateBit == 0 {
		// Multiplying by one leaves an add.
		for i := range 2 {
			if isOne(picked[i]) {
				op, picked = opcAdd, []arg{picked[1-i], picked[2]}
				break
			}
		}
	}
	cs := l.pure(fmt.Sprint("alu", op, control, picked), func() []comp {
		srcs := make([]operand, len(picked))
		for i, a := range picked {
			srcs[i] = l.source(a, pos)
		}
		reg := l.newTemp()
		var mask uint8
		cs := make([]comp, len(pos))
		for j, p := range pos {
			mask |= 1 << p
			cs[j] = comp{file: fileTemp, reg: reg, c: p}
		}
		l.emit(instr{op: op, control: control, dsts: []operand{dstOperand(fileTemp, reg, mask)}, srcs: srcs})
		return cs
	})
	for j, p := range pos {
		out[p] = cs[j]
	}
	return out
}

func isOne(a arg) bool {
	for _, c := range a.comps {
		if c.file != fileImmediate || applyModifier(c.imm, a.modifier, a.integer) != bitsOne {
			return false
		}
	}
	return true
}

// store writes from to the components of a function variable, and records
// the values for the loads that the store dominates.
func (l *lowerer) store(variable, from []comp) {
	l.assign(variable, from)
	for k, c := range variable {
		l.stores[c] = stored{value: from[k], region: l.region}
	}
}

// load returns the values of the components of a function variable: the
// stored values when their stores dominate this point in the same iteration
// of every enclosing loop, and copies of the variable otherwise.
func (l *lowerer) load(t *spirv.Type, variable []comp) []comp {
	out := make([]comp, len(variable))
	var copied []int
	for k, c := range variable {
		if s, ok := l.stores[c]; ok && l.dominatedBy(s.region) {
			out[k] = s.value
		} else {
			copied = append(copied, k)
		}
	}
	if len(copied) == 0 {
		return out
	}
	temps := l.storage(t, false)
	dst, from := make([]comp, len(copied)), make([]comp, len(copied))
	for j, k := range copied {
		dst[j], from[j] = temps[k], variable[k]
		out[k] = temps[k]
	}
	l.assign(dst, from)
	return out
}

// dominatedBy reports whether the code of region r dominates this point
// without a loop between them.
func (l *lowerer) dominatedBy(r *region) bool {
	for o := l.region; o != r; o = o.parent {
		if o == nil || o.loop {
			return false
		}
	}
	return true
}

// pure returns the components that compute emits, or those of an earlier
// computation with the same key in the structured code that dominates this
// point. The key must describe every input of the computation. Values never
// refer to the temporaries of function variables, so the inputs of a
// dominating computation still hold the same values.
func (l *lowerer) pure(key string, compute func() []comp) []comp {
	if e, ok := l.cache[key]; ok && e.region.encloses(l.region) {
		return e.comps
	}
	cs := compute()
	l.cache[key] = cached{comps: cs, region: l.region}
	return cs
}

// dot emits a dp2, dp3, or dp4 instruction writing one component.
func (l *lowerer) dot(a, b []comp, dst comp) {
	op := []opcode{opcDp2, opcDp3, opcDp4}[len(a)-2]
	pos := positions(len(a))
	l.emit(instr{op: op, dsts: []operand{dstOperand(fileTemp, dst.reg, 1<<dst.c)}, srcs: []operand{l.source(src(a), pos), l.source(src(b), pos)}})
}

func (l *lowerer) dotValue(a, b []comp) []comp {
	if len(a) == 1 {
		return l.alu(opcMul, 1, src(a), src(b))
	}
	return l.pure(fmt.Sprint("dot", a, b), func() []comp {
		cs := tempComps(l.newTemp(), 1)
		l.dot(a, b, cs[0])
		return cs
	})
}

func inOneRegister(cs []comp) bool {
	for _, c := range cs {
		if !c.sameRegister(cs[0]) && !(c.file == fileImmediate && cs[0].file == fileImmediate) {
			return false
		}
	}
	return true
}

// matrixTimesVector multiplies a matrix with cols columns of rows components.
func (l *lowerer) matrixTimesVector(m []comp, rows int, v []comp) []comp {
	cols := len(m) / rows
	row := func(r int) []comp {
		cs := make([]comp, cols)
		for c := range cols {
			cs[c] = m[c*rows+r]
		}
		return cs
	}
	contiguous := cols >= 2
	for r := range rows {
		contiguous = contiguous && inOneRegister(row(r))
	}
	if contiguous {
		return l.pure(fmt.Sprint("matrixTimesVector", m, rows, v), func() []comp {
			out := tempComps(l.newTemp(), rows)
			for r := range rows {
				l.dot(row(r), v, out[r])
			}
			return out
		})
	}
	acc := l.alu(opcMul, rows, src(m[:rows]), src(splat(v[0], rows)))
	for c := 1; c < cols; c++ {
		acc = l.alu(opcMad, rows, src(m[c*rows:(c+1)*rows]), src(splat(v[c], rows)), src(acc))
	}
	return acc
}

// vectorTimesMatrix multiplies a row vector with a matrix of rows components per column.
func (l *lowerer) vectorTimesMatrix(v, m []comp, rows int) []comp {
	cols := len(m) / rows
	contiguous := true
	for c := range cols {
		contiguous = contiguous && inOneRegister(m[c*rows:(c+1)*rows])
	}
	if !contiguous {
		// Multiply the transpose, whose rows are the columns of m.
		t := transpose(m, rows)
		return l.matrixTimesVector(t, cols, v)
	}
	return l.pure(fmt.Sprint("vectorTimesMatrix", v, m, rows), func() []comp {
		out := tempComps(l.newTemp(), cols)
		for c := range cols {
			l.dot(v, m[c*rows:(c+1)*rows], out[c])
		}
		return out
	})
}

func transpose(m []comp, rows int) []comp {
	cols := len(m) / rows
	t := make([]comp, len(m))
	for c := range cols {
		for r := range rows {
			t[r*cols+c] = m[c*rows+r]
		}
	}
	return t
}

func (l *lowerer) lowerBody(b *spirv.Block) error {
	for _, i := range b.Body {
		if err := l.lower(i); err != nil {
			return err
		}
	}
	return nil
}

func (l *lowerer) lower(i spirv.Instruction) error {
	a := i.Args
	m := l.m
	switch i.Op {
	case spirv.OpVariable:
		v := m.Variable(a[1])
		p := &pointer{typ: v.Type, storage: spirv.StorageClassFunction, comps: l.storage(v.Type, true)}
		l.pointers[a[1]] = p
		if len(a) == 4 {
			init, err := l.value(a[3])
			if err != nil {
				return i.Errorf("%v", err)
			}
			l.store(p.comps, init.comps)
		}
		return nil
	case spirv.OpLoad:
		if len(a) < 3 {
			break
		}
		p := l.pointers[a[2]]
		if p == nil {
			return i.Errorf("load from an unsupported pointer %d", a[2])
		}
		switch p.storage {
		case spirv.StorageClassUniformConstant:
			l.values[a[1]] = &value{typ: p.typ, image: p.image}
			return nil
		case spirv.StorageClassInput, spirv.StorageClassUniform:
			return l.define(i, a[0], a[1], p.comps)
		case spirv.StorageClassFunction:
			return l.define(i, a[0], a[1], l.load(p.typ, p.comps))
		}
		return i.Errorf("reading a stage output is not supported")
	case spirv.OpStore:
		if len(a) < 2 {
			break
		}
		p := l.pointers[a[0]]
		if p == nil || p.storage != spirv.StorageClassFunction && p.storage != spirv.StorageClassOutput {
			return i.Errorf("store to an unsupported pointer %d", a[0])
		}
		v, err := l.values2(i, a[1])
		if err != nil {
			return err
		}
		if len(v[0].comps) != len(p.comps) {
			return i.Errorf("stored value does not match the pointer type")
		}
		if p.storage == spirv.StorageClassFunction {
			l.store(p.comps, v[0].comps)
		} else {
			l.assign(p.comps, v[0].comps)
		}
		return nil
	case spirv.OpAccessChain, spirv.OpInBoundsAccessChain:
		if len(a) < 3 {
			break
		}
		base := l.pointers[a[2]]
		if base == nil || base.image != nil {
			return i.Errorf("access chain into an unsupported pointer %d", a[2])
		}
		t, offset := base.typ, 0
		for _, id := range a[3:] {
			c, ok := l.constants[id]
			if !ok || c.typ.Op != spirv.OpTypeInt {
				return i.Errorf("dynamic indexing is not supported")
			}
			o, elem, ok := componentOffset(t, c.bits[0])
			if !ok {
				return i.Errorf("index %d is out of range", c.bits[0])
			}
			t, offset = elem, offset+o
		}
		if pt := m.Type(a[0]); pt == nil || pt.Op != spirv.OpTypePointer || pt.Elem != t {
			return i.Errorf("invalid access chain result type")
		}
		l.pointers[a[1]] = &pointer{typ: t, storage: base.storage, comps: base.comps[offset : offset+t.Size]}
		return nil
	case spirv.OpCopyObject:
		v, err := l.values2(i, a[2])
		if err != nil {
			return err
		}
		return l.define(i, a[0], a[1], v[0].comps)
	case spirv.OpUndef:
		t := m.Type(a[0])
		if t == nil {
			break
		}
		return l.define(i, a[0], a[1], splat(immediate(0), t.Size))
	case spirv.OpCompositeExtract:
		v, err := l.values2(i, a[2])
		if err != nil {
			return err
		}
		t, offset := v[0].typ, 0
		for _, index := range a[3:] {
			o, elem, ok := componentOffset(t, index)
			if !ok {
				return i.Errorf("index %d is out of range", index)
			}
			t, offset = elem, offset+o
		}
		return l.define(i, a[0], a[1], v[0].comps[offset:offset+t.Size])
	case spirv.OpCompositeInsert:
		v, err := l.values2(i, a[2], a[3])
		if err != nil {
			return err
		}
		t, offset := v[1].typ, 0
		for _, index := range a[4:] {
			o, elem, ok := componentOffset(t, index)
			if !ok {
				return i.Errorf("index %d is out of range", index)
			}
			t, offset = elem, offset+o
		}
		cs := slices.Clone(v[1].comps)
		copy(cs[offset:offset+t.Size], v[0].comps)
		return l.define(i, a[0], a[1], cs)
	case spirv.OpCompositeConstruct:
		vs, err := l.values2(i, a[2:]...)
		if err != nil {
			return err
		}
		var cs []comp
		for _, v := range vs {
			cs = append(cs, v.comps...)
		}
		return l.define(i, a[0], a[1], cs)
	case spirv.OpVectorShuffle:
		vs, err := l.values2(i, a[2], a[3])
		if err != nil {
			return err
		}
		both := append(slices.Clone(vs[0].comps), vs[1].comps...)
		var cs []comp
		for _, index := range a[4:] {
			switch {
			case index == 0xffffffff:
				cs = append(cs, immediate(0))
			case int(index) < len(both):
				cs = append(cs, both[index])
			default:
				return i.Errorf("shuffle index %d is out of range", index)
			}
		}
		return l.define(i, a[0], a[1], cs)
	case spirv.OpTranspose:
		v, err := l.values2(i, a[2])
		if err != nil {
			return err
		}
		return l.define(i, a[0], a[1], transpose(v[0].comps, int(v[0].typ.Elem.Count)))
	case spirv.OpBitcast:
		v, err := l.values2(i, a[2])
		if err != nil {
			return err
		}
		return l.define(i, a[0], a[1], v[0].comps)
	case spirv.OpImageSampleImplicitLod, spirv.OpImageSampleExplicitLod:
		return l.lowerSample(i)
	case spirv.OpExtInst:
		if len(a) < 4 || a[2] != m.GLSLImport {
			break
		}
		return l.lowerGLSL(i)
	case spirv.OpMatrixTimesScalar:
		vs, err := l.values2(i, a[2], a[3])
		if err != nil {
			return err
		}
		rows := int(vs[0].typ.Elem.Count)
		var cs []comp
		for c := 0; c < len(vs[0].comps); c += rows {
			cs = append(cs, l.alu(opcMul, rows, src(vs[0].comps[c:c+rows]), src(splat(vs[1].comps[0], rows)))...)
		}
		return l.define(i, a[0], a[1], cs)
	case spirv.OpMatrixTimesVector:
		vs, err := l.values2(i, a[2], a[3])
		if err != nil {
			return err
		}
		return l.define(i, a[0], a[1], l.matrixTimesVector(vs[0].comps, int(vs[0].typ.Elem.Count), vs[1].comps))
	case spirv.OpVectorTimesMatrix:
		vs, err := l.values2(i, a[2], a[3])
		if err != nil {
			return err
		}
		return l.define(i, a[0], a[1], l.vectorTimesMatrix(vs[0].comps, vs[1].comps, int(vs[1].typ.Elem.Count)))
	case spirv.OpMatrixTimesMatrix:
		vs, err := l.values2(i, a[2], a[3])
		if err != nil {
			return err
		}
		rows, inner := int(vs[0].typ.Elem.Count), int(vs[1].typ.Elem.Count)
		var cs []comp
		for c := 0; c < len(vs[1].comps); c += inner {
			cs = append(cs, l.matrixTimesVector(vs[0].comps, rows, vs[1].comps[c:c+inner])...)
		}
		return l.define(i, a[0], a[1], cs)
	case spirv.OpDot:
		vs, err := l.values2(i, a[2], a[3])
		if err != nil {
			return err
		}
		return l.define(i, a[0], a[1], l.dotValue(vs[0].comps, vs[1].comps))
	case spirv.OpAny, spirv.OpAll:
		vs, err := l.values2(i, a[2])
		if err != nil {
			return err
		}
		op := opcOr
		if i.Op == spirv.OpAll {
			op = opcAnd
		}
		cs := vs[0].comps[:1]
		for _, c := range vs[0].comps[1:] {
			cs = l.alu(op, 1, src(cs), src([]comp{c}))
		}
		return l.define(i, a[0], a[1], cs)
	case spirv.OpIsNan, spirv.OpIsInf:
		vs, err := l.values2(i, a[2])
		if err != nil {
			return err
		}
		if vs[0].typ.Scalar().Op != spirv.OpTypeFloat {
			return i.Errorf("expected a floating-point operand")
		}
		// Shader Model 4 has no NaN test, so compare the bits as integers. An
		// exponent of all ones makes a NaN, or an infinity if the mantissa
		// is 0.
		n := len(vs[0].comps)
		magnitude := l.alu(opcAnd, n, src(vs[0].comps), src(splat(immediate(0x7fffffff), n)))
		infinity := src(splat(immediate(0x7f800000), n))
		if i.Op == spirv.OpIsNan {
			return l.define(i, a[0], a[1], l.alu(opcUlt, n, infinity, src(magnitude)))
		}
		return l.define(i, a[0], a[1], l.alu(opcIeq, n, src(magnitude), infinity))
	case spirv.OpSelect:
		vs, err := l.values2(i, a[2], a[3], a[4])
		if err != nil {
			return err
		}
		n := len(vs[1].comps)
		cond, x, y := vs[0].comps, vs[1].comps, vs[2].comps
		if len(cond) == 1 && n > 1 {
			cond = splat(cond[0], n)
		}
		if operands, ok := l.negations(cond); ok {
			cond, x, y = operands, y, x
		}
		return l.define(i, a[0], a[1], l.alu(opcMovc, n, src(cond), src(x), src(y)))
	case spirv.OpVectorTimesScalar:
		vs, err := l.values2(i, a[2], a[3])
		if err != nil {
			return err
		}
		n := len(vs[0].comps)
		return l.define(i, a[0], a[1], l.alu(opcMul, n, src(vs[0].comps), src(splat(vs[1].comps[0], n))))
	case spirv.OpIMul:
		vs, err := l.values2(i, a[2], a[3])
		if err != nil {
			return err
		}
		n := len(vs[0].comps)
		pos := positions(n)
		reg := l.newTemp()
		l.emit(instr{op: opcImul, dsts: []operand{nullOperand(), dstOperand(fileTemp, reg, uint8(1<<n-1))},
			srcs: []operand{l.source(src(vs[0].comps), pos), l.source(src(vs[1].comps), pos)}})
		return l.define(i, a[0], a[1], tempComps(reg, n))
	case spirv.OpUDiv, spirv.OpUMod:
		vs, err := l.values2(i, a[2], a[3])
		if err != nil {
			return err
		}
		n := len(vs[0].comps)
		pos := positions(n)
		reg := l.newTemp()
		dsts := []operand{dstOperand(fileTemp, reg, uint8(1<<n-1)), nullOperand()}
		if i.Op == spirv.OpUMod {
			dsts[0], dsts[1] = dsts[1], dsts[0]
		}
		l.emit(instr{op: opcUdiv, dsts: dsts, srcs: []operand{l.source(src(vs[0].comps), pos), l.source(src(vs[1].comps), pos)}})
		return l.define(i, a[0], a[1], tempComps(reg, n))
	case spirv.OpFwidth:
		vs, err := l.values2(i, a[2])
		if err != nil {
			return err
		}
		n := len(vs[0].comps)
		x := l.alu(opcDerivRtx, n, src(vs[0].comps))
		y := l.alu(opcDerivRty, n, src(vs[0].comps))
		return l.define(i, a[0], a[1], l.alu(opcAdd, n, absArg(x), absArg(y)))
	}
	if op, args, ok := componentWise(i.Op); ok && len(a) == 2+len(args) {
		ids := make([]uint32, len(args))
		for k, index := range args {
			ids[k] = a[2+index.operand]
		}
		vs, err := l.values2(i, ids...)
		if err != nil {
			return err
		}
		n := len(vs[0].comps)
		list := make([]arg, len(args))
		for k, index := range args {
			list[k] = arg{comps: vs[k].comps, modifier: index.modifier, integer: index.integer}
			if len(list[k].comps) != n {
				return i.Errorf("operand sizes differ")
			}
		}
		var cs []comp
		switch i.Op {
		case spirv.OpLogicalNot:
			cs = l.logicalNot(vs[0].comps)
		case spirv.OpFUnordLessThan, spirv.OpFUnordGreaterThan, spirv.OpFUnordLessThanEqual, spirv.OpFUnordGreaterThanEqual:
			// The comparisons of Shader Model 4 are ordered except ne, so
			// invert the opposite ordered comparison.
			cs = l.logicalNot(l.alu(op, n, list...))
		default:
			cs = l.alu(op, n, list...)
		}
		return l.define(i, a[0], a[1], cs)
	}
	return i.Errorf("unsupported instruction")
}

// logicalNot negates booleans, and records the operands so that tests and
// selections read them instead of the negations.
func (l *lowerer) logicalNot(x []comp) []comp {
	cs := l.alu(opcNot, len(x), src(x))
	for k, c := range cs {
		if c.file == fileTemp {
			l.negated[c] = x[k]
		}
	}
	return cs
}

// negations returns the operands of cs when every component of cs is a
// logical negation.
func (l *lowerer) negations(cs []comp) ([]comp, bool) {
	operands := make([]comp, len(cs))
	for k, c := range cs {
		x, ok := l.negated[c]
		if !ok {
			return nil, false
		}
		operands[k] = x
	}
	return operands, true
}

type componentArg struct {
	operand  int
	modifier uint32
	integer  bool
}

// componentWise maps SPIR-V instructions to one component-wise instruction.
func componentWise(op uint32) (opcode, []componentArg, bool) {
	x, y := componentArg{operand: 0}, componentArg{operand: 1}
	xy, yx := []componentArg{x, y}, []componentArg{y, x}
	switch op {
	case spirv.OpFNegate:
		return opcMov, []componentArg{{operand: 0, modifier: operandModifierNeg}}, true
	case spirv.OpSNegate:
		return opcIneg, []componentArg{x}, true
	case spirv.OpFAdd:
		return opcAdd, xy, true
	case spirv.OpFSub:
		return opcAdd, []componentArg{x, {operand: 1, modifier: operandModifierNeg}}, true
	case spirv.OpFMul:
		return opcMul, xy, true
	case spirv.OpFDiv:
		return opcDiv, xy, true
	case spirv.OpIAdd:
		return opcIadd, xy, true
	case spirv.OpISub:
		return opcIadd, []componentArg{x, {operand: 1, modifier: operandModifierNeg, integer: true}}, true
	case spirv.OpConvertFToS:
		return opcFtoi, []componentArg{x}, true
	case spirv.OpConvertFToU:
		return opcFtou, []componentArg{x}, true
	case spirv.OpConvertSToF:
		return opcItof, []componentArg{x}, true
	case spirv.OpConvertUToF:
		return opcUtof, []componentArg{x}, true
	case spirv.OpFOrdEqual:
		return opcEq, xy, true
	case spirv.OpFOrdNotEqual, spirv.OpFUnordNotEqual:
		// ne is unordered. The pipeline relaxes NaN checks (see
		// docs/shader-compilation.md), as fxc does for the HLSL != operator.
		return opcNe, xy, true
	case spirv.OpFOrdLessThan:
		return opcLt, xy, true
	case spirv.OpFOrdGreaterThan:
		return opcLt, yx, true
	case spirv.OpFOrdLessThanEqual:
		return opcGe, yx, true
	case spirv.OpFOrdGreaterThanEqual:
		return opcGe, xy, true
	case spirv.OpFUnordLessThan:
		return opcGe, xy, true
	case spirv.OpFUnordGreaterThan:
		return opcGe, yx, true
	case spirv.OpFUnordLessThanEqual:
		return opcLt, yx, true
	case spirv.OpFUnordGreaterThanEqual:
		return opcLt, xy, true
	case spirv.OpIEqual, spirv.OpLogicalEqual:
		return opcIeq, xy, true
	case spirv.OpINotEqual, spirv.OpLogicalNotEqual:
		return opcIne, xy, true
	case spirv.OpSLessThan:
		return opcIlt, xy, true
	case spirv.OpSGreaterThan:
		return opcIlt, yx, true
	case spirv.OpSLessThanEqual:
		return opcIge, yx, true
	case spirv.OpSGreaterThanEqual:
		return opcIge, xy, true
	case spirv.OpULessThan:
		return opcUlt, xy, true
	case spirv.OpUGreaterThan:
		return opcUlt, yx, true
	case spirv.OpULessThanEqual:
		return opcUge, yx, true
	case spirv.OpUGreaterThanEqual:
		return opcUge, xy, true
	case spirv.OpLogicalAnd, spirv.OpBitwiseAnd:
		return opcAnd, xy, true
	case spirv.OpLogicalOr, spirv.OpBitwiseOr:
		return opcOr, xy, true
	case spirv.OpBitwiseXor:
		return opcXor, xy, true
	case spirv.OpLogicalNot, spirv.OpNot:
		return opcNot, []componentArg{x}, true
	case spirv.OpShiftLeftLogical:
		return opcIshl, xy, true
	case spirv.OpShiftRightArithmetic:
		return opcIshr, xy, true
	case spirv.OpShiftRightLogical:
		return opcUshr, xy, true
	case spirv.OpDPdx:
		return opcDerivRtx, []componentArg{x}, true
	case spirv.OpDPdy:
		return opcDerivRty, []componentArg{x}, true
	}
	return 0, nil, false
}

func (l *lowerer) lowerSample(i spirv.Instruction) error {
	a := i.Args
	if len(a) < 4 {
		return i.Errorf("invalid sample operands")
	}
	t := l.m.Type(a[0])
	if t == nil || t.Op != spirv.OpTypeVector || t.Count != 4 || t.Elem.Op != spirv.OpTypeFloat {
		return i.Errorf("expected a float4 sample result")
	}
	image, err := l.value(a[2])
	if err != nil || image.image == nil {
		return i.Errorf("expected a combined image sampler")
	}
	coords, err := l.values2(i, a[3])
	if err != nil {
		return err
	}
	if len(coords[0].comps) != 2 {
		return i.Errorf("expected a 2D coordinate")
	}
	var mask uint32
	rest := a[4:]
	if len(rest) > 0 {
		mask, rest = rest[0], rest[1:]
	}
	next := func() (*value, error) {
		if len(rest) == 0 {
			return nil, i.Errorf("missing image operand")
		}
		v, err := l.values2(i, rest[0])
		rest = rest[1:]
		if err != nil {
			return nil, err
		}
		return v[0], nil
	}
	op := opcSample
	var extra []operand
	var offsets *[3]int8
	if mask&^(spirv.ImageOperandsBias|spirv.ImageOperandsLod|spirv.ImageOperandsGrad|spirv.ImageOperandsConstOffset) != 0 {
		return i.Errorf("unsupported image operands 0x%x", mask)
	}
	if mask&spirv.ImageOperandsBias != 0 {
		v, err := next()
		if err != nil {
			return err
		}
		op = opcSampleB
		extra = append(extra, l.source(src(v.comps), []uint8{0}))
	}
	if mask&spirv.ImageOperandsLod != 0 {
		v, err := next()
		if err != nil {
			return err
		}
		op = opcSampleL
		extra = append(extra, l.source(src(v.comps), []uint8{0}))
	}
	if mask&spirv.ImageOperandsGrad != 0 {
		dx, err := next()
		if err != nil {
			return err
		}
		dy, err := next()
		if err != nil {
			return err
		}
		op = opcSampleD
		extra = append(extra, l.source(src(dx.comps), positions(2)), l.source(src(dy.comps), positions(2)))
	}
	if mask&spirv.ImageOperandsConstOffset != 0 {
		if len(rest) == 0 {
			return i.Errorf("missing image operand")
		}
		c, ok := l.constants[rest[0]]
		rest = rest[1:]
		if !ok || len(c.bits) != 2 {
			return i.Errorf("expected a constant 2D offset")
		}
		offsets = &[3]int8{}
		for k, b := range c.bits {
			if int32(b) < -8 || int32(b) > 7 {
				return i.Errorf("texel offset %d is out of range", int32(b))
			}
			offsets[k] = int8(int32(b))
		}
	}
	if len(rest) != 0 || (i.Op == spirv.OpImageSampleExplicitLod) != (op == opcSampleL || op == opcSampleD) {
		return i.Errorf("unsupported image operands")
	}
	if i.Op == spirv.OpImageSampleImplicitLod && l.m.Stage != spvparse.ExecutionModelFragment {
		return i.Errorf("implicit-LOD sampling requires a fragment shader")
	}
	resource := operand{file: fileResource, reg: image.image.texture, swizzle: [4]uint8{0, 1, 2, 3}}
	sampler := operand{file: fileSampler, reg: image.image.sampler, noComps: true}
	srcs := append([]operand{l.source(src(coords[0].comps), positions(2)), resource, sampler}, extra...)
	var key strings.Builder
	fmt.Fprint(&key, "sample", op, offsets != nil)
	if offsets != nil {
		fmt.Fprint(&key, *offsets)
	}
	for _, o := range srcs {
		fmt.Fprint(&key, o.file, o.reg, o.row, o.swizzle, o.imm, o.modifier, o.select1)
	}
	cs := l.pure(key.String(), func() []comp {
		reg := l.newTemp()
		l.emit(instr{op: op, dsts: []operand{dstOperand(fileTemp, reg, 0xf)}, srcs: srcs, offsets: offsets})
		return tempComps(reg, 4)
	})
	return l.define(i, a[0], a[1], cs)
}

func (l *lowerer) describe() string {
	var b strings.Builder
	for _, in := range l.code {
		fmt.Fprintf(&b, "%d %v %v\n", in.op, in.dsts, in.srcs)
	}
	return b.String()
}
