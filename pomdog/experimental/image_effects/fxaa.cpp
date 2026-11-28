// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/experimental/image_effects/fxaa.h"
#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/content/shader_loader.h"
#include "pomdog/gpu/blend_desc.h"
#include "pomdog/gpu/buffer_usage.h"
#include "pomdog/gpu/command_list.h"
#include "pomdog/gpu/constant_buffer.h"
#include "pomdog/gpu/depth_stencil_desc.h"
#include "pomdog/gpu/graphics_device.h"
#include "pomdog/gpu/input_layout_builder.h"
#include "pomdog/gpu/pipeline_desc.h"
#include "pomdog/gpu/pipeline_state.h"
#include "pomdog/gpu/presentation_parameters.h"
#include "pomdog/gpu/primitive_topology.h"
#include "pomdog/gpu/render_target2d.h"
#include "pomdog/gpu/sampler_state.h"
#include "pomdog/gpu/shader.h"
#include "pomdog/utility/assert.h"
#include "pomdog/utility/errors.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <limits>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog {
namespace {

struct FXAABlock final {
    f32 edgeThreshold;
    f32 edgeThresholdMin;
    f32 padding0;
    f32 padding1;
};

static_assert(sizeof(FXAABlock) % 16 == 0, "Constant buffer size must be a multiple of 16 bytes.");

} // namespace

std::unique_ptr<Error>
FXAA::initialize(
    const std::shared_ptr<vfs::FileSystemContext>& fs,
    const std::shared_ptr<gpu::GraphicsDevice>& graphicsDevice)
{
    auto [sampler, samplerErr] = graphicsDevice->createSamplerState(
        gpu::SamplerDesc::createLinearClamp());
    if (samplerErr != nullptr) {
        return errors::wrap(std::move(samplerErr), "failed to create sampler state");
    }
    samplerLinear_ = std::move(sampler);

    auto [vertexShader, vsErr] = loadShaderAutomagically(
        fs, graphicsDevice,
        gpu::ShaderPipelineStage::VertexShader,
        "/assets/shaders", "screen_quad_vs");
    if (vsErr != nullptr) {
        return errors::wrap(std::move(vsErr), "failed to load vertex shader");
    }

    auto [pixelShader, psErr] = loadShaderAutomagically(
        fs, graphicsDevice,
        gpu::ShaderPipelineStage::PixelShader,
        "/assets/shaders", "fxaa_ps");
    if (psErr != nullptr) {
        return errors::wrap(std::move(psErr), "failed to load pixel shader");
    }

    auto presentationParameters = graphicsDevice->getPresentationParameters();

    const gpu::PipelineDesc pipelineDesc = {
        .vertexShader = std::move(vertexShader),
        .pixelShader = std::move(pixelShader),
        .inputLayout = gpu::InputLayoutDesc{
            .vertexBuffers = {
                gpu::InputLayoutBuilder::createVertexBufferLayout(
                    0, gpu::InputClassification::PerVertex, 20,
                    {
                        gpu::InputElementFormat::Float32x3,
                        gpu::InputElementFormat::Float32x2,
                    }),
            },
        },
        .primitiveTopology = gpu::PrimitiveTopology::TriangleList,
        .blendState = gpu::BlendDesc::createOpaque(),
        .rasterizerState = gpu::RasterizerDesc::createCullCounterClockwise(),
        .depthStencilState = gpu::DepthStencilDesc::createNone(),
        .renderTargetViewFormats = {presentationParameters.backBufferFormat},
        .depthStencilViewFormat = presentationParameters.depthStencilFormat,
        .multiSampleMask = std::numeric_limits<u32>::max(),
    };

    auto [pipeline, pipelineErr] = graphicsDevice->createPipelineState(pipelineDesc);
    if (pipelineErr != nullptr) {
        return errors::wrap(std::move(pipelineErr), "failed to create pipeline state");
    }
    pipelineState_ = std::move(pipeline);

    auto [cbuffer, cbufferErr] = graphicsDevice->createConstantBuffer(
        sizeof(FXAABlock),
        gpu::BufferUsage::Dynamic);
    if (cbufferErr != nullptr) {
        return errors::wrap(std::move(cbufferErr), "failed to create constant buffer");
    }
    constantBufferFXAA_ = std::move(cbuffer);

    return nullptr;
}

void FXAA::setEdgeThreshold(f32 threshold) noexcept
{
    POMDOG_ASSERT(threshold >= 0.0f);
    POMDOG_ASSERT(threshold <= 1.0f);
    edgeThreshold_ = threshold;
}

void FXAA::setEdgeThresholdMin(f32 threshold) noexcept
{
    POMDOG_ASSERT(threshold >= 0.0f);
    POMDOG_ASSERT(threshold <= 1.0f);
    edgeThresholdMin_ = threshold;
}

void FXAA::updateGPUResources()
{
    FXAABlock block;
    block.edgeThreshold = edgeThreshold_;
    block.edgeThresholdMin = edgeThresholdMin_;
    block.padding0 = 0.0f;
    block.padding1 = 0.0f;

    POMDOG_ASSERT(constantBufferFXAA_);
    constantBufferFXAA_->setData(0, gpu::makeByteSpan(block));
}

void FXAA::apply(
    gpu::CommandList& commandList,
    const std::shared_ptr<gpu::RenderTarget2D>& source,
    const std::shared_ptr<gpu::ConstantBuffer>& constantBuffer)
{
    POMDOG_ASSERT(source);
    POMDOG_ASSERT(constantBuffer);
    commandList.setConstantBuffer(0, constantBuffer);
    commandList.setConstantBuffer(1, constantBufferFXAA_);
    commandList.setSamplerState(0, samplerLinear_);
    commandList.setTexture(0, source);
    commandList.setPipelineState(pipelineState_);
}

} // namespace pomdog
