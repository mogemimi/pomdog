// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import (
	"math/bits"
	"slices"
)

// The passes in this file rewrite the structured code before register
// allocation, while temporaries are still virtual. Lowering already folds
// constants and reuses dominating computations (see aluControl and pure).
// These passes remove what lowering cannot see: results that no instruction
// reads, copies, loops that run once, small branches, and multiplies that feed
// adds. They follow fxc, which selects the results of small branches with movc,
// adds the constants of two adds in a row, collects like terms, multiplies by
// the constant factor of a product last, and contracts a multiply and an add
// into mad. After them, vectorize combines pairs of independent instructions
// that apply the same operation. Two passes run after register allocation:
// removeSelfMoves and mergeInstructions.

// optimize runs the passes until none of them changes the code.
func (l *lowerer) optimize() {
	for i := range 16 {
		changed := l.eliminateDeadCode()
		changed = l.removeEmptyBranches() || changed
		changed = l.unwrapLoops() || changed
		changed = l.convertBranches() || changed
		changed = l.propagateCopies() || changed
		changed = l.eliminateDeadCode() || changed
		changed = l.retargetCopies() || changed
		changed = l.coalesceCopies() || changed
		changed = l.foldAddedConstants() || changed
		changed = l.collectLikeTerms() || changed
		if i == 0 {
			// fxc moves the constant of each product in the source once, and
			// leaves the products that moving creates.
			changed = l.reassociateConstants() || changed
		}
		changed = l.fuseMultiplyAdd() || changed
		if !changed {
			return
		}
	}
}

func isControl(op opcode) bool {
	switch op {
	case opcIf, opcElse, opcEndif, opcLoop, opcEndloop, opcBreak, opcBreakc,
		opcContinue, opcContinuec, opcRet, opcDiscard:
		return true
	}
	return false
}

func isSample(op opcode) bool {
	return op == opcSample || op == opcSampleL || op == opcSampleB || op == opcSampleD
}

func isDot(op opcode) bool {
	return op == opcDp2 || op == opcDp3 || op == opcDp4
}

// isComponentWise reports whether destination component c of an instruction
// reads component c of each source swizzle.
func isComponentWise(op opcode) bool {
	return !isControl(op) && !isSample(op) && !isDot(op)
}

// acceptsFloatModifiers reports whether source k of op is a floating-point
// value, on which the neg and abs modifiers mean the float operations.
func acceptsFloatModifiers(op opcode, k int) bool {
	switch op {
	case opcAdd, opcMul, opcMad, opcDiv, opcMin, opcMax, opcDp2, opcDp3, opcDp4,
		opcEq, opcNe, opcLt, opcGe, opcFrc, opcRoundNe, opcRoundNi, opcRoundPi,
		opcRoundZ, opcExp, opcLog, opcSqrt, opcRsq, opcSincos, opcFtoi, opcFtou,
		opcDerivRtx, opcDerivRty, opcMov:
		return true
	case opcMovc:
		return k > 0
	}
	return false
}

func acceptsSaturate(op opcode) bool {
	switch op {
	case opcAdd, opcMul, opcMad, opcDiv, opcMov, opcMin, opcMax, opcFrc, opcRoundNe,
		opcRoundNi, opcRoundPi, opcRoundZ, opcExp, opcLog, opcRsq, opcSqrt,
		opcDp2, opcDp3, opcDp4:
		return true
	}
	return false
}

// writtenMask returns the components that the destinations of in write.
func writtenMask(in *instr) uint8 {
	var m uint8
	for _, o := range in.dsts {
		if o.file != fileNull {
			m |= o.mask
		}
	}
	return m
}

// readMask returns the components of source k that in reads when its
// destinations write the components of written.
func readMask(in *instr, k int, written uint8) uint8 {
	o := &in.srcs[k]
	switch o.file {
	case fileTemp, fileInput, fileConstantBuffer:
	default:
		return 0
	}
	if o.noComps {
		return 0
	}
	if o.select1 {
		return 1 << o.swizzle[0]
	}
	comps := written
	switch {
	case in.op == opcDp2:
		comps = 0x3
	case in.op == opcDp3:
		comps = 0x7
	case in.op == opcDp4:
		comps = 0xf
	case isSample(in.op):
		// Coordinates and gradients of 2D textures.
		comps = 0x3
	}
	var m uint8
	for c := range 4 {
		if comps&(1<<c) != 0 {
			m |= 1 << o.swizzle[c]
		}
	}
	return m
}

// normalizeSources makes the swizzles of a component-wise instruction refer
// only to the components it reads, and selects one component as fxc does when
// the instruction writes one.
func normalizeSources(in *instr) {
	written := writtenMask(in)
	if written == 0 || !isComponentWise(in.op) {
		return
	}
	first := uint8(bits.TrailingZeros8(written))
	single := bits.OnesCount8(written) == 1
	for i := range in.srcs {
		o := &in.srcs[i]
		switch {
		case o.noComps || o.file == fileNull || o.select1:
		case o.file == fileImmediate:
			if single && len(o.imm) == 4 {
				o.imm = []uint32{o.imm[first]}
			}
		case single:
			s := o.swizzle[first]
			o.swizzle, o.select1 = [4]uint8{s, s, s, s}, true
		default:
			for c := range 4 {
				if written&(1<<c) == 0 {
					o.swizzle[c] = o.swizzle[first]
				}
			}
		}
	}
}

// structure matches the instructions that open and close constructs.
type structure struct {
	open   map[int]int // endif or endloop to its if or loop
	close  map[int]int // if or loop to its endif or endloop
	elseOf map[int]int // if to its else
}

func parseStructure(code []instr) structure {
	s := structure{open: make(map[int]int), close: make(map[int]int), elseOf: make(map[int]int)}
	var stack []int
	for k, in := range code {
		switch in.op {
		case opcIf, opcLoop:
			stack = append(stack, k)
		case opcElse:
			s.elseOf[stack[len(stack)-1]] = k
		case opcEndif, opcEndloop:
			start := stack[len(stack)-1]
			stack = stack[:len(stack)-1]
			s.open[k], s.close[start] = start, k
		}
	}
	return s
}

func compact(code []instr, dead []bool) []instr {
	out := code[:0]
	for k, in := range code {
		if !dead[k] {
			out = append(out, in)
		}
	}
	return out
}

// deadCode computes which components of the virtual temporaries are live,
// walking the structured code backward.
type deadCode struct {
	code    []instr
	s       structure
	loops   []loopLiveness
	dead    []bool
	changed bool
	// liveOut, if set, receives the live components after each instruction
	// that is not a control instruction, and the walk changes no code.
	liveOut [][]uint8
}

type loopLiveness struct {
	after, head []uint8 // live after endloop and at the start of the body
}

func union(a, b []uint8) []uint8 {
	r := slices.Clone(a)
	for i := range r {
		r[i] |= b[i]
	}
	return r
}

