// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import (
	"math/bits"
	"slices"
)

// vectorize combines pairs of component-wise instructions that apply the same
// operation into one instruction, as fxc computes independent values in the
// components of one register. It moves the temporaries that the two
// instructions write into the components of one temporary, and does the same
// for the temporaries that each pair of sources reads, so that each source
// becomes one operand with a swizzle. A pair combines in straight-line code,
// when one of the two instructions can move next to the other. It runs before
// register allocation, which keeps the components of each temporary together.
func (l *lowerer) vectorize() {
	for l.vectorizePair() {
	}
}

// vectorizePair combines the first pair that it finds, and reports whether it
// found one.
func (l *lowerer) vectorizePair() bool {
	used := l.usedComponents()
	movable := l.movableTemporaries()
	for j := range l.code {
		if !vectorCandidate(&l.code[j]) {
			continue
		}
		for i := j - 1; i >= 0 && !isControl(l.code[i].op); i-- {
			a, b := &l.code[i], &l.code[j]
			if a.op != b.op || a.control != b.control || !vectorCandidate(a) {
				continue
			}
			moves, ok := planMoves(a, b, used, movable)
			if !ok {
				continue
			}
			x, y := cloneInstr(*a), cloneInstr(*b)
			for _, m := range moves {
				m.apply(&x)
				m.apply(&y)
			}
			merged, ok := merge(&x, &y)
			if !ok {
				continue
			}
			up, down := true, true
			for k := i + 1; k < j; k++ {
				up = up && independent(&l.code[k], b)
				down = down && independent(a, &l.code[k])
			}
			if !up && !down {
				continue
			}
			for _, m := range moves {
				for k := range l.code {
					m.apply(&l.code[k])
				}
				if l.variables[m.from] {
					l.variables[m.to] = true
				}
			}
			if up {
				l.code[i] = merged
				l.code = slices.Delete(l.code, j, j+1)
			} else {
				l.code[j] = merged
				l.code = slices.Delete(l.code, i, i+1)
			}
			return true
		}
	}
	return false
}

// vectorCandidate reports whether in may combine with another instruction.
func vectorCandidate(in *instr) bool {
	if !isComponentWise(in.op) || len(in.dsts) != 1 {
		return false
	}
	f := in.dsts[0].file
	return f == fileTemp || f == fileOutput
}

func cloneInstr(in instr) instr {
	in.dsts, in.srcs = slices.Clone(in.dsts), slices.Clone(in.srcs)
	for i := range in.srcs {
		in.srcs[i].imm = slices.Clone(in.srcs[i].imm)
	}
	return in
}

// independent reports whether x and y can trade places: neither writes what
// the other reads or writes.
func independent(x, y *instr) bool {
	for _, o := range x.dsts {
		if o.file != fileNull && (writes(y, o.file, o.reg, o.mask) || reads(y, o.file, o.reg, o.mask)) {
			return false
		}
	}
	for _, o := range y.dsts {
		if o.file != fileNull && reads(x, o.file, o.reg, o.mask) {
			return false
		}
	}
	return true
}

// usedComponents returns the components of each temporary that the code
// writes or reads.
func (l *lowerer) usedComponents() []uint8 {
	used := make([]uint8, l.temps)
	for k := range l.code {
		in := &l.code[k]
		written := writtenMask(in)
		for _, o := range in.dsts {
			if o.file == fileTemp {
				used[o.reg] |= o.mask
			}
		}
		for i, o := range in.srcs {
			if o.file == fileTemp {
				used[o.reg] |= readMask(in, i, written)
			}
		}
	}
	return used
}

// movableTemporaries reports for each temporary whether its components can
// move: every instruction that writes it writes nothing else.
func (l *lowerer) movableTemporaries() []bool {
	movable := make([]bool, l.temps)
	for i := range movable {
		movable[i] = true
	}
	for k := range l.code {
		in := &l.code[k]
		n := 0
		for _, o := range in.dsts {
			if o.file != fileNull {
				n++
			}
		}
		if n > 1 {
			for _, o := range in.dsts {
				if o.file == fileTemp {
					movable[o.reg] = false
				}
			}
		}
	}
	return movable
}

