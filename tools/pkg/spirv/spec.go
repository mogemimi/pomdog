// Copyright mogemimi. Distributed under the MIT license.

package spirv

// MagicNumber is the first word of a SPIR-V module.
const MagicNumber = 0x07230203

// Opcodes from SPIRV-Headers.
const (
	OpNop                    = 0
	OpUndef                  = 1
	OpSourceContinued        = 2
	OpSource                 = 3
	OpSourceExtension        = 4
	OpName                   = 5
	OpMemberName             = 6
	OpString                 = 7
	OpLine                   = 8
	OpExtInstImport          = 11
	OpExtInst                = 12
	OpMemoryModel            = 14
	OpEntryPoint             = 15
	OpExecutionMode          = 16
	OpCapability             = 17
	OpTypeVoid               = 19
	OpTypeBool               = 20
	OpTypeInt                = 21
	OpTypeFloat              = 22
	OpTypeVector             = 23
	OpTypeMatrix             = 24
	OpTypeImage              = 25
	OpTypeSampledImage       = 27
	OpTypeArray              = 28
	OpTypeStruct             = 30
	OpTypePointer            = 32
	OpTypeFunction           = 33
	OpConstantTrue           = 41
	OpConstantFalse          = 42
	OpConstant               = 43
	OpConstantComposite      = 44
	OpConstantNull           = 46
	OpFunction               = 54
	OpFunctionEnd            = 56
	OpVariable               = 59
	OpLoad                   = 61
	OpStore                  = 62
	OpAccessChain            = 65
	OpInBoundsAccessChain    = 66
	OpDecorate               = 71
	OpMemberDecorate         = 72
	OpVectorExtractDynamic   = 77
	OpVectorInsertDynamic    = 78
	OpVectorShuffle          = 79
	OpCompositeConstruct     = 80
	OpCompositeExtract       = 81
	OpCompositeInsert        = 82
	OpCopyObject             = 83
	OpTranspose              = 84
	OpImageSampleImplicitLod = 87
	OpImageSampleExplicitLod = 88
	OpConvertFToU            = 109
	OpConvertFToS            = 110
	OpConvertSToF            = 111
	OpConvertUToF            = 112
	OpBitcast                = 124
	OpSNegate                = 126
	OpFNegate                = 127
	OpIAdd                   = 128
	OpFAdd                   = 129
	OpISub                   = 130
	OpFSub                   = 131
	OpIMul                   = 132
	OpFMul                   = 133
	OpUDiv                   = 134
	OpSDiv                   = 135
	OpFDiv                   = 136
	OpUMod                   = 137
	OpSRem                   = 138
	OpVectorTimesScalar      = 142
	OpMatrixTimesScalar      = 143
	OpVectorTimesMatrix      = 144
	OpMatrixTimesVector      = 145
	OpMatrixTimesMatrix      = 146
	OpDot                    = 148
	OpAny                    = 154
	OpAll                    = 155
	OpIsNan                  = 156
	OpIsInf                  = 157
	OpLogicalEqual           = 164
	OpLogicalNotEqual        = 165
	OpLogicalOr              = 166
	OpLogicalAnd             = 167
	OpLogicalNot             = 168
	OpSelect                 = 169
	OpIEqual                 = 170
	OpINotEqual              = 171
	OpUGreaterThan           = 172
	OpSGreaterThan           = 173
	OpUGreaterThanEqual      = 174
	OpSGreaterThanEqual      = 175
	OpULessThan              = 176
	OpSLessThan              = 177
	OpULessThanEqual         = 178
	OpSLessThanEqual         = 179
	OpFOrdEqual              = 180
	OpFUnordEqual            = 181
	OpFOrdNotEqual           = 182
	OpFUnordNotEqual         = 183
	OpFOrdLessThan           = 184
	OpFUnordLessThan         = 185
	OpFOrdGreaterThan        = 186
	OpFUnordGreaterThan      = 187
	OpFOrdLessThanEqual      = 188
	OpFUnordLessThanEqual    = 189
	OpFOrdGreaterThanEqual   = 190
	OpFUnordGreaterThanEqual = 191
	OpShiftRightLogical      = 194
	OpShiftRightArithmetic   = 195
	OpShiftLeftLogical       = 196
	OpBitwiseOr              = 197
	OpBitwiseXor             = 198
	OpBitwiseAnd             = 199
	OpNot                    = 200
	OpDPdx                   = 207
	OpDPdy                   = 208
	OpFwidth                 = 209
	OpPhi                    = 245
	OpLoopMerge              = 246
	OpSelectionMerge         = 247
	OpLabel                  = 248
	OpBranch                 = 249
	OpBranchConditional      = 250
	OpSwitch                 = 251
	OpKill                   = 252
	OpReturn                 = 253
	OpUnreachable            = 255
	OpNoLine                 = 317
	OpModuleProcessed        = 330
	OpTerminateInvocation    = 4416
)