// eliminateDeadCode removes instructions whose results no instruction reads,
// and narrows the write masks of the others to the components that are read.
func (l *lowerer) eliminateDeadCode() bool {
	d := &deadCode{code: l.code, s: parseStructure(l.code), dead: make([]bool, len(l.code))}
	d.run(0, len(l.code), make([]uint8, l.temps), true)
	l.code = compact(l.code, d.dead)
	return d.changed
}

// run walks code[lo:hi] backward from the live components out and returns the
// live components before it. Only a run with mutate set changes the code, so
// that the walks that iterate a loop to its fixed point change nothing.
func (d *deadCode) run(lo, hi int, out []uint8, mutate bool) []uint8 {
	live := slices.Clone(out)
	for k := hi - 1; k >= lo; k-- {
		in := &d.code[k]
		switch in.op {
		case opcEndif:
			start := d.s.open[k]
			var taken, other []uint8
			if mid, ok := d.s.elseOf[start]; ok {
				taken = d.run(start+1, mid, live, mutate)
				other = d.run(mid+1, k, live, mutate)
			} else {
				taken = d.run(start+1, k, live, mutate)
				other = live
			}
			live = union(taken, other)
			d.use(&d.code[start], live)
			k = start
		case opcEndloop:
			start := d.s.open[k]
			head := make([]uint8, len(live))
			for {
				d.loops = append(d.loops, loopLiveness{after: live, head: head})
				in := d.run(start+1, k, head, false)
				d.loops = d.loops[:len(d.loops)-1]
				next := union(head, in)
				if slices.Equal(next, head) {
					break
				}
				head = next
			}
			if mutate {
				d.loops = append(d.loops, loopLiveness{after: live, head: head})
				d.run(start+1, k, head, true)
				d.loops = d.loops[:len(d.loops)-1]
			}
			live = head
			k = start
		case opcBreak:
			live = slices.Clone(d.loops[len(d.loops)-1].after)
		case opcContinue:
			live = slices.Clone(d.loops[len(d.loops)-1].head)
		case opcBreakc:
			live = union(live, d.loops[len(d.loops)-1].after)
			d.use(in, live)
		case opcContinuec:
			live = union(live, d.loops[len(d.loops)-1].head)
			d.use(in, live)
		case opcRet:
			clear(live)
		case opcDiscard:
			d.use(in, live)
		default:
			if mutate && d.liveOut != nil {
				d.liveOut[k] = slices.Clone(live)
			}
			d.transfer(k, live, mutate && d.liveOut == nil)
		}
	}
	return live
}

// liveness returns the components of the virtual temporaries that are live
// after each instruction, or nil for control instructions.
func (l *lowerer) liveness() [][]uint8 {
	d := &deadCode{code: l.code, s: parseStructure(l.code), dead: make([]bool, len(l.code)), liveOut: make([][]uint8, len(l.code))}
	d.run(0, len(l.code), make([]uint8, l.temps), true)
	return d.liveOut
}

// use marks the components that a control instruction reads.
func (d *deadCode) use(in *instr, live []uint8) {
	for i, o := range in.srcs {
		if o.file == fileTemp {
			live[o.reg] |= readMask(in, i, 0)
		}
	}
}

func (d *deadCode) transfer(k int, live []uint8, mutate bool) {
	in := &d.code[k]
	needed := make([]uint8, len(in.dsts))
	var written uint8
	for i, o := range in.dsts {
		switch o.file {
		case fileNull:
		case fileTemp:
			needed[i] = o.mask & live[o.reg]
		default:
			needed[i] = o.mask
		}
		written |= needed[i]
	}
	if written == 0 {
		if mutate {
			d.dead[k], d.changed = true, true
		}
		return
	}
	for i, o := range in.dsts {
		if o.file == fileTemp {
			live[o.reg] &^= needed[i]
		}
	}
	if mutate {
		narrowed := false
		for i := range in.dsts {
			o := &in.dsts[i]
			switch {
			case o.file == fileNull || o.mask == needed[i]:
			case needed[i] == 0:
				in.dsts[i], narrowed = nullOperand(), true
			default:
				o.mask, narrowed = needed[i], true
			}
		}
		if narrowed {
			normalizeSources(in)
			d.changed = true
		}
	}
	for i, o := range in.srcs {
		if o.file == fileTemp {
			live[o.reg] |= readMask(in, i, written)
		}
	}
}

// removeEmptyBranches removes branches without instructions, which dead code
// elimination leaves behind.
func (l *lowerer) removeEmptyBranches() bool {
	changed := false
	for again := true; again; {
		again = false
		dead := make([]bool, len(l.code))
		for k := 0; k+1 < len(l.code); k++ {
			in, next := &l.code[k], l.code[k+1].op
			switch {
			case in.op == opcElse && next == opcEndif:
				dead[k] = true
			case in.op == opcIf && next == opcEndif:
				dead[k], dead[k+1] = true, true
				k++
			case in.op == opcIf && next == opcElse:
				in.control ^= opcTestNonZeroBit
				dead[k+1] = true
				k++
			default:
				continue
			}
			again, changed = true, true
		}
		l.code = compact(l.code, dead)
	}
	return changed
}

// unwrapLoops replaces loops that run once, which lowering emits for
// constructs that branch to their merge block, with if constructs: a branch
// that leaves the loop becomes an arm, and the code after it the other arm.
func (l *lowerer) unwrapLoops() bool {
	s := parseStructure(l.code)
	out := make([]instr, 0, len(l.code))
	changed := false
	for k := 0; k < len(l.code); k++ {
		if end, ok := s.close[k]; ok && l.code[k].op == opcLoop && l.code[end-1].op == opcBreak && leavesOnce(l.code, s, k+1, end-1) {
			out = unwrap(l.code, s, k+1, end-1, out)
			k, changed = end, true
			continue
		}
		out = append(out, l.code[k])
	}
	l.code = out
	return changed
}

// leavesOnce reports whether the body code[lo:hi] of a loop that ends with
// break leaves the loop only with breakc at its top level, or with break as
// the last instruction of an arm of an if construct at its top level.
func leavesOnce(code []instr, s structure, lo, hi int) bool {
	depth := 0
	for k := lo; k < hi; k++ {
		switch code[k].op {
		case opcLoop:
			k = s.close[k]
		case opcIf:
			depth++
		case opcEndif:
			depth--
		case opcContinue, opcContinuec:
			return false
		case opcBreakc:
			if depth != 0 {
				return false
			}
		case opcBreak:
			if next := code[k+1].op; depth != 1 || next != opcElse && next != opcEndif {
				return false
			}
		}
	}
	return true
}