// componentMove moves the components of temporary from to the components
// perm of temporary to.
type componentMove struct {
	from, to uint32
	perm     [4]uint8
}

// planMoves returns the moves that make a and b write one temporary and read
// one register in each source, when the temporaries to join fit in four
// components.
func planMoves(a, b *instr, used []uint8, movable []bool) ([]componentMove, bool) {
	// groups lists the temporaries to join; the first of each stays.
	var groups [][]uint32
	join := func(x, y uint32) bool {
		gx := slices.IndexFunc(groups, func(g []uint32) bool { return slices.Contains(g, x) })
		gy := slices.IndexFunc(groups, func(g []uint32) bool { return slices.Contains(g, y) })
		switch {
		case gx >= 0 && gx == gy:
		case gx < 0 && gy < 0:
			groups = append(groups, []uint32{x, y})
		case gx >= 0 && gy < 0:
			groups[gx] = append(groups[gx], y)
		case gx < 0 && gy >= 0:
			groups[gy] = append([]uint32{x}, groups[gy]...)
		default:
			groups[gx] = append(groups[gx], groups[gy]...)
			groups = slices.Delete(groups, gy, gy+1)
		}
		return true
	}
	da, db := a.dsts[0], b.dsts[0]
	switch {
	case da.file != db.file:
		return nil, false
	case da.file == fileTemp && da.reg != db.reg:
		join(da.reg, db.reg)
	case da.reg != db.reg || da.mask&db.mask != 0:
		return nil, false
	}
	for i := range a.srcs {
		x, y := a.srcs[i], b.srcs[i]
		if x.file == fileTemp && y.file == fileTemp && x.reg != y.reg {
			join(x.reg, y.reg)
		}
	}
	var moves []componentMove
	for _, g := range groups {
		taken := used[g[0]]
		for _, reg := range g[1:] {
			if !movable[reg] || bits.OnesCount8(taken)+bits.OnesCount8(used[reg]) > 4 {
				return nil, false
			}
			m := componentMove{from: reg, to: g[0], perm: [4]uint8{0, 1, 2, 3}}
			for c := range uint8(4) {
				if used[reg]&(1<<c) == 0 {
					continue
				}
				free := uint8(bits.TrailingZeros8(^taken))
				m.perm[c] = free
				taken |= 1 << free
			}
			moves = append(moves, m)
		}
	}
	return moves, true
}

// apply rewrites the operands of in that refer to the components of m.from.
func (m componentMove) apply(in *instr) {
	moved := false
	for i := range in.dsts {
		o := &in.dsts[i]
		if o.file != fileTemp || o.reg != m.from {
			continue
		}
		var mask uint8
		for c := range 4 {
			if o.mask&(1<<c) != 0 {
				mask |= 1 << m.perm[c]
			}
		}
		m.moveLanes(in, o.mask)
		o.reg, o.mask, moved = m.to, mask, true
	}
	for i := range in.srcs {
		o := &in.srcs[i]
		if o.file != fileTemp || o.reg != m.from {
			continue
		}
		o.reg = m.to
		for c := range 4 {
			o.swizzle[c] = m.perm[o.swizzle[c]]
		}
	}
	if moved {
		normalizeSources(in)
	}
}

// moveLanes makes lane perm[c] of each source of in, which writes components
// mask, read what lane c reads.
func (m componentMove) moveLanes(in *instr, mask uint8) {
	switch {
	case isSample(in.op):
		// The resource swizzle maps destination components to channels.
		t := &in.srcs[1]
		old := t.swizzle
		for c := range 4 {
			if mask&(1<<c) != 0 {
				t.swizzle[m.perm[c]] = old[c]
			}
		}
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
				imm := slices.Clone(o.imm)
				for c := range 4 {
					if mask&(1<<c) != 0 {
						imm[m.perm[c]] = o.imm[c]
					}
				}
				o.imm = imm
			}
		default:
			old := o.swizzle
			for c := range 4 {
				if mask&(1<<c) != 0 {
					o.swizzle[m.perm[c]] = old[c]
				}
			}
		}
	}
}