// Decorations from SPIRV-Headers.
const (
	DecorationRelaxedPrecision = 0
	DecorationBlock            = 2
	DecorationRowMajor         = 4
	DecorationColMajor         = 5
	DecorationArrayStride      = 6
	DecorationMatrixStride     = 7
	DecorationBuiltIn          = 11
	DecorationNoPerspective    = 13
	DecorationFlat             = 14
	DecorationCentroid         = 16
	DecorationSample           = 17
	DecorationLocation         = 30
	DecorationBinding          = 33
	DecorationDescriptorSet    = 34
	DecorationOffset           = 35
)

// Built-in variables from SPIRV-Headers.
const (
	BuiltInPosition      = 0
	BuiltInFragCoord     = 15
	BuiltInFrontFacing   = 17
	BuiltInVertexIndex   = 42
	BuiltInInstanceIndex = 43
	BuiltInBaseVertex    = 4424
	BuiltInBaseInstance  = 4425
)

// Storage classes from SPIRV-Headers.
const (
	StorageClassUniformConstant = 0
	StorageClassInput           = 1
	StorageClassUniform         = 2
	StorageClassOutput          = 3
	StorageClassFunction        = 7
)

// Other enumerants from SPIRV-Headers.
const (
	AddressingModelLogical       = 0
	MemoryModelGLSL450           = 1
	ExecutionModeOriginUpperLeft = 7
	CapabilityShader             = 1
	CapabilityDrawParameters     = 4427
	Dim2D                        = 1
)

// Image operand bits from SPIRV-Headers.
const (
	ImageOperandsBias        = 0x1
	ImageOperandsLod         = 0x2
	ImageOperandsGrad        = 0x4
	ImageOperandsConstOffset = 0x8
)

// GLSL.std.450 extended instruction numbers.
const (
	GLSLstd450Round       = 1
	GLSLstd450RoundEven   = 2
	GLSLstd450Trunc       = 3
	GLSLstd450FAbs        = 4
	GLSLstd450SAbs        = 5
	GLSLstd450FSign       = 6
	GLSLstd450SSign       = 7
	GLSLstd450Floor       = 8
	GLSLstd450Ceil        = 9
	GLSLstd450Fract       = 10
	GLSLstd450Radians     = 11
	GLSLstd450Degrees     = 12
	GLSLstd450Sin         = 13
	GLSLstd450Cos         = 14
	GLSLstd450Tan         = 15
	GLSLstd450Atan        = 18
	GLSLstd450Pow         = 26
	GLSLstd450Exp         = 27
	GLSLstd450Log         = 28
	GLSLstd450Exp2        = 29
	GLSLstd450Log2        = 30
	GLSLstd450Sqrt        = 31
	GLSLstd450InverseSqrt = 32
	GLSLstd450FMin        = 37
	GLSLstd450UMin        = 38
	GLSLstd450SMin        = 39
	GLSLstd450FMax        = 40
	GLSLstd450UMax        = 41
	GLSLstd450SMax        = 42
	GLSLstd450FClamp      = 43
	GLSLstd450UClamp      = 44
	GLSLstd450SClamp      = 45
	GLSLstd450FMix        = 46
	GLSLstd450Step        = 48
	GLSLstd450SmoothStep  = 49
	GLSLstd450Fma         = 50
	GLSLstd450Length      = 66
	GLSLstd450Distance    = 67
	GLSLstd450Cross       = 68
	GLSLstd450Normalize   = 69
	GLSLstd450Reflect     = 71
	GLSLstd450NMin        = 79
	GLSLstd450NMax        = 80
	GLSLstd450NClamp      = 81
)
