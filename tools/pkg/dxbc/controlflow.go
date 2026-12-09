// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import (
	"fmt"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
)

type constructKind int

const (
	kindSelection constructKind = iota
	kindLoop
	kindBreakable // a switch with only a default target, emitted as a loop that runs once
)

type construct struct {
	kind   constructKind
	merge  uint32
	cont   uint32 // continue target of a loop
	header uint32
}

type exitKind int

const (
	exitInline exitKind = iota
	exitFallthrough
	exitBreak
	exitContinue
)

// lowerFunction emits the entry function as structured Shader Model 4 code.
// It follows the SPIR-V structured control flow: selections become if/else,
// loops become loop/endloop with the continue construct emitted at the end
// of the body and before every continue, and a switch with only a default
// target becomes a loop that runs once so that branches to its merge become
// breaks.
func (l *lowerer) lowerFunction() error {
	if _, err := l.emitRegion(l.m.Blocks[0].ID, 0); err != nil {
		return err
	}
	if n := len(l.code); n == 0 || l.code[n-1].op != opcRet {
		l.emit(instr{op: opcRet})
	}
	return nil
}

// emitRegion emits blocks from id until control reaches stop, which the
// enclosing construct emits. It reports whether control reaches stop.
func (l *lowerer) emitRegion(id, stop uint32) (bool, error) {
	for id != stop {
		if id == 0 {
			return false, nil
		}
		b := l.m.Block(id)
		if b == nil {
			return false, fmt.Errorf("branch to undefined block %d", id)
		}
		if l.emitted[id]++; l.emitted[id] > 1 {
			return false, fmt.Errorf("block %d is reached on more than one structured path", id)
		}
		next, err := l.emitBlock(b, stop)
		if err != nil {
			return false, err
		}
		id = next
	}
	return true, nil
}

func (l *lowerer) emitBlock(b *spirv.Block, stop uint32) (uint32, error) {
	if b.Merge != nil && b.Merge.Op == spirv.OpLoopMerge {
		return l.emitLoop(b)
	}
	if err := l.lowerBody(b); err != nil {
		return 0, err
	}
	if b.Merge != nil {
		if b.Term.Op == spirv.OpSwitch {
			return l.emitSwitch(b)
		}
		return l.emitSelection(b)
	}
	return l.emitTerminator(b.Term, stop)
}

func (l *lowerer) condition(i spirv.Instruction, id uint32) (comp, error) {
	v, err := l.values2(i, id)
	if err != nil {
		return comp{}, err
	}
	if len(v[0].comps) != 1 {
		return comp{}, i.Errorf("expected a scalar condition")
	}
	return v[0].comps[0], nil
}

func (l *lowerer) emitTest(op opcode, nonZero bool, c comp) {
	if x, ok := l.negated[c]; ok {
		c, nonZero = x, !nonZero
	}
	var control uint32
	if nonZero {
		control = opcTestNonZeroBit
	}
	l.emit(instr{op: op, control: control, srcs: []operand{l.source(src([]comp{c}), []uint8{0})}})
}

func (l *lowerer) emitTerminator(term spirv.Instruction, stop uint32) (uint32, error) {
	a := term.Args
	switch term.Op {
	case spirv.OpReturn:
		l.emit(instr{op: opcRet})
		return 0, nil
	case spirv.OpKill, spirv.OpTerminateInvocation:
		l.emit(instr{op: opcDiscard, control: opcTestNonZeroBit, srcs: []operand{{file: fileImmediate, imm: []uint32{0xffffffff}}}})
		l.emit(instr{op: opcRet})
		return 0, nil
	case spirv.OpUnreachable:
		return 0, nil
	case spirv.OpBranch:
		return l.jump(term, a[0], stop)
	case spirv.OpBranchConditional:
		if len(a) < 3 {
			break
		}
		c, err := l.condition(term, a[0])
		if err != nil {
			return 0, err
		}
		kt, err := l.classify(term, a[1], stop)
		if err != nil {
			return 0, err
		}
		kf, err := l.classify(term, a[2], stop)
		if err != nil {
			return 0, err
		}
		if c.file == fileImmediate {
			if c.imm != 0 {
				return l.jump(term, a[1], stop)
			}
			return l.jump(term, a[2], stop)
		}
		// Without a merge instruction, one target must leave the construct.
		switch {
		case kt != exitInline && kt != exitFallthrough:
			if err := l.emitConditionalExit(term, c, true, kt); err != nil {
				return 0, err
			}
			return l.jump(term, a[2], stop)
		case kf != exitInline && kf != exitFallthrough:
			if err := l.emitConditionalExit(term, c, false, kf); err != nil {
				return 0, err
			}
			return l.jump(term, a[1], stop)
		case kt == exitFallthrough && kf == exitFallthrough:
			return stop, nil
		}
		return 0, term.Errorf("conditional branch without a merge instruction")
	}
	return 0, term.Errorf("unsupported terminator")
}

