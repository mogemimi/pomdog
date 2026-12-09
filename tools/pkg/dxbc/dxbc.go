// Copyright mogemimi. Distributed under the MIT license.

// Package dxbc compiles a subset of SPIR-V to Direct3D 11 shader bytecode
// (DXBC) for Shader Model 4.0.
package dxbc

import (
	"encoding/binary"
	"fmt"
	"maps"
	"slices"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
	"github.com/mogemimi/pomdog/tools/pkg/spvparse"
)

// Compile translates the single vertex or fragment entry point of a SPIR-V
// module to a vs_4_0 or ps_4_0 shader in a DXBC container. It accepts the
// SPIR-V that Pomdog's shader recipes produce, and its input and output
// signatures match those that spirv-cross and fxc produce for the same module.
// See tools/cmd/spirv-to-dxbc/README.md for the supported subset.
func Compile(data []byte) ([]byte, error) {
	m, err := spirv.Parse(data)
	if err != nil {
		return nil, err
	}
	sig, err := buildSignatures(m)
	if err != nil {
		return nil, err
	}
	l := newLowerer(m, sig)
	if err := l.bindInterface(); err != nil {
		return nil, err
	}
	if err := l.lowerFunction(); err != nil {
		return nil, err
	}
	l.optimize()
	l.vectorize()
	temps := l.allocateRegisters()
	l.removeSelfMoves()
	l.mergeInstructions()
	u := l.scanUsage()
	for _, e := range sig.inputs {
		e.rwMask = u.inputs[e.register] & e.mask()
	}
	for _, e := range sig.outputs {
		e.rwMask = 0xf &^ (u.outputs[e.register] & e.mask())
	}
	shader, err := l.encodeProgram(temps, u)
	if err != nil {
		return nil, err
	}
	return encodeContainer([]chunk{
		{"ISGN", encodeSignature(sig.inputs)},
		{"OSGN", encodeSignature(sig.outputs)},
		{"SHDR", shader},
	}), nil
}

func (l *lowerer) encodeProgram(temps uint32, u *usage) ([]byte, error) {
	var version uint32 = 0x40 // ps_4_0
	vertex := l.m.Stage == spvparse.ExecutionModelVertex
	if vertex {
		version |= 1 << 16
	}
	tokens := []uint32{version, 0}
	for _, slot := range slices.Sorted(maps.Keys(u.cbuffers)) {
		size := u.cbuffers[slot]
		if size > 4096 {
			return nil, fmt.Errorf("constant buffer %d exceeds 4096 registers", slot)
		}
		o := operand{file: fileConstantBuffer, reg: slot, row: size, swizzle: [4]uint8{0, 1, 2, 3}}
		tokens = encodeInstr(tokens, instr{op: opcDclConstantBuffer, srcs: []operand{o}})
	}
	for _, slot := range slices.Sorted(maps.Keys(u.samplers)) {
		o := operand{file: fileSampler, reg: slot, noComps: true}
		tokens = encodeInstr(tokens, instr{op: opcDclSampler, dsts: []operand{o}})
	}
	for _, slot := range slices.Sorted(maps.Keys(u.textures)) {
		o := operand{file: fileResource, reg: slot, noComps: true}
		start := len(tokens)
		tokens = encodeInstr(tokens, instr{op: opcDclResource, control: resourceDimensionTexture2D << 11, dsts: []operand{o}})
		tokens = append(tokens, resourceReturnTypeFloat*0x1111)
		tokens[start] += 1 << 24
	}
	for _, e := range l.sig.inputs {
		used := e.rwMask
		if used == 0 {
			continue
		}
		o := dstOperand(fileInput, e.register, used)
		var in instr
		switch {
		case vertex && e.sysValue == nameUndefined:
			in = instr{op: opcDclInput, dsts: []operand{o}}
		case vertex:
			in = instr{op: opcDclInputSgv, dsts: []operand{o}}
		case e.sysValue == nameUndefined:
			in = instr{op: opcDclInputPs, control: e.interp << 11, dsts: []operand{o}}
		case e.sysValue == namePosition:
			in = instr{op: opcDclInputPsSiv, control: e.interp << 11, dsts: []operand{o}}
		default:
			in = instr{op: opcDclInputPsSgv, control: e.interp << 11, dsts: []operand{o}}
		}
		start := len(tokens)
		tokens = encodeInstr(tokens, in)
		if e.sysValue != nameUndefined {
			tokens = append(tokens, e.dclName)
			tokens[start] += 1 << 24
		}
	}
	for _, e := range l.sig.outputs {
		o := dstOperand(fileOutput, e.register, e.mask())
		if e.sysValue == namePosition {
			start := len(tokens)
			tokens = encodeInstr(tokens, instr{op: opcDclOutputSiv, dsts: []operand{o}})
			tokens = append(tokens, e.dclName)
			tokens[start] += 1 << 24
			continue
		}
		tokens = encodeInstr(tokens, instr{op: opcDclOutput, dsts: []operand{o}})
	}
	if temps > 0 {
		tokens = append(tokens, uint32(opcDclTemps)|2<<24, temps)
	}
	for _, in := range l.code {
		tokens = encodeInstr(tokens, in)
	}
	tokens[1] = uint32(len(tokens))
	data := make([]byte, 0, 4*len(tokens))
	for _, t := range tokens {
		data = binary.LittleEndian.AppendUint32(data, t)
	}
	return data, nil
}

type chunk struct {
	fourCC string
	data   []byte
}

func encodeContainer(chunks []chunk) []byte {
	le := binary.LittleEndian
	headerSize := 32 + 4*len(chunks)
	size := headerSize
	for _, c := range chunks {
		size += 8 + len(c.data)
	}
	data := make([]byte, 0, size)
	data = append(data, "DXBC"...)
	data = append(data, make([]byte, 16)...)
	data = le.AppendUint32(data, 1)
	data = le.AppendUint32(data, uint32(size))
	data = le.AppendUint32(data, uint32(len(chunks)))
	offset := headerSize
	for _, c := range chunks {
		data = le.AppendUint32(data, uint32(offset))
		offset += 8 + len(c.data)
	}
	for _, c := range chunks {
		data = append(data, c.fourCC...)
		data = le.AppendUint32(data, uint32(len(c.data)))
		data = append(data, c.data...)
	}
	sum := computeChecksum(data)
	for i, s := range sum {
		le.PutUint32(data[4+4*i:], s)
	}
	return data
}
