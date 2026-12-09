// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import "fmt"

// Opcodes of the Shader Model 4 token format (D3D12TokenizedProgramFormat.hpp
// in DirectX-Headers).
type opcode uint32

const (
	opcAdd                         opcode = 0
	opcAnd                         opcode = 1
	opcBreak                       opcode = 2
	opcBreakc                      opcode = 3
	opcContinue                    opcode = 7
	opcContinuec                   opcode = 8
	opcDerivRtx                    opcode = 11
	opcDerivRty                    opcode = 12
	opcDiscard                     opcode = 13
	opcDiv                         opcode = 14
	opcDp2                         opcode = 15
	opcDp3                         opcode = 16
	opcDp4                         opcode = 17
	opcElse                        opcode = 18
	opcEndif                       opcode = 21
	opcEndloop                     opcode = 22
	opcEq                          opcode = 24
	opcExp                         opcode = 25
	opcFrc                         opcode = 26
	opcFtoi                        opcode = 27
	opcFtou                        opcode = 28
	opcGe                          opcode = 29
	opcIadd                        opcode = 30
	opcIf                          opcode = 31
	opcIeq                         opcode = 32
	opcIge                         opcode = 33
	opcIlt                         opcode = 34
	opcImax                        opcode = 36
	opcImin                        opcode = 37
	opcImul                        opcode = 38
	opcIne                         opcode = 39
	opcIneg                        opcode = 40
	opcIshl                        opcode = 41
	opcIshr                        opcode = 42
	opcItof                        opcode = 43
	opcLog                         opcode = 47
	opcLoop                        opcode = 48
	opcLt                          opcode = 49
	opcMad                         opcode = 50
	opcMin                         opcode = 51
	opcMax                         opcode = 52
	opcMov                         opcode = 54
	opcMovc                        opcode = 55
	opcMul                         opcode = 56
	opcNe                          opcode = 57
	opcNot                         opcode = 59
	opcOr                          opcode = 60
	opcRet                         opcode = 62
	opcRoundNe                     opcode = 64
	opcRoundNi                     opcode = 65
	opcRoundPi                     opcode = 66
	opcRoundZ                      opcode = 67
	opcRsq                         opcode = 68
	opcSample                      opcode = 69
	opcSampleL                     opcode = 72
	opcSampleD                     opcode = 73
	opcSampleB                     opcode = 74
	opcSqrt                        opcode = 75
	opcSincos                      opcode = 77
	opcUdiv                        opcode = 78
	opcUlt                         opcode = 79
	opcUge                         opcode = 80
	opcUmax                        opcode = 83
	opcUmin                        opcode = 84
	opcUshr                        opcode = 85
	opcUtof                        opcode = 86
	opcXor                         opcode = 87
	opcDclResource                 opcode = 88
	opcDclConstantBuffer           opcode = 89
	opcDclSampler                  opcode = 90
	opcDclInput                    opcode = 95
	opcDclInputSgv                 opcode = 96
	opcDclInputPs                  opcode = 98
	opcDclInputPsSgv               opcode = 99
	opcDclInputPsSiv               opcode = 100
	opcDclOutput                   opcode = 101
	opcDclOutputSiv                opcode = 103
	opcDclTemps                    opcode = 104
	opcSaturateBit                        = 1 << 13
	opcTestNonZeroBit                     = 1 << 18
	opcExtendedBit                        = 1 << 31
	extendedOpcodeSampleControls          = 1
	operandExtendedBit                    = 1 << 31
	operandModifierNeg                    = 1
	operandModifierAbs                    = 2
	resourceDimensionTexture2D            = 3
	resourceReturnTypeFloat               = 5
	interpolationConstant                 = 1
	interpolationLinear                   = 2
	interpolationLinearCentroid           = 3
	interpolationNoPerspective            = 4
	interpolationNoPerspectiveCent        = 5
)

// System value names of the Shader Model 4 token format.
const (
	nameUndefined   = 0
	namePosition    = 1
	nameVertexID    = 6
	nameInstanceID  = 8
	nameIsFrontFace = 9
)