// jump continues at target, emitting a break or continue when target leaves
// the current construct.
func (l *lowerer) jump(i spirv.Instruction, target, stop uint32) (uint32, error) {
	k, err := l.classify(i, target, stop)
	if err != nil {
		return 0, err
	}
	switch k {
	case exitInline:
		return target, nil
	case exitFallthrough:
		return stop, nil
	}
	return 0, l.emitExit(i, k)
}

func (l *lowerer) emitConditionalExit(i spirv.Instruction, c comp, nonZero bool, k exitKind) error {
	if k == exitBreak {
		l.emitTest(opcBreakc, nonZero, c)
		return nil
	}
	parent := l.region
	l.region = &region{parent: parent}
	defer func() { l.region = parent }()
	l.emitTest(opcIf, nonZero, c)
	if err := l.emitExit(i, k); err != nil {
		return err
	}
	l.emit(instr{op: opcEndif})
	return nil
}

func (l *lowerer) emitExit(i spirv.Instruction, k exitKind) error {
	switch k {
	case exitBreak:
		l.emit(instr{op: opcBreak})
	case exitContinue:
		return l.emitContinue(l.innermostLoop(), false)
	}
	return nil
}

func (l *lowerer) innermostLoop() *construct {
	for k := len(l.constructs) - 1; k >= 0; k-- {
		if l.constructs[k].kind == kindLoop {
			return l.constructs[k]
		}
	}
	return nil
}

// classify reports how a branch to target leaves the current construct.
func (l *lowerer) classify(i spirv.Instruction, target, stop uint32) (exitKind, error) {
	if target == stop {
		return exitFallthrough, nil
	}
	breakable := false // an inner loop or breakable switch encloses the branch
	for k := len(l.constructs) - 1; k >= 0; k-- {
		c := l.constructs[k]
		switch {
		case c.kind == kindSelection && target == c.merge:
			return 0, i.Errorf("branch to the merge block of an enclosing selection is not supported")
		case c.kind != kindSelection && target == c.merge:
			if breakable {
				return 0, i.Errorf("breaking out of nested loops is not supported")
			}
			return exitBreak, nil
		case c.kind == kindLoop && target == c.cont:
			if breakable {
				return 0, i.Errorf("continuing an outer loop is not supported")
			}
			return exitContinue, nil
		case c.kind == kindLoop && target == c.header:
			return 0, i.Errorf("back edge outside the continue construct")
		}
		if c.kind != kindSelection {
			breakable = true
		}
	}
	return exitInline, nil
}

func (l *lowerer) enter(c *construct) func() {
	l.constructs = append(l.constructs, c)
	parent := l.region
	l.region = &region{parent: parent, loop: c.kind == kindLoop}
	return func() {
		l.constructs = l.constructs[:len(l.constructs)-1]
		l.region = parent
	}
}

// emitArm emits the code that a branch to target runs before reaching merge.
func (l *lowerer) emitArm(i spirv.Instruction, target, merge uint32) error {
	parent := l.region
	l.region = &region{parent: parent}
	defer func() { l.region = parent }()
	k, err := l.classify(i, target, merge)
	if err != nil {
		return err
	}
	if k != exitInline {
		return l.emitExit(i, k)
	}
	_, err = l.emitRegion(target, merge)
	return err
}

func (l *lowerer) emitSelection(b *spirv.Block) (uint32, error) {
	merge := b.Merge.Args[0]
	leave := l.enter(&construct{kind: kindSelection, merge: merge})
	defer leave()
	term := b.Term
	a := term.Args
	switch term.Op {
	case spirv.OpBranch:
		return merge, l.emitArm(term, a[0], merge)
	case spirv.OpBranchConditional:
		if len(a) < 3 {
			break
		}
		c, err := l.condition(term, a[0])
		if err != nil {
			return 0, err
		}
		t, f := a[1], a[2]
		switch {
		case c.file == fileImmediate && c.imm != 0:
			return merge, l.emitArm(term, t, merge)
		case c.file == fileImmediate:
			return merge, l.emitArm(term, f, merge)
		case t == merge && f == merge:
			return merge, nil
		case t == merge:
			l.emitTest(opcIf, false, c)
			err = l.emitArm(term, f, merge)
		case f == merge:
			l.emitTest(opcIf, true, c)
			err = l.emitArm(term, t, merge)
		default:
			l.emitTest(opcIf, true, c)
			if err = l.emitArm(term, t, merge); err != nil {
				return 0, err
			}
			l.emit(instr{op: opcElse})
			err = l.emitArm(term, f, merge)
		}
		l.emit(instr{op: opcEndif})
		return merge, err
	}
	return 0, term.Errorf("unsupported selection terminator")
}