// unwrap appends the body code[lo:hi] of a loop that leavesOnce accepts to
// out, without the loop.
func unwrap(code []instr, s structure, lo, hi int, out []instr) []instr {
	for k := lo; k < hi; k++ {
		in := code[k]
		switch in.op {
		case opcLoop:
			out = append(out, code[k:s.close[k]+1]...)
			k = s.close[k]
			continue
		case opcBreakc:
			out = append(out, instr{op: opcIf, control: in.control ^ opcTestNonZeroBit, srcs: in.srcs})
			out = unwrap(code, s, k+1, hi, out)
			return append(out, instr{op: opcEndif})
		case opcIf:
		default:
			out = append(out, in)
			continue
		}
		end := s.close[k]
		taken, other := code[k+1:end], []instr(nil)
		if mid, ok := s.elseOf[k]; ok {
			taken, other = code[k+1:mid], code[mid+1:end]
		}
		leaves := func(arm []instr) bool { return len(arm) > 0 && arm[len(arm)-1].op == opcBreak }
		if !leaves(taken) && !leaves(other) {
			out = append(out, code[k:end+1]...)
			k = end
			continue
		}
		out = append(out, in)
		for i, arm := range [][]instr{taken, other} {
			if i == 1 {
				out = append(out, instr{op: opcElse})
			}
			if leaves(arm) {
				out = append(out, arm[:len(arm)-1]...)
			} else {
				out = append(out, arm...)
				out = unwrap(code, s, end+1, hi, out)
			}
		}
		return append(out, instr{op: opcEndif})
	}
	return out
}

// maxConvertedWork bounds the instructions other than mov in the branches of
// an if construct that convertBranches replaces. fxc flattens the branches of
// fxaa_ps that select the blend direction by mode, which hold 11.
const maxConvertedWork = 12

// convertBranches replaces if constructs whose branches only compute
// temporaries: it computes both branches into new temporaries and selects the
// results with movc, as fxc flattens small branches. Copy propagation then
// makes the movc instructions read the copied values.
func (l *lowerer) convertBranches() bool {
	s := parseStructure(l.code)
	out := make([]instr, 0, len(l.code))
	changed := false
	for k := 0; k < len(l.code); k++ {
		if l.code[k].op == opcIf {
			if converted, ok := l.convertBranch(k, s); ok {
				out = append(out, converted...)
				k, changed = s.close[k], true
				continue
			}
		}
		out = append(out, l.code[k])
	}
	l.code = out
	return changed
}

func (l *lowerer) convertBranch(start int, s structure) ([]instr, bool) {
	end := s.close[start]
	arms := [2][]instr{l.code[start+1 : end], nil}
	if mid, ok := s.elseOf[start]; ok {
		arms = [2][]instr{l.code[start+1 : mid], l.code[mid+1 : end]}
	}
	// arms[0] runs when the condition is nonzero.
	if l.code[start].control&opcTestNonZeroBit == 0 {
		arms[0], arms[1] = arms[1], arms[0]
	}
	cond := l.code[start].srcs[0]
	if cond.file == fileImmediate {
		return nil, false
	}
	var writers [2]map[uint32]*[4]int
	work := 0
	for side, arm := range arms {
		w, ok := branchWriters(arm)
		if !ok {
			return nil, false
		}
		writers[side] = w
		for _, in := range arm {
			if in.op != opcMov {
				work++
			}
		}
	}
	written := func(side int, reg uint32, c uint8) bool {
		w := writers[side][reg]
		return w != nil && w[c] > 0
	}
	if work > maxConvertedWork || cond.file == fileTemp && (written(0, cond.reg, cond.swizzle[0]) || written(1, cond.reg, cond.swizzle[0])) {
		return nil, false
	}
	var out []instr
	var renamed [2]map[uint32]uint32
	for side, arm := range arms {
		renamed[side], out = l.renameBranch(arm, out)
	}
	cond.select1 = false
	cond.swizzle = [4]uint8{cond.swizzle[0], cond.swizzle[0], cond.swizzle[0], cond.swizzle[0]}
	var regs []uint32
	for side := range writers {
		for reg := range writers[side] {
			if side == 0 || writers[0][reg] == nil {
				regs = append(regs, reg)
			}
		}
	}
	slices.Sort(regs)
	regs = orderSelections(regs, arms, writers)
	// The movc that overwrites the temporary that the condition copies goes
	// last, so that copy propagation can make the others read it.
	for k := start - 1; k >= 0 && cond.file == fileTemp && !isControl(l.code[k].op); k-- {
		in := &l.code[k]
		if !writes(in, fileTemp, cond.reg, 1<<cond.swizzle[0]) {
			continue
		}
		if from := in.srcs[0]; in.op == opcMov && in.control == 0 && from.file == fileTemp && from.modifier == 0 {
			if i := slices.Index(regs, from.reg); i >= 0 {
				regs = append(slices.Delete(regs, i, i+1), from.reg)
			}
		}
		break
	}
	for _, reg := range regs {
		// NOTE: One movc selects the components that the same instructions
		// write in each branch, so that copy propagation can replace its
		// sources with the sources of those instructions.
		var groups [][2]int
		var masks []uint8
		for c := range uint8(4) {
			var key [2]int
			for side := range writers {
				if w := writers[side][reg]; w != nil {
					key[side] = w[c]
				}
			}
			if key == [2]int{} {
				continue
			}
			i := slices.Index(groups, key)
			if i < 0 {
				groups, masks = append(groups, key), append(masks, 0)
				i = len(groups) - 1
			}
			masks[i] |= 1 << c
		}
		for i, key := range groups {
			value := func(side int) operand {
				o := operand{file: fileTemp, reg: reg, swizzle: [4]uint8{0, 1, 2, 3}}
				if key[side] > 0 {
					o.reg = renamed[side][reg]
				}
				return o
			}
			movc := instr{op: opcMovc, dsts: []operand{dstOperand(fileTemp, reg, masks[i])}, srcs: []operand{cond, value(0), value(1)}}
			normalizeSources(&movc)
			out = append(out, movc)
		}
	}
	return out, true
}

// orderSelections orders the movc instructions that select the temporaries
// regs, so that the movc of a temporary that a branch copies from another one
// precedes the movc that overwrites the other one. Copy propagation can then
// make the first movc read the other temporary.
func orderSelections(regs []uint32, arms [2][]instr, writers [2]map[uint32]*[4]int) []uint32 {
	before := make(map[uint32][]uint32) // a temporary to those its movc must precede
	pending := make(map[uint32]int)     // a temporary to the movcs that must precede its own
	for _, reg := range regs {
		for side, arm := range arms {
			w := writers[side][reg]
			if w == nil {
				continue
			}
			for c := range 4 {
				if w[c] == 0 {
					continue
				}
				mv := &arm[w[c]-1]
				from := mv.srcs[0]
				if mv.op != opcMov || from.file != fileTemp || from.reg == reg || writers[side][from.reg] == nil && !slices.Contains(regs, from.reg) {
					continue
				}
				// The mov reads the temporary before the branch writes it.
				if ws := writers[side][from.reg]; ws != nil && slices.ContainsFunc(ws[:], func(k int) bool { return k > 0 && k < w[c] }) {
					continue
				}
				if !slices.Contains(before[reg], from.reg) {
					before[reg] = append(before[reg], from.reg)
					pending[from.reg]++
				}
			}
		}
	}
	ordered := make([]uint32, 0, len(regs))
	done := make(map[uint32]bool)
	for len(ordered) < len(regs) {
		next := -1
		for i, reg := range regs {
			if !done[reg] && pending[reg] == 0 {
				next = i
				break
			}
		}
		if next < 0 {
			// The copies form a cycle.
			for _, reg := range regs {
				if !done[reg] {
					ordered = append(ordered, reg)
				}
			}
			break
		}
		reg := regs[next]
		done[reg] = true
		ordered = append(ordered, reg)
		for _, other := range before[reg] {
			pending[other]--
		}
	}
	return ordered
}

