// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/gpu/metal/pipeline_state_metal.h"
#include "pomdog/basic/unreachable.h"
#include "pomdog/gpu/backends/buffer_helper.h"
#include "pomdog/gpu/input_layout_builder.h"
#include "pomdog/gpu/metal/constants_metal.h"
#include "pomdog/gpu/metal/metal_format_helper.h"
#include "pomdog/gpu/metal/shader_metal.h"
#include "pomdog/gpu/pipeline_desc.h"
#include "pomdog/gpu/pixel_format.h"
#include "pomdog/gpu/primitive_topology.h"
#include "pomdog/utility/assert.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#import <Metal/MTLVertexDescriptor.h>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::gpu::detail::metal {
namespace {

[[nodiscard]] MTLPrimitiveType
toMTLPrimitiveType(PrimitiveTopology primitiveTopology) noexcept
{
    switch (primitiveTopology) {
    case PrimitiveTopology::TriangleStrip:
        return MTLPrimitiveTypeTriangleStrip;
    case PrimitiveTopology::TriangleList:
        return MTLPrimitiveTypeTriangle;
    case PrimitiveTopology::LineList:
        return MTLPrimitiveTypeLine;
    case PrimitiveTopology::LineStrip:
        return MTLPrimitiveTypeLineStrip;
    }
    POMDOG_UNREACHABLE("Unsupported primitive topology");
}

[[nodiscard]] MTLVertexStepFunction
toMTLVertexStepFunction(InputClassification classification) noexcept
{
    switch (classification) {
    case InputClassification::PerVertex:
        return MTLVertexStepFunctionPerVertex;
    case InputClassification::PerInstance:
        return MTLVertexStepFunctionPerInstance;
    }
    POMDOG_UNREACHABLE("Unsupported input classsification");
}

[[nodiscard]] MTLVertexFormat
toMTLVertexFormat(InputElementFormat format) noexcept
{
    switch (format) {
    case InputElementFormat::Float32x1:
        return MTLVertexFormatFloat;
    case InputElementFormat::Float32x2:
        return MTLVertexFormatFloat2;
    case InputElementFormat::Float32x3:
        return MTLVertexFormatFloat3;
    case InputElementFormat::Float32x4:
        return MTLVertexFormatFloat4;
    case InputElementFormat::Uint8x1:
        return MTLVertexFormatUChar;
    case InputElementFormat::Uint8x2:
        return MTLVertexFormatUChar2;
    case InputElementFormat::Uint8x4:
        return MTLVertexFormatUChar4;
    case InputElementFormat::Unorm8x1:
        return MTLVertexFormatUCharNormalized;
    case InputElementFormat::Unorm8x2:
        return MTLVertexFormatUChar2Normalized;
    case InputElementFormat::Unorm8x4:
        return MTLVertexFormatUChar4Normalized;
    case InputElementFormat::Int32x1:
        return MTLVertexFormatInt;
    case InputElementFormat::Int32x2:
        return MTLVertexFormatInt2;
    case InputElementFormat::Int32x3:
        return MTLVertexFormatInt3;
    case InputElementFormat::Int32x4:
        return MTLVertexFormatInt4;
    case InputElementFormat::Float16x2:
        return MTLVertexFormatHalf2;
    case InputElementFormat::Float16x4:
        return MTLVertexFormatHalf4;
    }
    POMDOG_UNREACHABLE("Unsupported input element format");
}

[[nodiscard]] MTLVertexDescriptor*
toMTLVertexDescriptor(const InputLayoutDesc& inputLayout)
{
    MTLVertexDescriptor* vertexDescriptor = [MTLVertexDescriptor new];

    int attributeIndex = 0;
    for (auto& bufferLayoutDesc : inputLayout.vertexBuffers) {
        const auto slotIndex = bufferLayoutDesc.inputSlot + VertexBufferSlotOffset;
        POMDOG_ASSERT(slotIndex < MaxVertexBufferSlotCount);

        auto bufferLayout = vertexDescriptor.layouts[slotIndex];
        bufferLayout.stride = bufferLayoutDesc.strideBytes;
        bufferLayout.stepFunction = toMTLVertexStepFunction(bufferLayoutDesc.inputSlotClass);

        if (bufferLayoutDesc.inputSlotClass == InputClassification::PerVertex) {
            // NOTE: `stepRate` must be one if stepFunction is MTLVertexStepFunctionPerVertex.
            bufferLayout.stepRate = 1;
        }
        else {
            bufferLayout.stepRate = std::max(bufferLayoutDesc.instanceStepRate, u16(1));
        }

        for (auto& element : bufferLayoutDesc.elements) {
            auto attribute = vertexDescriptor.attributes[attributeIndex];
            attribute.format = toMTLVertexFormat(element.format);
            attribute.offset = element.byteOffset;
            attribute.bufferIndex = slotIndex;
            ++attributeIndex;
        }
    }

    return vertexDescriptor;
}

[[nodiscard]] MTLBlendOperation
toMTLBlendOperation(BlendOperation blendOperation) noexcept
{
    switch (blendOperation) {
    case BlendOperation::Add:
        return MTLBlendOperationAdd;
    case BlendOperation::Subtract:
        return MTLBlendOperationSubtract;
    case BlendOperation::ReverseSubtract:
        return MTLBlendOperationReverseSubtract;
    case BlendOperation::Min:
        return MTLBlendOperationMin;
    case BlendOperation::Max:
        return MTLBlendOperationMax;
    }
    POMDOG_UNREACHABLE("Unsupported blend operation");
}

[[nodiscard]] MTLBlendFactor
toMTLBlendFactor(BlendFactor blend) noexcept
{
    switch (blend) {
    case BlendFactor::Zero:
        return MTLBlendFactorZero;
    case BlendFactor::One:
        return MTLBlendFactorOne;
    case BlendFactor::SrcColor:
        return MTLBlendFactorSourceColor;
    case BlendFactor::OneMinusSrcColor:
        return MTLBlendFactorOneMinusSourceColor;
    case BlendFactor::SrcAlpha:
        return MTLBlendFactorSourceAlpha;
    case BlendFactor::OneMinusSrcAlpha:
        return MTLBlendFactorOneMinusSourceAlpha;
    case BlendFactor::DstAlpha:
        return MTLBlendFactorDestinationAlpha;
    case BlendFactor::OneMinusDstAlpha:
        return MTLBlendFactorOneMinusDestinationAlpha;
    case BlendFactor::DstColor:
        return MTLBlendFactorDestinationColor;
    case BlendFactor::OneMinusDstColor:
        return MTLBlendFactorOneMinusDestinationColor;
    case BlendFactor::SrcAlphaSaturated:
        return MTLBlendFactorSourceAlphaSaturated;
    case BlendFactor::Constant:
        return MTLBlendFactorBlendColor;
    case BlendFactor::OneMinusConstant:
        return MTLBlendFactorOneMinusBlendColor;
    // case BlendFactor::ConstantAlpha:
    //     return MTLBlendFactorBlendAlpha;
    // case BlendFactor::OneMinusConstantAlpha:
    //     return MTLBlendFactorOneMinusBlendAlpha;
    case BlendFactor::Src1Color:
        return MTLBlendFactorSource1Color;
    case BlendFactor::OneMinusSrc1Color:
        return MTLBlendFactorOneMinusSource1Color;
    case BlendFactor::Src1Alpha:
        return MTLBlendFactorSource1Alpha;
    case BlendFactor::OneMinusSrc1Alpha:
        return MTLBlendFactorOneMinusSource1Alpha;
    }
    POMDOG_UNREACHABLE("Unsupported blend factor");
}

[[nodiscard]] MTLStencilOperation
toMTLStencilOperation(StencilOperation operation) noexcept
{
    switch (operation) {
    case StencilOperation::Keep:
        return MTLStencilOperationKeep;
    case StencilOperation::Zero:
        return MTLStencilOperationZero;
    case StencilOperation::Replace:
        return MTLStencilOperationReplace;
    case StencilOperation::IncrementSaturation:
        return MTLStencilOperationIncrementClamp;
    case StencilOperation::DecrementSaturation:
        return MTLStencilOperationDecrementClamp;
    case StencilOperation::Invert:
        return MTLStencilOperationInvert;
    case StencilOperation::Increment:
        return MTLStencilOperationIncrementWrap;
    case StencilOperation::Decrement:
        return MTLStencilOperationDecrementWrap;
    }
    POMDOG_UNREACHABLE("Unsupported stencil operation");
}

void toMTLStencilDescriptor(
    MTLStencilDescriptor* desc,
    const DepthStencilOperation& operation,
    const DepthStencilDesc& descriptor)
{
    desc.stencilCompareFunction = toMTLCompareFunction(operation.stencilFunction);
    desc.depthStencilPassOperation = toMTLStencilOperation(operation.stencilPass);
    desc.stencilFailureOperation = toMTLStencilOperation(operation.stencilFail);
    desc.depthFailureOperation = toMTLStencilOperation(operation.stencilDepthBufferFail);

    desc.readMask = descriptor.stencilMask;
    desc.writeMask = descriptor.stencilWriteMask;
}

[[nodiscard]] MTLCullMode
toMTLCullMode(CullMode cullMode) noexcept
{
    switch (cullMode) {
    case CullMode::ClockwiseFace:
        return MTLCullModeFront;
    case CullMode::CounterClockwiseFace:
        return MTLCullModeBack;
    case CullMode::None:
        return MTLCullModeNone;
    }
    POMDOG_UNREACHABLE("Unsupported cull mode");
}

[[nodiscard]] MTLTriangleFillMode
toMTLTriangleFillMode(FillMode fillMode) noexcept
{
    switch (fillMode) {
    case FillMode::Solid:
        return MTLTriangleFillModeFill;
    case FillMode::Wireframe:
        return MTLTriangleFillModeLines;
    }
    POMDOG_UNREACHABLE("Unsupported fill mode");
}

} // namespace