// Register files. fileTemp operands refer to virtual registers until register
// allocation replaces them with physical temporaries.
type regFile uint8

const (
	fileTemp           regFile = 0
	fileInput          regFile = 1
	fileOutput         regFile = 2
	fileImmediate      regFile = 4
	fileSampler        regFile = 6
	fileResource       regFile = 7
	fileConstantBuffer regFile = 8
	fileNull           regFile = 13
)

// comp locates one 32-bit component of a value.
type comp struct {
	file regFile
	reg  uint32 // virtual temporary, input or output register, or constant buffer slot
	row  uint32 // register within a constant buffer
	c    uint8  // component within the register
	imm  uint32 // bits of an immediate
}

func immediate(bits uint32) comp {
	return comp{file: fileImmediate, imm: bits}
}

func (c comp) sameRegister(o comp) bool {
	return c.file == o.file && c.reg == o.reg && c.row == o.row
}

type operand struct {
	file     regFile
	reg, row uint32
	mask     uint8    // destination write mask
	swizzle  [4]uint8 // source swizzle
	imm      []uint32 // one or four immediate values
	modifier uint32
	noComps  bool // resource, sampler and null operands without a component selection
	select1  bool // select swizzle[0] as a scalar, as fxc encodes scalar sources
}

type instr struct {
	op      opcode
	control uint32 // opcode-specific controls, already shifted
	dsts    []operand
	srcs    []operand
	offsets *[3]int8 // immediate texel offsets of a sample instruction
}

func dstOperand(file regFile, reg uint32, mask uint8) operand {
	return operand{file: file, reg: reg, mask: mask}
}

func nullOperand() operand {
	return operand{file: fileNull, noComps: true}
}

func encodeOperand(tokens []uint32, o operand, dst bool) []uint32 {
	var token uint32
	switch {
	case o.noComps:
		token = 0 // zero components
	case o.file == fileImmediate && len(o.imm) == 1:
		token = 1 // one component
	case o.file == fileImmediate:
		token = 2 // four components without a selection
	case dst:
		token = 2 | 0<<2 | uint32(o.mask)<<4 // four components, mask mode
	case o.select1:
		token = 2 | 2<<2 | uint32(o.swizzle[0])<<4
	default:
		token = 2 | 1<<2
		for i, s := range o.swizzle {
			token |= uint32(s) << (4 + 2*i)
		}
	}
	token |= uint32(o.file) << 12
	var indices []uint32
	switch o.file {
	case fileImmediate, fileNull:
	case fileConstantBuffer:
		indices = []uint32{o.reg, o.row}
	default:
		indices = []uint32{o.reg}
	}
	token |= uint32(len(indices)) << 20
	if o.modifier != 0 {
		token |= operandExtendedBit
	}
	tokens = append(tokens, token)
	if o.modifier != 0 {
		tokens = append(tokens, 1|o.modifier<<6)
	}
	tokens = append(tokens, indices...)
	return append(tokens, o.imm...)
}

func encodeInstr(tokens []uint32, in instr) []uint32 {
	start := len(tokens)
	tokens = append(tokens, uint32(in.op)|in.control)
	if in.offsets != nil {
		tokens[start] |= opcExtendedBit
		ext := uint32(extendedOpcodeSampleControls)
		for i, v := range in.offsets {
			ext |= uint32(v&0xf) << (9 + 4*i)
		}
		tokens = append(tokens, ext)
	}
	for _, o := range in.dsts {
		tokens = encodeOperand(tokens, o, true)
	}
	for _, o := range in.srcs {
		tokens = encodeOperand(tokens, o, false)
	}
	tokens[start] |= uint32(len(tokens)-start) << 24
	return tokens
}

func maskString(mask uint8) string {
	s := ""
	for i := range 4 {
		if mask&(1<<i) != 0 {
			s += string("xyzw"[i])
		}
	}
	return s
}

func (o operand) String() string {
	return fmt.Sprintf("{file %d reg %d row %d mask %s swizzle %v imm %v}", o.file, o.reg, o.row, maskString(o.mask), o.swizzle, o.imm)
}
