// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import (
	"cmp"
	"math/bits"
	"slices"
)

// allocateRegisters maps virtual temporaries to the components of physical
// temporaries with a linear scan over the structured code, and returns the
// number of physical temporaries. Each component of a temporary has its own
// interval, so that a component that the code no longer reads frees its place
// even while the other components of the temporary are live. A component that
// is live across a loop boundary, and every component of a function variable
// used in a loop, stays live for the whole loop, because the next iteration
// may read it. Vectors keep their components, and scalars move to any free
// component, as fxc packs scalars.
func (l *lowerer) allocateRegisters() uint32 {
	type interval struct {
		start       int // the first instruction that refers to a component
		first, last [4]int
		touch       [2]int // the first and last operand that reads no particular component
		vreg        uint32
		mask        uint8 // components that the code writes or reads
		movable     bool  // a scalar that every writer writes alone
	}
	ranges := make(map[uint32]*interval)
	visit := func(o operand, k int, mask uint8, alone bool) {
		if o.file != fileTemp || o.noComps {
			return
		}
		r, ok := ranges[o.reg]
		if !ok {
			r = &interval{vreg: o.reg, movable: true, touch: [2]int{-1, -1}}
			ranges[o.reg] = r
		}
		r.movable = r.movable && alone
		if mask == 0 {
			if r.touch[0] < 0 {
				r.touch[0] = k
			}
			r.touch[1] = k
			return
		}
		for c := range 4 {
			if mask&(1<<c) == 0 {
				continue
			}
			if r.mask&(1<<c) == 0 {
				r.first[c] = k
			}
			r.last[c] = k
		}
		r.mask |= mask
	}
	// hints lists the temporaries that a mov copies to each temporary, so
	// that the copy can take their place and become a self move.
	type hint struct {
		vreg    uint32
		mask    uint8    // the components that the mov writes
		swizzle [4]uint8 // the components that the mov reads
	}
	hints := make(map[uint32][]hint)
	for k := range l.code {
		in := &l.code[k]
		written := writtenMask(in)
		for i, o := range in.srcs {
			visit(o, k, readMask(in, i, written), true)
		}
		for _, o := range in.dsts {
			visit(o, k, o.mask, bits.OnesCount8(written) == 1)
		}
		if in.op != opcMov || in.control != 0 {
			continue
		}
		d, from := in.dsts[0], in.srcs[0]
		if d.file != fileTemp || from.file != fileTemp || from.modifier != 0 {
			continue
		}
		h := hint{vreg: from.reg, mask: d.mask, swizzle: from.swizzle}
		if from.select1 {
			s := from.swizzle[0]
			h.swizzle = [4]uint8{s, s, s, s}
		}
		hints[d.reg] = append(hints[d.reg], h)
	}
	var loops [][2]int
	for end, start := range parseStructure(l.code).open {
		if l.code[end].op == opcEndloop {
			loops = append(loops, [2]int{start, end})
		}
	}
	slices.SortFunc(loops, func(a, b [2]int) int { return cmp.Compare(a[0], b[0]) })
	for _, r := range ranges {
		for c := range 4 {
			if r.mask&(1<<c) != 0 && r.touch[0] >= 0 {
				r.first[c], r.last[c] = min(r.first[c], r.touch[0]), max(r.last[c], r.touch[1])
			}
		}
	}
	for changed := true; changed; {
		changed = false
		for _, loop := range loops {
			for _, r := range ranges {
				for c := range 4 {
					first, last := r.first[c], r.last[c]
					if r.mask&(1<<c) == 0 || last < loop[0] || first > loop[1] {
						continue
					}
					if first > loop[0] && last < loop[1] && !l.variables[r.vreg] {
						continue
					}
					first, last = min(first, loop[0]), max(last, loop[1])
					if first != r.first[c] || last != r.last[c] {
						r.first[c], r.last[c], changed = first, last, true
					}
				}
			}
		}
	}
	sorted := make([]*interval, 0, len(ranges))
	for _, r := range ranges {
		r.movable = r.movable && bits.OnesCount8(r.mask) == 1
		r.start = r.touch[0]
		for c := range 4 {
			if r.mask&(1<<c) != 0 && (r.start < 0 || r.first[c] < r.start) {
				r.start = r.first[c]
			}
		}
		sorted = append(sorted, r)
	}
	slices.SortFunc(sorted, func(a, b *interval) int {
		if c := cmp.Compare(a.start, b.start); c != 0 {
			return c
		}
		return cmp.Compare(a.vreg, b.vreg)
	})
	type place struct {
		reg      uint32
		from, to uint8 // the component of a movable scalar
		movable  bool
		moved    bool
	}
	physical := make(map[uint32]place, len(sorted))
	// slot is the component c of the temporary r that a physical component
	// holds last.
	type slot struct {
		r *interval
		c int
	}
	var occupants [][4]slot
	// own returns the component of r that physical component c would hold.
	own := func(r *interval, c int) int {
		if r.movable {
			return bits.TrailingZeros8(r.mask)
		}
		return c
	}
	// free reports whether physical component c, which s holds, can take r. A
	// component whose last read is at the instruction that writes the next
	// temporary can be reused, because an instruction reads its sources
	// before it writes its destinations.
	free := func(s slot, r *interval, c int) bool {
		if s.r == nil {
			return true
		}
		end, start := s.r.last[s.c], r.first[own(r, c)]
		return end <= start && end != s.r.first[s.c] || end < start
	}
	fits := func(reg int, mask uint8, r *interval) bool {
		for c := range 4 {
			if mask&(1<<c) != 0 && !free(occupants[reg][c], r, c) {
				return false
			}
		}
		return true
	}
	for _, r := range sorted {
		reg, mask := -1, r.mask
		for _, h := range hints[r.vreg] {
			pl, ok := physical[h.vreg]
			if !ok {
				continue
			}
			// at returns the physical component that the mov reads for
			// component c.
			at := func(c int) uint8 {
				if pl.movable {
					return pl.to
				}
				return h.swizzle[c]
			}
			if r.movable {
				if c := at(bits.TrailingZeros8(h.mask)); fits(int(pl.reg), 1<<c, r) {
					reg, mask = int(pl.reg), 1<<c
					break
				}
				continue
			}
			same := true
			for c := range 4 {
				if h.mask&(1<<c) != 0 && at(c) != uint8(c) {
					same = false
				}
			}
			if same && fits(int(pl.reg), r.mask, r) {
				reg = int(pl.reg)
				break
			}
		}
		for p := range occupants {
			if reg >= 0 {
				break
			}
			if r.movable {
				for c := range 4 {
					if free(occupants[p][c], r, c) {
						reg, mask = p, 1<<c
						break
					}
				}
			} else if fits(p, r.mask, r) {
				reg = p
			}
		}
		if reg < 0 {
			reg = len(occupants)
			occupants = append(occupants, [4]slot{})
			if r.movable {
				mask = 1
			}
		}
		for c := range 4 {
			if mask&(1<<c) != 0 {
				occupants[reg][c] = slot{r: r, c: own(r, c)}
			}
		}
		pl := place{reg: uint32(reg), movable: r.movable}
		if r.movable {
			pl.from, pl.to = uint8(bits.TrailingZeros8(r.mask)), uint8(bits.TrailingZeros8(mask))
			pl.moved = pl.from != pl.to
		}
		physical[r.vreg] = pl
	}
	for k := range l.code {
		in := &l.code[k]
		moved, from := false, uint8(0)
		for _, o := range in.dsts {
			if pl := physical[o.reg]; o.file == fileTemp && pl.moved {
				moved, from = true, pl.from
			}
		}
		if moved {
			// The instruction writes one component: make each lane of its
			// sources read what the lane of that component read.
			replicate(in, from)
		}
		for j := range in.dsts {
			o := &in.dsts[j]
			if o.file != fileTemp || o.noComps {
				continue
			}
			pl := physical[o.reg]
			o.reg = pl.reg
			if pl.moved {
				o.mask = 1 << pl.to
			}
		}
		for j := range in.srcs {
			o := &in.srcs[j]
			if o.file != fileTemp || o.noComps {
				continue
			}
			pl := physical[o.reg]
			o.reg = pl.reg
			if pl.moved {
				o.swizzle = [4]uint8{pl.to, pl.to, pl.to, pl.to}
			}
		}
	}
	return uint32(len(occupants))
}

// replicate makes every lane of the sources of in read what lane from reads,
// for an instruction that writes component from alone.
func replicate(in *instr, from uint8) {
	switch {
	case isSample(in.op):
		// The resource swizzle maps destination components to channels.
		t := &in.srcs[1]
		s := t.swizzle[from]
		t.swizzle = [4]uint8{s, s, s, s}
		return
	case !isComponentWise(in.op):
		return
	}
	for i := range in.srcs {
		o := &in.srcs[i]
		switch {
		case o.noComps || o.file == fileNull || o.select1:
		case o.file == fileImmediate:
			if len(o.imm) == 4 {
				o.imm = []uint32{o.imm[from]}
			}
		default:
			s := o.swizzle[from]
			o.swizzle = [4]uint8{s, s, s, s}
		}
	}
}