func (l *lowerer) emitSwitch(b *spirv.Block) (uint32, error) {
	merge := b.Merge.Args[0]
	a := b.Term.Args
	if len(a) != 2 {
		return 0, b.Term.Errorf("switch statements with cases are not supported")
	}
	leave := l.enter(&construct{kind: kindBreakable, merge: merge})
	defer leave()
	l.emit(instr{op: opcLoop})
	if err := l.emitArm(b.Term, a[1], merge); err != nil {
		return 0, err
	}
	l.emit(instr{op: opcBreak})
	l.emit(instr{op: opcEndloop})
	return merge, nil
}

func (l *lowerer) emitLoop(b *spirv.Block) (uint32, error) {
	merge, cont := b.Merge.Args[0], b.Merge.Args[1]
	c := &construct{kind: kindLoop, merge: merge, cont: cont, header: b.ID}
	leave := l.enter(c)
	defer leave()
	l.emit(instr{op: opcLoop})
	if err := l.lowerBody(b); err != nil {
		return 0, err
	}
	term := b.Term
	a := term.Args
	var body uint32
	switch term.Op {
	case spirv.OpBranch:
		body = a[0]
	case spirv.OpBranchConditional:
		cond, err := l.condition(term, a[0])
		if err != nil {
			return 0, err
		}
		switch {
		case a[1] == merge:
			l.emitBreakIf(cond, true)
			body = a[2]
		case a[2] == merge:
			l.emitBreakIf(cond, false)
			body = a[1]
		default:
			return 0, term.Errorf("loop header branches must exit the loop")
		}
	default:
		return 0, term.Errorf("unsupported loop header terminator")
	}
	reached := true
	if cont == b.ID {
		if body != b.ID {
			return 0, term.Errorf("unsupported loop whose header is its continue target")
		}
	} else {
		var err error
		if reached, err = l.emitRegion(body, cont); err != nil {
			return 0, err
		}
		if reached {
			if err := l.emitContinue(c, true); err != nil {
				return 0, err
			}
		}
	}
	l.emit(instr{op: opcEndloop})
	return merge, nil
}

// emitBreakIf breaks out of the loop when cond is nonzero, or when it is
// zero if nonZero is false.
func (l *lowerer) emitBreakIf(cond comp, nonZero bool) {
	if cond.file == fileImmediate {
		if (cond.imm != 0) == nonZero {
			l.emit(instr{op: opcBreak})
		}
		return
	}
	l.emitTest(opcBreakc, nonZero, cond)
}

// emitContinue emits the continue construct of c. At the end of the loop
// body, natural is true and the back edge falls through to endloop.
func (l *lowerer) emitContinue(c *construct, natural bool) error {
	id := c.cont
	for steps := 0; ; steps++ {
		b := l.m.Block(id)
		if b == nil || steps > len(l.m.Blocks) {
			return fmt.Errorf("invalid continue construct of loop %d", c.header)
		}
		if b.Merge != nil {
			return b.Merge.Errorf("structured control flow in a continue construct is not supported")
		}
		l.continueIDs[id] = true
		if err := l.lowerBody(b); err != nil {
			return err
		}
		term := b.Term
		a := term.Args
		switch {
		case term.Op == spirv.OpBranch && a[0] == c.header:
		case term.Op == spirv.OpBranch && a[0] == c.merge:
			l.emit(instr{op: opcBreak})
			return nil
		case term.Op == spirv.OpBranch:
			id = a[0]
			continue
		case term.Op == spirv.OpBranchConditional && len(a) >= 3 && a[1] == c.header && a[2] == c.merge:
			cond, err := l.condition(term, a[0])
			if err != nil {
				return err
			}
			l.emitBreakIf(cond, false)
		case term.Op == spirv.OpBranchConditional && len(a) >= 3 && a[1] == c.merge && a[2] == c.header:
			cond, err := l.condition(term, a[0])
			if err != nil {
				return err
			}
			l.emitBreakIf(cond, true)
		default:
			return term.Errorf("unsupported continue construct terminator")
		}
		if !natural {
			l.emit(instr{op: opcContinue})
		}
		return nil
	}
}