// branchWriters returns, for each component of the temporaries that a
// branch writes, one plus the index of the last instruction that writes it.
// It fails unless the branch writes nothing else and each of its operands
// reads either components that the branch wrote before or ones that it did
// not.
func branchWriters(arm []instr) (map[uint32]*[4]int, bool) {
	writers := make(map[uint32]*[4]int)
	for k := range arm {
		in := &arm[k]
		if isControl(in.op) || isSample(in.op) {
			return nil, false
		}
		written := writtenMask(in)
		for i, o := range in.srcs {
			if o.file != fileTemp {
				continue
			}
			read := readMask(in, i, written)
			var w uint8
			if ws := writers[o.reg]; ws != nil {
				for c := range 4 {
					if ws[c] > 0 {
						w |= 1 << c
					}
				}
			}
			if w&read != 0 && w&read != read {
				return nil, false
			}
		}
		for _, o := range in.dsts {
			switch o.file {
			case fileNull:
				continue
			case fileTemp:
			default:
				return nil, false
			}
			ws := writers[o.reg]
			if ws == nil {
				ws = new([4]int)
				writers[o.reg] = ws
			}
			for c := range 4 {
				if o.mask&(1<<c) != 0 {
					ws[c] = k + 1
				}
			}
		}
	}
	return writers, true
}

// renameBranch appends the instructions of a branch to out, writing new
// temporaries instead of the ones that the branch writes, and returns the new
// temporaries.
func (l *lowerer) renameBranch(arm []instr, out []instr) (map[uint32]uint32, []instr) {
	renamed := make(map[uint32]uint32)
	written := make(map[uint32]uint8)
	for _, in := range arm {
		in.srcs, in.dsts = slices.Clone(in.srcs), slices.Clone(in.dsts)
		mask := writtenMask(&in)
		for i := range in.srcs {
			o := &in.srcs[i]
			if o.file == fileTemp && written[o.reg]&readMask(&in, i, mask) != 0 {
				o.reg = renamed[o.reg]
			}
		}
		for i := range in.dsts {
			o := &in.dsts[i]
			if o.file != fileTemp {
				continue
			}
			t, ok := renamed[o.reg]
			if !ok {
				t = l.newTemp()
				renamed[o.reg] = t
			}
			written[o.reg] |= o.mask
			o.reg = t
		}
		out = append(out, in)
	}
	return renamed, out
}

// defUse counts the instructions that write and read each component of the
// virtual temporaries.
type defUse struct {
	defs  []int32 // number of writing instructions
	defAt []int32 // the last writing instruction
	uses  []int32 // number of reading operands
}

func analyze(code []instr, temps uint32) *defUse {
	n := 4 * int(temps)
	du := &defUse{defs: make([]int32, n), defAt: make([]int32, n), uses: make([]int32, n)}
	for k := range code {
		in := &code[k]
		for _, o := range in.dsts {
			if o.file != fileTemp {
				continue
			}
			for c := range uint32(4) {
				if o.mask&(1<<c) != 0 {
					du.defs[4*o.reg+c]++
					du.defAt[4*o.reg+c] = int32(k)
				}
			}
		}
		written := writtenMask(in)
		for i, o := range in.srcs {
			if o.file != fileTemp {
				continue
			}
			m := readMask(in, i, written)
			for c := range uint32(4) {
				if m&(1<<c) != 0 {
					du.uses[4*o.reg+c]++
				}
			}
		}
	}
	return du
}

// singleDef returns the instruction that writes every component of mask of
// temporary reg, if one instruction is the only writer of all of them.
func (du *defUse) singleDef(reg uint32, mask uint8) int {
	at := -1
	for c := range uint32(4) {
		if mask&(1<<c) == 0 {
			continue
		}
		key := 4*reg + c
		if du.defs[key] != 1 || at >= 0 && int(du.defAt[key]) != at {
			return -1
		}
		at = int(du.defAt[key])
	}
	return at
}

// dominates reports whether control always passes instruction j before it
// reaches instruction u, for j < u.
func dominates(code []instr, j, u int) bool {
	depth := 0
	for k := j + 1; k < u; k++ {
		switch code[k].op {
		case opcIf, opcLoop:
			depth++
		case opcElse:
			if depth == 0 {
				return false
			}
		case opcEndif, opcEndloop:
			if depth == 0 {
				return false
			}
			depth--
		}
	}
	return true
}

func writes(in *instr, file regFile, reg uint32, mask uint8) bool {
	for _, o := range in.dsts {
		if o.file == file && o.reg == reg && o.mask&mask != 0 {
			return true
		}
	}
	return false
}

func reads(in *instr, file regFile, reg uint32, mask uint8) bool {
	written := writtenMask(in)
	for i, o := range in.srcs {
		if o.file == file && o.reg == reg && readMask(in, i, written)&mask != 0 {
			return true
		}
	}
	return false
}

// keepsValue reports whether components mask of temporary reg hold the value
// that they hold after instruction j when control reaches instruction u, which
// j dominates. Loops that enclose u but not j may write them after u.
func keepsValue(code []instr, s structure, reg uint32, mask uint8, j, u int) bool {
	for k := j + 1; k < u; k++ {
		if writes(&code[k], fileTemp, reg, mask) {
			return false
		}
		if code[k].op != opcLoop || s.close[k] < u {
			continue
		}
		for q := k + 1; q < s.close[k]; q++ {
			if writes(&code[q], fileTemp, reg, mask) {
				return false
			}
		}
	}
	return true
}

func composeModifiers(outer, inner uint32) uint32 {
	switch {
	case inner == 0:
		return outer
	case outer&operandModifierAbs != 0:
		return outer
	case inner == operandModifierAbs:
		return inner | outer
	}
	// inner negates: abs(-x) and -abs(x) keep their forms, and -(-x) is x.
	return inner ^ outer
}

func negate(o operand) operand {
	if o.file == fileImmediate {
		o.imm = slices.Clone(o.imm)
		for i := range o.imm {
			o.imm[i] ^= 0x80000000
		}
		return o
	}
	o.modifier ^= operandModifierNeg
	return o
}