PipelineStateMetal::~PipelineStateMetal() = default;

std::unique_ptr<Error>
PipelineStateMetal::initialize(
    id<MTLDevice> device,
    const PipelineDesc& descriptor) noexcept
{
    POMDOG_ASSERT(device != nullptr);

    attachmentFormats_ = makeAttachmentFormats(descriptor);

#if defined(POMDOG_DEBUG_BUILD)
    if (auto err = gpu::InputLayoutBuilder::validate(descriptor.inputLayout); err != nullptr) {
        return errors::wrap(std::move(err), "input layout validation failed");
    }
#endif

    primitiveType_ = toMTLPrimitiveType(descriptor.primitiveTopology);

    rasterizerState_.depthBias = descriptor.rasterizerState.depthBias;
    rasterizerState_.slopeScaledDepthBias = descriptor.rasterizerState.slopeScaledDepthBias;
    rasterizerState_.cullMode = toMTLCullMode(descriptor.rasterizerState.cullMode);
    rasterizerState_.fillMode = toMTLTriangleFillMode(descriptor.rasterizerState.fillMode);

    auto vertexShaderMetal = std::dynamic_pointer_cast<ShaderMetal>(descriptor.vertexShader);
    if (vertexShaderMetal == nullptr) {
        return errors::make("invalid vertex shader");
    }

    auto vertexShader = vertexShaderMetal->getShader();
    if (vertexShader == nullptr) {
        return errors::make("vertexShader must be != nullptr");
    }

    auto pixelShaderMetal = std::dynamic_pointer_cast<ShaderMetal>(descriptor.pixelShader);
    if (pixelShaderMetal == nullptr) {
        return errors::make("invalid pixel shader");
    }

    auto pixelShader = pixelShaderMetal->getShader();
    if (pixelShader == nullptr) {
        return errors::make("pixelShader must be != nullptr");
    }

    ///@todo MSAA is not implemented yet
    constexpr int multiSampleCount = 1;

    const auto depthStencilFormat = toMTLPixelFormat(descriptor.depthStencilViewFormat);

    MTLRenderPipelineDescriptor* pipelineDesc = [[MTLRenderPipelineDescriptor alloc] init];
    pipelineDesc.label = @"Pomdog.RenderPipeline";
    pipelineDesc.vertexFunction = vertexShader;
    pipelineDesc.fragmentFunction = pixelShader;
    pipelineDesc.vertexDescriptor = toMTLVertexDescriptor(descriptor.inputLayout);
    pipelineDesc.rasterSampleCount = multiSampleCount;
    switch (descriptor.depthStencilViewFormat) {
    case PixelFormat::Depth16:
        [[fallthrough]];
    case PixelFormat::Depth32:
        pipelineDesc.depthAttachmentPixelFormat = depthStencilFormat;
        pipelineDesc.stencilAttachmentPixelFormat = MTLPixelFormatInvalid;
        break;
    case PixelFormat::Depth24Stencil8:
        [[fallthrough]];
    case PixelFormat::Depth32_Float_Stencil8_Uint:
        pipelineDesc.depthAttachmentPixelFormat = depthStencilFormat;
        pipelineDesc.stencilAttachmentPixelFormat = depthStencilFormat;
        break;
    case PixelFormat::Invalid:
        [[fallthrough]];
    default:
        pipelineDesc.depthAttachmentPixelFormat = MTLPixelFormatInvalid;
        pipelineDesc.stencilAttachmentPixelFormat = MTLPixelFormatInvalid;
        break;
    }

    std::size_t index = 0;
    for (auto& renderTarget : descriptor.blendState.renderTargets) {
        if (index >= descriptor.renderTargetViewFormats.size()) {
            break;
        }

        auto colorAttachment = pipelineDesc.colorAttachments[index];
        colorAttachment.pixelFormat = toMTLPixelFormat(descriptor.renderTargetViewFormats[index]);
        colorAttachment.rgbBlendOperation = toMTLBlendOperation(renderTarget.colorBlendOperation);
        colorAttachment.alphaBlendOperation = toMTLBlendOperation(renderTarget.alphaBlendOperation);
        colorAttachment.sourceRGBBlendFactor = toMTLBlendFactor(renderTarget.colorSourceBlend);
        colorAttachment.sourceAlphaBlendFactor = toMTLBlendFactor(renderTarget.alphaSourceBlend);
        colorAttachment.destinationRGBBlendFactor = toMTLBlendFactor(renderTarget.colorDestinationBlend);
        colorAttachment.destinationAlphaBlendFactor = toMTLBlendFactor(renderTarget.alphaDestinationBlend);
        colorAttachment.blendingEnabled = renderTarget.blendEnable;

        // TODO: Not implemented
        colorAttachment.writeMask = MTLColorWriteMaskAll;

        ++index;
    }

    NSError* error = nullptr;

    MTLRenderPipelineReflection* autoReleasingReflection = nullptr;

    pipelineState_ = [device
        newRenderPipelineStateWithDescriptor:pipelineDesc
                                     options:MTLPipelineOptionBindingInfo
                                  reflection:&autoReleasingReflection
                                       error:&error];

    reflection_ = autoReleasingReflection;

    if (pipelineState_ == nullptr) {
        return errors::make(std::string{"newRenderPipelineStateWithDescriptor() failed: "} + [[error domain] UTF8String]);
    }

    MTLDepthStencilDescriptor* depthStencilDesc = [[MTLDepthStencilDescriptor alloc] init];
    depthStencilDesc.label = @"Pomdog.DepthStencilState";
    depthStencilDesc.depthCompareFunction = toMTLCompareFunction(
        descriptor.depthStencilState.depthBufferEnable
            ? descriptor.depthStencilState.depthBufferFunction
            : ComparisonFunction::Always);
    depthStencilDesc.depthWriteEnabled = descriptor.depthStencilState.depthBufferWriteEnable ? YES : NO;

    toMTLStencilDescriptor(
        depthStencilDesc.frontFaceStencil,
        descriptor.depthStencilState.clockwiseFace,
        descriptor.depthStencilState);

    toMTLStencilDescriptor(
        depthStencilDesc.backFaceStencil,
        descriptor.depthStencilState.counterClockwiseFace,
        descriptor.depthStencilState);

    depthStencilState_ = [device newDepthStencilStateWithDescriptor:depthStencilDesc];
    if (depthStencilState_ == nullptr) {
        return errors::make("newDepthStencilStateWithDescriptor() failed");
    }
    return nullptr;
}

void PipelineStateMetal::apply(id<MTLRenderCommandEncoder> commandEncoder)
{
    POMDOG_ASSERT(commandEncoder != nullptr);

    [commandEncoder setRenderPipelineState:pipelineState_];
    [commandEncoder setDepthStencilState:depthStencilState_];
    [commandEncoder setCullMode:rasterizerState_.cullMode];
    [commandEncoder setTriangleFillMode:rasterizerState_.fillMode];
    [commandEncoder setDepthBias:rasterizerState_.depthBias
                      slopeScale:rasterizerState_.slopeScaledDepthBias
                           clamp:0.0f];
}

MTLPrimitiveType
PipelineStateMetal::getPrimitiveType() const noexcept
{
    return primitiveType_;
}

const AttachmentFormats&
PipelineStateMetal::getAttachmentFormats() const noexcept
{
    return attachmentFormats_;
}

} // namespace pomdog::gpu::detail::metal