// propagateCopies makes instructions read the sources of movs instead of
// their destinations, when the sources still hold the copied values. The
// components that an operand reads may come from different movs of one
// register. Lowering copies function variables when it loads them, negates
// with mov, and copies the components of vectors that it builds.
func (l *lowerer) propagateCopies() bool {
	du := analyze(l.code, l.temps)
	s := parseStructure(l.code)
	changed := false
	for u := range l.code {
		in := &l.code[u]
		written := writtenMask(in)
		for i := range in.srcs {
			if in.srcs[i].file != fileTemp {
				continue
			}
			if next, ok := l.copiedOperand(du, s, u, i, written); ok {
				in.srcs[i] = next
				if next.file == fileImmediate {
					normalizeSources(in)
				}
				changed = true
			}
		}
	}
	return changed
}

// copiedOperand returns the operand that reads the sources of the movs that
// wrote what source i of instruction u reads.
func (l *lowerer) copiedOperand(du *defUse, s structure, u, i int, written uint8) (operand, bool) {
	in := &l.code[u]
	o := in.srcs[i]
	read := readMask(in, i, written)
	if read == 0 {
		return operand{}, false
	}
	var movs [4]*instr
	var first *operand
	for c := range uint8(4) {
		if read&(1<<c) == 0 {
			continue
		}
		j := du.singleDef(o.reg, 1<<c)
		if j < 0 || j >= u {
			return operand{}, false
		}
		mv := &l.code[j]
		from := &mv.srcs[0]
		if mv.op != opcMov || mv.control != 0 || mv.dsts[0].file != fileTemp || !dominates(l.code, j, u) {
			return operand{}, false
		}
		switch from.file {
		case fileImmediate:
			if from.modifier != 0 || isControl(in.op) || isSample(in.op) {
				return operand{}, false
			}
		case fileTemp, fileInput, fileConstantBuffer:
			if from.modifier != 0 && (!acceptsFloatModifiers(in.op, i) || isSample(in.op)) {
				return operand{}, false
			}
			// The mov may write a component that it reads, as in
			// mov r0.xy, r0.yx, which leaves a different value there.
			if from.file == fileTemp && (writes(mv, fileTemp, from.reg, 1<<lane(*from, int(c))) || !keepsValue(l.code, s, from.reg, 1<<lane(*from, int(c)), j, u)) {
				return operand{}, false
			}
		default:
			return operand{}, false
		}
		if first == nil {
			first = from
		}
		if from.file != first.file || from.file != fileImmediate && (from.reg != first.reg || from.row != first.row || from.modifier != first.modifier) {
			return operand{}, false
		}
		movs[c] = mv
	}
	// component returns the component, or the bits of the immediate, that
	// lane k reads.
	component := func(k int) (uint8, uint32) {
		c := lane(o, k)
		if read&(1<<c) == 0 {
			c = uint8(bits.TrailingZeros8(read))
		}
		from := movs[c].srcs[0]
		if from.file == fileImmediate {
			return 0, from.imm[min(int(c), len(from.imm)-1)]
		}
		return lane(from, int(c)), 0
	}
	if first.file == fileImmediate {
		imm := make([]uint32, 4)
		for k := range 4 {
			_, b := component(k)
			imm[k] = applyModifier(b, o.modifier, !acceptsFloatModifiers(in.op, i))
		}
		return operand{file: fileImmediate, imm: imm}, true
	}
	next := o
	next.file, next.reg, next.row = first.file, first.reg, first.row
	next.modifier = composeModifiers(o.modifier, first.modifier)
	for k := range 4 {
		next.swizzle[k], _ = component(k)
	}
	if o.select1 {
		next.swizzle = [4]uint8{next.swizzle[0], next.swizzle[0], next.swizzle[0], next.swizzle[0]}
	}
	return next, true
}

// retargetCopies makes the instructions that compute a value write it where a
// mov copies it, when the mov is the only reader of the value and nothing
// between them touches the destination.
func (l *lowerer) retargetCopies() bool {
	du := analyze(l.code, l.temps)
	dead := make([]bool, len(l.code))
	changed := false
	for j := range l.code {
		mv := &l.code[j]
		if mv.op != opcMov || mv.control&^opcSaturateBit != 0 || dead[j] {
			continue
		}
		from, dst := mv.srcs[0], mv.dsts[0]
		if from.file != fileTemp || from.modifier != 0 || dst.file != fileTemp && dst.file != fileOutput {
			continue
		}
		// part is a producer of some of the copied components.
		type part struct {
			at          int
			read, write uint8 // the components that it writes and that the mov writes
		}
		var parts []part
		ok := true
		for c := range 4 {
			if dst.mask&(1<<c) == 0 {
				continue
			}
			s := lane(from, c)
			p := du.singleDef(from.reg, 1<<s)
			i := slices.IndexFunc(parts, func(x part) bool { return x.at == p })
			switch {
			case p < 0 || p >= j || dead[p] || du.uses[4*from.reg+uint32(s)] != 1:
				ok = false
			case i < 0:
				parts = append(parts, part{at: p, read: 1 << s, write: 1 << c})
			default:
				// The producer computes a component that the mov copies
				// to several components in each of them.
				parts[i].read |= 1 << s
				parts[i].write |= 1 << c
			}
		}
		for _, x := range parts {
			ok = ok && l.retargetable(x.at, j, from.reg, x.read, dstOperand(dst.file, dst.reg, x.write), mv.control)
		}
		if !ok || len(parts) == 0 {
			continue
		}
		for _, x := range parts {
			producer := &l.code[x.at]
			pick := func(c int) uint8 { return lane(from, c) }
			switch {
			case isComponentWise(producer.op):
				for i := range producer.srcs {
					o := &producer.srcs[i]
					switch {
					case o.noComps || o.file == fileNull || o.select1:
					case o.file == fileImmediate:
						if len(o.imm) == 4 {
							imm := make([]uint32, 4)
							for c := range 4 {
								imm[c] = o.imm[pick(c)]
							}
							o.imm = imm
						}
					default:
						old := o.swizzle
						for c := range 4 {
							o.swizzle[c] = old[pick(c)]
						}
					}
				}
			case isSample(producer.op):
				old := producer.srcs[1].swizzle
				for c := range 4 {
					producer.srcs[1].swizzle[c] = old[pick(c)]
				}
			}
			for i, o := range producer.dsts {
				if o.file == fileTemp && o.reg == from.reg && o.mask == x.read {
					producer.dsts[i] = dstOperand(dst.file, dst.reg, x.write)
				}
			}
			producer.control |= mv.control
			normalizeSources(producer)
		}
		dead[j], changed = true, true
	}
	l.code = compact(l.code, dead)
	return changed
}

// retargetable reports whether instruction p, which writes components read of
// temporary reg for the mov at j, can write dst instead.
func (l *lowerer) retargetable(p, j int, reg uint32, read uint8, dst operand, control uint32) bool {
	producer := &l.code[p]
	if isControl(producer.op) || control != 0 && !acceptsSaturate(producer.op) {
		return false
	}
	// NOTE: The sources of sincos, imul, and udiv serve both destinations,
	// so the producer must write nothing but the copied components unless
	// its sources are scalars.
	index, others := -1, 0
	for i, o := range producer.dsts {
		switch {
		case o.file == fileNull:
		case o.file == fileTemp && o.reg == reg && o.mask == read:
			index = i
		default:
			others++
		}
	}
	if index < 0 || others > 0 && !scalarSources(producer) {
		return false
	}
	return l.untouched(dst, p, j)
}

// scalarSources reports whether every lane of each source of in reads the
// same value.
func scalarSources(in *instr) bool {
	for _, o := range in.srcs {
		switch {
		case o.noComps || o.file == fileNull || o.select1:
		case o.file == fileImmediate && len(o.imm) == 1:
		default:
			return false
		}
	}
	return true
}

// untouched reports whether no instruction between p and j branches, or
// reads or writes the components of dst.
func (l *lowerer) untouched(dst operand, p, j int) bool {
	for k := p + 1; k < j; k++ {
		in := &l.code[k]
		if isControl(in.op) || writes(in, dst.file, dst.reg, dst.mask) || reads(in, dst.file, dst.reg, dst.mask) {
			return false
		}
	}
	return true
}

// coalesceCopies gives the destination of a mov the temporary that the mov
// reads, when no instruction writes one of the two while the other holds a
// value that is read later. The mov then copies the temporary to itself and
// goes away. A function that returns a value that it computed before an early
// return copies it in each branch that returns, and those branches become
// empty, as in the code of fxc.
func (l *lowerer) coalesceCopies() bool {
	live := l.liveness()
	changed := false
	for j := range l.code {
		mv := &l.code[j]
		if mv.op != opcMov || mv.control != 0 {
			continue
		}
		d, from := mv.dsts[0], mv.srcs[0]
		if d.file != fileTemp || from.file != fileTemp || d.reg == from.reg || !copies(mv, from.reg, d.mask) {
			continue
		}
		keep, gone := from.reg, d.reg
		if !l.disjoint(live, keep, gone) {
			continue
		}
		for k := range l.code {
			in := &l.code[k]
			for i := range in.dsts {
				if o := &in.dsts[i]; o.file == fileTemp && o.reg == gone {
					o.reg = keep
				}
			}
			for i := range in.srcs {
				if o := &in.srcs[i]; o.file == fileTemp && o.reg == gone {
					o.reg = keep
				}
			}
			if live[k] != nil {
				live[k][keep] |= live[k][gone]
				live[k][gone] = 0
			}
		}
		if l.variables[gone] {
			l.variables[keep] = true
		}
		changed = true
	}
	if changed {
		l.removeSelfMoves()
	}
	return changed
}

// copies reports whether in is a mov that copies components mask of temporary
// reg to the same components of its destination.
func copies(in *instr, reg uint32, mask uint8) bool {
	if in.op != opcMov || in.control != 0 {
		return false
	}
	from := in.srcs[0]
	if from.file != fileTemp || from.reg != reg || from.modifier != 0 {
		return false
	}
	for c := range 4 {
		if mask&(1<<c) != 0 && lane(from, c) != uint8(c) {
			return false
		}
	}
	return true
}

// disjoint reports whether temporaries a and b can share their components:
// no instruction writes a component of one while the same component of the
// other is live, unless it copies that component from the other.
func (l *lowerer) disjoint(live [][]uint8, a, b uint32) bool {
	for k := range l.code {
		if live[k] == nil {
			continue
		}
		in := &l.code[k]
		for _, o := range in.dsts {
			if o.file != fileTemp || o.reg != a && o.reg != b {
				continue
			}
			other := a
			if o.reg == a {
				other = b
			}
			if m := o.mask & live[k][other]; m != 0 && !copies(in, other, m) {
				return false
			}
		}
	}
	return true
}

// fuseMultiplyAdd contracts a mul whose readers are all adds into mad
// instructions, as fxc does. The readers must follow the mul in the same
// straight-line code.
func (l *lowerer) fuseMultiplyAdd() bool {
	du := analyze(l.code, l.temps)
	dead := make([]bool, len(l.code))
	changed := false
	for p := range l.code {
		mul := &l.code[p]
		if mul.op != opcMul || mul.control != 0 || mul.dsts[0].file != fileTemp {
			continue
		}
		reg, mask := mul.dsts[0].reg, mul.dsts[0].mask
		if du.singleDef(reg, mask) != p {
			continue
		}
		type reader struct{ at, which int }
		var readers []reader
		var found [4]int32
		ok := true
		for j := p + 1; j < len(l.code) && !isControl(l.code[j].op) && ok; j++ {
			in := &l.code[j]
			written := writtenMask(in)
			for i, o := range in.srcs {
				read := readMask(in, i, written)
				if o.file != fileTemp || o.reg != reg || read == 0 {
					continue
				}
				if in.op != opcAdd || read&^mask != 0 || o.modifier&operandModifierAbs != 0 || len(readers) > 0 && readers[len(readers)-1].at == j || !l.operandsKept(mul, p, j) {
					ok = false
					break
				}
				readers = append(readers, reader{at: j, which: i})
				for c := range 4 {
					if read&(1<<c) != 0 {
						found[c]++
					}
				}
			}
		}
		for c := range uint32(4) {
			if mask&(1<<c) != 0 && found[c] != du.uses[4*reg+c] {
				ok = false
			}
		}
		if !ok || len(readers) == 0 {
			continue
		}
		for _, r := range readers {
			add := &l.code[r.at]
			t := add.srcs[r.which]
			factors := readThrough(mul.srcs, t)
			if t.modifier&operandModifierNeg != 0 {
				factors[0] = negate(factors[0])
			}
			*add = instr{op: opcMad, control: add.control, dsts: add.dsts, srcs: []operand{factors[0], factors[1], add.srcs[1-r.which]}}
			normalizeSources(add)
		}
		dead[p], changed = true, true
	}
	l.code = compact(l.code, dead)
	return changed
}

// combineImmediates applies op to two immediates in the components written,
// unless a modifier applies or a result is NaN, infinite, or denormal.
func combineImmediates(op opcode, a, b operand, written uint8) (operand, bool) {
	if a.modifier != 0 || b.modifier != 0 {
		return operand{}, false
	}
	lane := func(o operand, c int) uint32 {
		if len(o.imm) == 1 {
			return o.imm[0]
		}
		return o.imm[c]
	}
	var bits []uint32
	imm := make([]uint32, 4)
	for c := range 4 {
		if written&(1<<c) == 0 {
			continue
		}
		v, ok := evaluate(op, []uint32{lane(a, c), lane(b, c)})
		if !ok {
			return operand{}, false
		}
		imm[c] = v
		bits = append(bits, v)
	}
	if slices.Max(bits) == slices.Min(bits) {
		imm = bits[:1]
	}
	return operand{file: fileImmediate, imm: imm}, true
}

// collectLikeTerms adds the constant factors of two products that share their
// other factor, as fxc does: an add of x * c1 and x * c2, where c1 and c2 are
// immediates, multiplies x by c1 + c2 instead. A negated term subtracts its
// factor. The products stay for their other readers. Both must come before
// the add in the same straight-line code.
func (l *lowerer) collectLikeTerms() bool {
	du := analyze(l.code, l.temps)
	changed := false
	for j := range l.code {
		in := &l.code[j]
		if in.op != opcAdd || in.control&^opcSaturateBit != 0 {
			continue
		}
		written := writtenMask(in)
		var xs, cs [2]operand
		immFirst := false // the first product reads its immediate first
		ok := true
		for i, o := range in.srcs {
			read := readMask(in, i, written)
			if o.file != fileTemp || o.modifier&operandModifierAbs != 0 {
				ok = false
				break
			}
			p := du.singleDef(o.reg, read)
			if p < 0 || p >= j {
				ok = false
				break
			}
			mul := &l.code[p]
			ci := slices.IndexFunc(mul.srcs, func(o operand) bool { return o.file == fileImmediate })
			if mul.op != opcMul || mul.control != 0 || ci < 0 || mul.srcs[1-ci].file == fileImmediate || !l.operandsKept(mul, p, j) {
				ok = false
				break
			}
			factors := readThrough(mul.srcs, o)
			xs[i], cs[i] = factors[1-ci], factors[ci]
			if o.modifier&operandModifierNeg != 0 {
				cs[i] = negate(cs[i])
			}
			if i == 0 {
				immFirst = ci == 0
			}
		}
		if !ok || !sameLanes(xs[0], xs[1], written) {
			continue
		}
		sum, ok := combineImmediates(opcAdd, cs[0], cs[1], written)
		if !ok {
			continue
		}
		// Keep the order of the factors of the first product, so that the
		// result merges with instructions that the first product feeds.
		srcs := []operand{xs[0], sum}
		if immFirst {
			srcs = []operand{sum, xs[0]}
		}
		*in = instr{op: opcMul, control: in.control, dsts: in.dsts, srcs: srcs}
		normalizeSources(in)
		changed = true
	}
	return changed
}

// foldAddedConstants adds the constants of two adds in a row, as fxc does: an
// add of x + c1 and an immediate c2 adds c1 + c2 to x instead, or copies x
// when the sum is 0. The first add stays for its other readers. It must come
// before the second in the same straight-line code.
func (l *lowerer) foldAddedConstants() bool {
	du := analyze(l.code, l.temps)
	changed := false
	for j := range l.code {
		in := &l.code[j]
		if in.op != opcAdd || in.control&^opcSaturateBit != 0 {
			continue
		}
		ti := slices.IndexFunc(in.srcs, func(o operand) bool { return o.file == fileTemp })
		if ti < 0 || in.srcs[1-ti].file != fileImmediate {
			continue
		}
		written := writtenMask(in)
		o := in.srcs[ti]
		p := du.singleDef(o.reg, readMask(in, ti, written))
		if o.modifier&operandModifierAbs != 0 || p < 0 || p >= j {
			continue
		}
		first := &l.code[p]
		ci := slices.IndexFunc(first.srcs, func(o operand) bool { return o.file == fileImmediate })
		if first.op != opcAdd || first.control != 0 || ci < 0 || first.srcs[1-ci].file == fileImmediate || !l.operandsKept(first, p, j) {
			continue
		}
		terms := readThrough(first.srcs, o)
		x, c := terms[1-ci], terms[ci]
		if o.modifier&operandModifierNeg != 0 {
			x, c = negate(x), negate(c)
		}
		sum, ok := combineImmediates(opcAdd, c, in.srcs[1-ti], written)
		if !ok {
			continue
		}
		if len(sum.imm) == 1 && sum.imm[0] == 0 {
			*in = instr{op: opcMov, control: in.control, dsts: in.dsts, srcs: []operand{x}}
		} else {
			in.srcs[ti], in.srcs[1-ti] = x, sum
		}
		normalizeSources(in)
		changed = true
	}
	return changed
}

// sameLanes reports whether two register operands read the same values in the
// components written.
func sameLanes(a, b operand, written uint8) bool {
	if a.file != b.file || a.reg != b.reg || a.row != b.row || a.modifier != b.modifier || a.noComps || b.noComps {
		return false
	}
	for c := range 4 {
		if written&(1<<c) != 0 && lane(a, c) != lane(b, c) {
			return false
		}
	}
	return true
}

// readThrough returns the sources of a component-wise instruction as an
// instruction that reads its result through operand t reads them: lane c of
// each source reads what the lane that t selects for c read. It leaves out the
// modifier of t.
func readThrough(srcs []operand, t operand) []operand {
	pick := func(c int) uint8 {
		if t.select1 {
			return t.swizzle[0]
		}
		return t.swizzle[c]
	}
	out := slices.Clone(srcs)
	for i := range out {
		o := &out[i]
		switch {
		case o.select1:
		case o.file == fileImmediate:
			if len(o.imm) == 4 {
				imm := make([]uint32, 4)
				for c := range 4 {
					imm[c] = o.imm[pick(c)]
				}
				o.imm = imm
			}
		default:
			old := o.swizzle
			for c := range 4 {
				o.swizzle[c] = old[pick(c)]
			}
		}
	}
	return out
}

// reassociateConstants multiplies by the constant factor of a product last, as
// fxc does: a mul or mad that multiplies x * c by y, where c is an immediate,
// multiplies x * y by c instead, or x by the product of c and y when y is an
// immediate too. The products of one value with several constants then share
// x * y, and a constant that ends up next to an add joins a mad. Only
// straight-line code after the product may read it.
func (l *lowerer) reassociateConstants() bool {
	du := analyze(l.code, l.temps)
	// before holds the mul to insert before each rewritten reader.
	before := make(map[int]instr)
	dead := make([]bool, len(l.code))
	changed := false
	for p := range l.code {
		mul := &l.code[p]
		if _, rewritten := before[p]; rewritten || mul.op != opcMul || mul.control != 0 || mul.dsts[0].file != fileTemp {
			continue
		}
		ci := slices.IndexFunc(mul.srcs, func(o operand) bool { return o.file == fileImmediate })
		if ci < 0 || mul.srcs[1-ci].file == fileImmediate {
			continue
		}
		reg, mask := mul.dsts[0].reg, mul.dsts[0].mask
		if du.singleDef(reg, mask) != p {
			continue
		}
		type reader struct {
			at, which int
			folded    operand // the product of c and an immediate y
		}
		var readers []reader
		var found [4]int32
		ok := true
		for j := p + 1; j < len(l.code) && !isControl(l.code[j].op) && ok; j++ {
			in := &l.code[j]
			written := writtenMask(in)
			for i, o := range in.srcs {
				read := readMask(in, i, written)
				if o.file != fileTemp || o.reg != reg || read == 0 {
					continue
				}
				_, rewritten := before[j]
				product := in.op == opcMul || in.op == opcMad && i < 2
				if !product || read&^mask != 0 || o.modifier&operandModifierAbs != 0 ||
					len(readers) > 0 && readers[len(readers)-1].at == j ||
					rewritten || dead[j] || !l.operandsKept(mul, p, j) {
					ok = false
					break
				}
				r := reader{at: j, which: i}
				if y := in.srcs[1-i]; y.file == fileImmediate {
					c := readThrough(mul.srcs, o)[ci]
					if o.modifier&operandModifierNeg != 0 {
						c = negate(c)
					}
					if r.folded, ok = combineImmediates(opcMul, c, y, written); !ok {
						break
					}
				}
				readers = append(readers, r)
				for c := range 4 {
					if read&(1<<c) != 0 {
						found[c]++
					}
				}
			}
		}
		for c := range uint32(4) {
			if mask&(1<<c) != 0 && found[c] != du.uses[4*reg+c] {
				ok = false
			}
		}
		if !ok || len(readers) == 0 {
			continue
		}
		for _, r := range readers {
			in := &l.code[r.at]
			t := in.srcs[r.which]
			factors := readThrough(mul.srcs, t)
			x, c := factors[1-ci], factors[ci]
			if r.folded.file == fileImmediate {
				in.srcs[0], in.srcs[1] = x, r.folded
				normalizeSources(in)
				continue
			}
			if t.modifier&operandModifierNeg != 0 {
				c = negate(c)
			}
			v := l.newTemp()
			product := instr{op: opcMul, dsts: []operand{dstOperand(fileTemp, v, writtenMask(in))}, srcs: []operand{x, in.srcs[1-r.which]}}
			normalizeSources(&product)
			before[r.at] = product
			in.srcs[0] = operand{file: fileTemp, reg: v, swizzle: [4]uint8{0, 1, 2, 3}}
			in.srcs[1] = c
			normalizeSources(in)
		}
		dead[p], changed = true, true
	}
	if !changed {
		return false
	}
	code := make([]instr, 0, len(l.code)+len(before))
	for k, in := range l.code {
		if dead[k] {
			continue
		}
		if b, ok := before[k]; ok {
			code = append(code, b)
		}
		code = append(code, in)
	}
	l.code = code
	return true
}

// operandsKept reports whether the temporaries that instruction p reads hold
// the same values at instruction j: no instruction between them branches, and
// none from p on writes them. Instruction p itself may write a component that
// it reads, as in mul r0.xy, r0.yx, l(2).
func (l *lowerer) operandsKept(in *instr, p, j int) bool {
	written := writtenMask(in)
	for k := p; k < j; k++ {
		if isControl(l.code[k].op) {
			return false
		}
		for i, o := range in.srcs {
			if o.file == fileTemp && writes(&l.code[k], fileTemp, o.reg, readMask(in, i, written)) {
				return false
			}
		}
	}
	return true
}

// removeSelfMoves removes the movs that copy a temporary to itself, which
// coalescing and register allocation leave behind.
func (l *lowerer) removeSelfMoves() {
	dead := make([]bool, len(l.code))
	for k := range l.code {
		in := &l.code[k]
		d := in.dsts
		dead[k] = len(d) == 1 && d[0].file == fileTemp && copies(in, d[0].reg, d[0].mask)
	}
	l.code = compact(l.code, dead)
}

// mergeInstructions combines adjacent component-wise instructions that apply
// the same operation to different components of one register, when each
// source of one reads the same register as that of the other, or both read
// immediates.
func (l *lowerer) mergeInstructions() {
	out := l.code[:0]
	for _, in := range l.code {
		if n := len(out); n > 0 {
			if merged, ok := merge(&out[n-1], &in); ok {
				out[n-1] = merged
				continue
			}
		}
		out = append(out, in)
	}
	l.code = out
}

func merge(a, b *instr) (instr, bool) {
	if a.op != b.op || a.control != b.control || !isComponentWise(a.op) || len(a.dsts) != 1 || len(b.dsts) != 1 || len(a.srcs) != len(b.srcs) {
		return instr{}, false
	}
	da, db := a.dsts[0], b.dsts[0]
	if da.file != db.file || da.reg != db.reg || da.file == fileNull || da.mask&db.mask != 0 {
		return instr{}, false
	}
	// b must not read what a writes, which the merged instruction reads before
	// it writes.
	if reads(b, da.file, da.reg, da.mask) {
		return instr{}, false
	}
	srcs := make([]operand, len(a.srcs))
	for i := range a.srcs {
		x, y := a.srcs[i], b.srcs[i]
		switch {
		case x.file == fileImmediate && y.file == fileImmediate && x.modifier == 0 && y.modifier == 0:
			imm := make([]uint32, 4)
			for c := range 4 {
				switch {
				case da.mask&(1<<c) != 0:
					imm[c] = x.imm[min(c, len(x.imm)-1)]
				case db.mask&(1<<c) != 0:
					imm[c] = y.imm[min(c, len(y.imm)-1)]
				}
			}
			srcs[i] = operand{file: fileImmediate, imm: imm}
		case x.file == y.file && x.reg == y.reg && x.row == y.row && x.modifier == y.modifier && !x.noComps && !y.noComps &&
			x.file != fileImmediate && x.file != fileNull:
			o := x
			o.select1 = false
			for c := range 4 {
				switch {
				case da.mask&(1<<c) != 0:
					o.swizzle[c] = lane(x, c)
				case db.mask&(1<<c) != 0:
					o.swizzle[c] = lane(y, c)
				default:
					o.swizzle[c] = 0
				}
			}
			srcs[i] = o
		default:
			return instr{}, false
		}
	}
	m := instr{op: a.op, control: a.control, dsts: []operand{dstOperand(da.file, da.reg, da.mask|db.mask)}, srcs: srcs}
	normalizeSources(&m)
	return m, true
}

// lane returns the component that lane c of source o reads.
func lane(o operand, c int) uint8 {
	if o.select1 {
		return o.swizzle[0]
	}
	return o.swizzle[c]
}

// usage lists what the final code reads and writes, for the declarations and
// the signatures.
type usage struct {
	cbuffers map[uint32]uint32 // slot to the number of registers read
	textures map[uint32]bool
	samplers map[uint32]bool
	inputs   map[uint32]uint8 // input register to the components read
	outputs  map[uint32]uint8 // output register to the components written
}

func (l *lowerer) scanUsage() *usage {
	u := &usage{
		cbuffers: make(map[uint32]uint32),
		textures: make(map[uint32]bool),
		samplers: make(map[uint32]bool),
		inputs:   make(map[uint32]uint8),
		outputs:  make(map[uint32]uint8),
	}
	for k := range l.code {
		in := &l.code[k]
		for _, o := range in.dsts {
			if o.file == fileOutput {
				u.outputs[o.reg] |= o.mask
			}
		}
		written := writtenMask(in)
		for i, o := range in.srcs {
			switch o.file {
			case fileConstantBuffer:
				u.cbuffers[o.reg] = max(u.cbuffers[o.reg], o.row+1)
			case fileInput:
				u.inputs[o.reg] |= readMask(in, i, written)
			case fileResource:
				u.textures[o.reg] = true
			case fileSampler:
				u.samplers[o.reg] = true
			}
		}
	}
	return u
}
