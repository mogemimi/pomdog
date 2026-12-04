// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/experimental/image_effects/true_crt_effect.h"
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
#include "pomdog/gpu/pixel_format.h"
#include "pomdog/gpu/presentation_parameters.h"
#include "pomdog/gpu/primitive_topology.h"
#include "pomdog/gpu/render_pass.h"
#include "pomdog/gpu/render_target2d.h"
#include "pomdog/gpu/sampler_state.h"
#include "pomdog/gpu/shader.h"
#include "pomdog/gpu/viewport.h"
#include "pomdog/math/rect2d.h"
#include "pomdog/utility/assert.h"
#include "pomdog/utility/errors.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <tuple>
#include <utility>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog {
namespace {

// NOTE: Matches TrueCrtBlock in true_crt_effect.slang.
struct TrueCrtBlock final {
    // {xy} = source size in pixels, {zw} = 1 / source size
    f32 sourceSize[4];

    // {xy} = glow target size in pixels, {zw} = 1 / glow target size
    f32 glowSize[4];

    // {x} = beam width of a dark row, {y} = beam width of a lit row,
    // {z} = scanline strength, {w} = horizontal sharpness
    f32 beam[4];

    // {x} = mask value on the stripe of a channel, {y} = brightness,
    // {z} = vertical sharpness, {w} = mask value off the stripe
    f32 mask[4];

    // {xy} = curvature, {z} = corner radius, {w} = unused
    f32 geometry[4];

    // {x} = glow strength, {y} = glow threshold,
    // {z} = glow radius in glow texels, {w} = blur tap spacing in glow texels
    f32 glow[4];

    // {xy} = shift of red from green at the display edges in source pixels,
    // {zw} = unused
    f32 convergence[4];

    // {xy} = signal target size in samples, {zw} = 1 / signal target size
    f32 signalSize[4];

    // {x} = subcarrier phase shift per row in cycles,
    // {y} = subcarrier phase of this frame in cycles,
    // {z} = 0 for composite and 1 for S-Video,
    // {w} = chroma blur radius in signal samples
    f32 signal[4];

    // {xyz} = weights of the rows above, at, and below the sample in the
    // comb filter, {w} = unused
    f32 comb[4];
};

static_assert(sizeof(TrueCrtBlock) == 160);

// NOTE: The shader divides by the beam width, so keep it away from zero.
constexpr f32 minBeamWidth = 0.05f;

// NOTE: Each output pixel reads only its two nearest rows, so a beam wider
// than one row would end abruptly at the next row center.
constexpr f32 maxBeamWidth = 1.0f;

// NOTE: The extract shader divides by one minus the threshold.
constexpr f32 maxGlowThreshold = 0.95f;

constexpr f32 minGlowRadius = 0.5f;
constexpr f32 maxGlowRadius = 6.0f;

// NOTE: Matches GlowBlurTaps in true_crt_effect.slang.
constexpr f32 glowBlurTaps = 6.0f;

// NOTE: The glow targets store the square root of linear light, which
// 8 bits per channel hold without visible banding.
constexpr gpu::PixelFormat glowFormat = gpu::PixelFormat::R8G8B8A8_UNorm;

// NOTE: The signal passes sample the subcarrier 4 times per cycle, and a row
// spans 170 2/3 cycles, so a row of the signal holds 683 samples whatever the
// source width.
constexpr i32 signalWidth = 683;

// NOTE: The separated signal holds luma and signed chroma with an offset,
// which 8 bits would band. 10 bits stay renderable on WebGL 2 without an
// extension, unlike floating-point formats.
constexpr gpu::PixelFormat signalFormat = gpu::PixelFormat::R10G10B10A2_UNorm;

// NOTE: The decoded image is gamma-encoded RGB, like the source.
constexpr gpu::PixelFormat decodedFormat = gpu::PixelFormat::R8G8B8A8_UNorm;

constexpr f32 maxChromaBlur = 4.0f;

// NOTE: The decode shader divides by the chroma blur radius in samples.
constexpr f32 minChromaRadius = 0.25f;

// NOTE: LCD panels flip the drive polarity of each pixel every refresh. A
// pattern that also flips every frame, as with a frame phase shift of 1/2,
// keeps each level on one polarity, and the panel builds up a DC bias that
// shows as flickering image retention, even after the image is gone. Holding
// the phase for one frame in this many puts the pattern out of step, so the
// bias reverses each interval and cancels out. At 60 frames per second the
// hold comes once a second.
constexpr u64 framePhaseHoldInterval = 60;

[[nodiscard]] f32
wrapCycles(f64 cycles) noexcept
{
    return static_cast<f32>(cycles - std::floor(cycles));
}

// NOTE: The weights cancel luma that repeats from row to row and keep chroma,
// whose phase flips between rows.
[[nodiscard]] std::array<f32, 3>
getCombWeights(TrueCrtCombFilter combFilter) noexcept
{
    switch (combFilter) {
    case TrueCrtCombFilter::TwoLine:
        return {-0.5f, 0.5f, 0.0f};
    case TrueCrtCombFilter::ThreeLine:
        return {-0.25f, 0.5f, -0.25f};
    case TrueCrtCombFilter::None:
        break;
    }
    return {0.0f, 1.0f, 0.0f};
}

[[nodiscard]] TrueCrtParameters
createConsumerTV(TrueCrtSignal signal) noexcept
{
    // NOTE: A consumer set has a larger spot than a monitor, a rounder tube,
    // more halation, and guns that never quite converge.
    TrueCrtParameters p;
    p.beamWidthMin = 0.7f;
    p.curvature = Vector2{0.04f, 0.05f};
    p.cornerRadius = 0.05f;
    p.misconvergence = Vector2{0.4f, 0.2f};
    p.glowStrength = 0.3f;
    p.glowThreshold = 0.4f;
    p.glowRadius = 2.5f;
    p.signal = signal;
    return p;
}

[[nodiscard]] std::tuple<std::shared_ptr<gpu::PipelineState>, std::unique_ptr<Error>>
createScreenQuadPipeline(
    const std::shared_ptr<vfs::FileSystemContext>& fs,
    const std::shared_ptr<gpu::GraphicsDevice>& graphicsDevice,
    const std::shared_ptr<gpu::Shader>& vertexShader,
    const std::string& pixelShaderName,
    gpu::PixelFormat renderTargetFormat,
    gpu::PixelFormat depthStencilFormat)
{
    auto [pixelShader, psErr] = loadShaderAutomagically(
        fs, graphicsDevice,
        gpu::ShaderPipelineStage::PixelShader,
        "/assets/shaders", pixelShaderName);
    if (psErr != nullptr) {
        return {nullptr, errors::wrap(std::move(psErr), "failed to load pixel shader " + pixelShaderName)};
    }

    const gpu::PipelineDesc pipelineDesc = {
        .vertexShader = vertexShader,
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
        .renderTargetViewFormats = {renderTargetFormat},
        .depthStencilViewFormat = depthStencilFormat,
        .multiSampleMask = std::numeric_limits<u32>::max(),
    };

    auto [pipeline, pipelineErr] = graphicsDevice->createPipelineState(pipelineDesc);
    if (pipelineErr != nullptr) {
        return {nullptr, errors::wrap(std::move(pipelineErr), "failed to create pipeline state for " + pixelShaderName)};
    }
    return {std::move(pipeline), nullptr};
}

} // namespace

std::unique_ptr<Error>
TrueCrtEffect::initialize(
    const std::shared_ptr<vfs::FileSystemContext>& fs,
    const std::shared_ptr<gpu::GraphicsDevice>& graphicsDevice,
    i32 sourceWidth,
    i32 sourceHeight)
{
    // NOTE: The CRT pass samples row centers, so linear filtering blends only
    // along each row. The glow passes rely on it to upsample and to read
    // between texels.
    auto [sampler, samplerErr] = graphicsDevice->createSamplerState(
        gpu::SamplerDesc::createLinearClamp());
    if (samplerErr != nullptr) {
        return errors::wrap(std::move(samplerErr), "failed to create sampler state");
    }
    samplerState_ = std::move(sampler);

    auto [vertexShader, vsErr] = loadShaderAutomagically(
        fs, graphicsDevice,
        gpu::ShaderPipelineStage::VertexShader,
        "/assets/shaders", "screen_quad_vs");
    if (vsErr != nullptr) {
        return errors::wrap(std::move(vsErr), "failed to load vertex shader");
    }

    auto presentationParameters = graphicsDevice->getPresentationParameters();

    auto createPipeline = [&](
                              std::shared_ptr<gpu::PipelineState>& pipeline,
                              const std::string& pixelShaderName,
                              gpu::PixelFormat renderTargetFormat,
                              gpu::PixelFormat depthStencilFormat) -> std::unique_ptr<Error> {
        auto [result, err] = createScreenQuadPipeline(
            fs, graphicsDevice, vertexShader, pixelShaderName, renderTargetFormat, depthStencilFormat);
        if (err != nullptr) {
            return std::move(err);
        }
        pipeline = std::move(result);
        return nullptr;
    };

    // NOTE: The CRT pass draws to the back buffer, where the compositor attaches
    // the back buffer's depth-stencil buffer. The glow passes draw to targets
    // without one.
    if (auto err = createPipeline(
            pipelineState_, "true_crt_effect_ps",
            presentationParameters.backBufferFormat,
            presentationParameters.depthStencilFormat);
        err != nullptr) {
        return err;
    }
    if (auto err = createPipeline(
            convergencePipeline_, "true_crt_convergence_ps",
            presentationParameters.backBufferFormat,
            presentationParameters.depthStencilFormat);
        err != nullptr) {
        return err;
    }
    if (auto err = createPipeline(
            glowExtractPipeline_, "true_crt_glow_extract_ps",
            glowFormat, gpu::PixelFormat::Invalid);
        err != nullptr) {
        return err;
    }
    if (auto err = createPipeline(
            glowBlurXPipeline_, "true_crt_glow_blur_x_ps",
            glowFormat, gpu::PixelFormat::Invalid);
        err != nullptr) {
        return err;
    }
    if (auto err = createPipeline(
            glowBlurYPipeline_, "true_crt_glow_blur_y_ps",
            glowFormat, gpu::PixelFormat::Invalid);
        err != nullptr) {
        return err;
    }
    if (auto err = createPipeline(
            signalSeparatePipeline_, "true_crt_signal_separate_ps",
            signalFormat, gpu::PixelFormat::Invalid);
        err != nullptr) {
        return err;
    }
    if (auto err = createPipeline(
            signalCombPipeline_, "true_crt_signal_comb_ps",
            signalFormat, gpu::PixelFormat::Invalid);
        err != nullptr) {
        return err;
    }
    if (auto err = createPipeline(
            signalDecodePipeline_, "true_crt_signal_decode_ps",
            decodedFormat, gpu::PixelFormat::Invalid);
        err != nullptr) {
        return err;
    }

    auto [cbuffer, cbufferErr] = graphicsDevice->createConstantBuffer(
        sizeof(TrueCrtBlock),
        gpu::BufferUsage::Dynamic);
    if (cbufferErr != nullptr) {
        return errors::wrap(std::move(cbufferErr), "failed to create constant buffer");
    }
    constantBufferTrueCrt_ = std::move(cbuffer);

    if (auto err = setSourceSize(*graphicsDevice, sourceWidth, sourceHeight); err != nullptr) {
        return err;
    }

    return nullptr;
}

std::unique_ptr<Error>
TrueCrtEffect::setSourceSize(
    gpu::GraphicsDevice& graphicsDevice,
    i32 sourceWidth,
    i32 sourceHeight)
{
    POMDOG_ASSERT(sourceWidth > 0);
    POMDOG_ASSERT(sourceHeight > 0);

    if (sourceWidth == sourceWidth_ && sourceHeight == sourceHeight_) {
        return nullptr;
    }

    // NOTE: A glow texel covers 2x2 source pixels. Round up so an odd size
    // keeps its last row and column.
    const i32 glowWidth = (sourceWidth + 1) / 2;
    const i32 glowHeight = (sourceHeight + 1) / 2;

    for (auto& target : glowTargets_) {
        auto [renderTarget, err] = graphicsDevice.createRenderTarget2D(
            glowWidth, glowHeight, false, glowFormat);
        if (err != nullptr) {
            return errors::wrap(std::move(err), "failed to create glow render target");
        }
        target = std::move(renderTarget);
    }

    if (auto [renderTarget, err] = graphicsDevice.createRenderTarget2D(
            signalWidth, sourceHeight, false, signalFormat);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to create signal render target");
    }
    else {
        signalTarget_ = std::move(renderTarget);
    }

    if (auto [renderTarget, err] = graphicsDevice.createRenderTarget2D(
            signalWidth, sourceHeight, false, decodedFormat);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to create decoded signal render target");
    }
    else {
        decodedTarget_ = std::move(renderTarget);
    }

    sourceWidth_ = sourceWidth;
    sourceHeight_ = sourceHeight;
    return nullptr;
}

TrueCrtParameters
TrueCrtParameters::createSVideoTV() noexcept
{
    return createConsumerTV(TrueCrtSignal::SVideo);
}

TrueCrtParameters
TrueCrtParameters::createCompositeTV() noexcept
{
    return createConsumerTV(TrueCrtSignal::Composite);
}

TrueCrtParameters
TrueCrtParameters::createCombFilterTV() noexcept
{
    // NOTE: Broadcast NTSC has 227.5 subcarrier cycles per line and an odd
    // number of half lines per frame, so the phase flips every row and frame.
    auto p = createConsumerTV(TrueCrtSignal::Composite);
    p.rowPhaseShift = 0.5f;
    p.framePhaseShift = 0.5f;
    p.combFilter = TrueCrtCombFilter::ThreeLine;
    return p;
}

TrueCrtParameters
TrueCrtParameters::createFlickerFreeTV() noexcept
{
    auto p = createCombFilterTV();
    p.framePhaseShift = 0.0f;
    return p;
}

void TrueCrtEffect::setParameters(const TrueCrtParameters& parameters) noexcept
{
    parameters_ = parameters;
}

const TrueCrtParameters&
TrueCrtEffect::getParameters() const noexcept
{
    return parameters_;
}

void TrueCrtEffect::updateGPUResources()
{
    POMDOG_ASSERT(sourceWidth_ > 0);
    POMDOG_ASSERT(sourceHeight_ > 0);
    POMDOG_ASSERT(glowTargets_[0] != nullptr);

    const auto sourceWidth = static_cast<f32>(sourceWidth_);
    const auto sourceHeight = static_cast<f32>(sourceHeight_);
    const auto glowWidth = static_cast<f32>(glowTargets_[0]->getWidth());
    const auto glowHeight = static_cast<f32>(glowTargets_[0]->getHeight());
    const auto& p = parameters_;

    // NOTE: The blur runs in glow texels, which are about 2 source pixels wide.
    const f32 glowRadius = std::clamp(p.glowRadius, minGlowRadius, maxGlowRadius) * (glowWidth / sourceWidth);

    // NOTE: Space the taps so they reach 3 standard deviations, but never less
    // than one texel apart.
    const f32 glowTapSpacing = std::max(1.0f, glowRadius * 3.0f / glowBlurTaps);

    const auto signalSamples = static_cast<f32>(signalWidth);
    const f32 chromaRadius = std::max(
        std::clamp(p.chromaBlur, 0.0f, maxChromaBlur) * (signalSamples / sourceWidth),
        minChromaRadius);

    // NOTE: The decoded signal is already soft along each row, and sharpening
    // it toward source pixel centers would bring back stairs.
    const bool hasSignal = (p.signal != TrueCrtSignal::RGB);
    const f32 sharpness = std::max(p.sharpness, 1.0f);

    const auto combWeights = getCombWeights(p.combFilter);

    // NOTE: A channel keeps full light on its own stripe and 1 - strength on
    // the other two, so the mask averages 1 - 2/3 * strength. Dividing by the
    // mean keeps the brightness, so the mask only redistributes light.
    const f32 maskStrength = std::clamp(p.maskStrength, 0.0f, 1.0f);
    const f32 maskMean = 1.0f - maskStrength * (2.0f / 3.0f);

    // NOTE: Wrapping keeps the phases small, where f32 stays precise.
    const u64 phaseSteps = frameCount_ - frameCount_ / framePhaseHoldInterval;
    const f32 framePhase = wrapCycles(static_cast<f64>(phaseSteps) * static_cast<f64>(p.framePhaseShift));
    ++frameCount_;

    // NOTE: The shader reads the clamped values, so a slider pushed past a
    // limit cannot divide by zero or reach rows the shader does not sample.
    const TrueCrtBlock block = {
        .sourceSize = {
            sourceWidth,
            sourceHeight,
            1.0f / sourceWidth,
            1.0f / sourceHeight,
        },
        .glowSize = {
            glowWidth,
            glowHeight,
            1.0f / glowWidth,
            1.0f / glowHeight,
        },
        .beam = {
            std::clamp(p.beamWidthMin, minBeamWidth, maxBeamWidth),
            std::clamp(p.beamWidthMax, minBeamWidth, maxBeamWidth),
            std::clamp(p.scanlineStrength, 0.0f, 1.0f),
            hasSignal ? 1.0f : sharpness,
        },
        .mask = {
            1.0f / maskMean,
            std::max(p.brightness, 0.0f),
            sharpness,
            (1.0f - maskStrength) / maskMean,
        },
        .geometry = {
            std::max(p.curvature.x, 0.0f),
            std::max(p.curvature.y, 0.0f),
            std::clamp(p.cornerRadius, 0.0f, 0.5f),
            0.0f,
        },
        .glow = {
            std::max(p.glowStrength, 0.0f),
            std::clamp(p.glowThreshold, 0.0f, maxGlowThreshold),
            glowRadius,
            glowTapSpacing,
        },
        .convergence = {
            p.misconvergence.x,
            p.misconvergence.y,
            0.0f,
            0.0f,
        },
        .signalSize = {
            signalSamples,
            sourceHeight,
            1.0f / signalSamples,
            1.0f / sourceHeight,
        },
        .signal = {
            wrapCycles(static_cast<f64>(p.rowPhaseShift)),
            framePhase,
            (p.signal == TrueCrtSignal::SVideo) ? 1.0f : 0.0f,
            chromaRadius,
        },
        .comb = {
            combWeights[0],
            combWeights[1],
            combWeights[2],
            0.0f,
        },
    };

    constantBufferTrueCrt_->setData(0, gpu::makeByteSpan(block));
}

void TrueCrtEffect::preRender(
    gpu::CommandList& commandList,
    const std::shared_ptr<gpu::RenderTarget2D>& source,
    const std::shared_ptr<gpu::ConstantBuffer>& constantBuffer,
    const std::function<void()>& draw)
{
    POMDOG_ASSERT(source);
    POMDOG_ASSERT(constantBuffer);
    POMDOG_ASSERT(draw);

    POMDOG_ASSERT(source->getWidth() == sourceWidth_);
    POMDOG_ASSERT(source->getHeight() == sourceHeight_);

    // NOTE: Each pass covers its whole target with the screen quad, so it
    // needs neither the previous contents nor a depth-stencil buffer.
    auto drawPass = [&](
                        const std::shared_ptr<gpu::RenderTarget2D>& target,
                        const std::shared_ptr<gpu::RenderTarget2D>& input,
                        const std::shared_ptr<gpu::PipelineState>& pipeline) {
        POMDOG_ASSERT(target != nullptr);
        const Rect2D bounds{0, 0, target->getWidth(), target->getHeight()};
        commandList.beginRenderPass({
            .colorAttachments = {gpu::ColorAttachment{
                .texture = target,
                .loadOp = gpu::AttachmentLoadOp::Discard,
                .storeOp = gpu::AttachmentStoreOp::Store,
            }},
            .viewport = gpu::Viewport{bounds},
            .scissorRect = bounds,
        });
        commandList.setConstantBuffer(0, constantBuffer);
        commandList.setConstantBuffer(1, constantBufferTrueCrt_);
        commandList.setSamplerState(0, samplerState_);
        commandList.setTexture(0, input);
        commandList.setPipelineState(pipeline);
        draw();
        commandList.endRenderPass();
    };

    if (parameters_.signal != TrueCrtSignal::RGB) {
        // NOTE: Only a composite signal mixes luma and chroma, so only it can
        // need the comb filter, which reads 3 rows instead of 1.
        const bool combs = (parameters_.signal == TrueCrtSignal::Composite) &&
                           (parameters_.combFilter != TrueCrtCombFilter::None);
        drawPass(signalTarget_, source, combs ? signalCombPipeline_ : signalSeparatePipeline_);
        drawPass(decodedTarget_, signalTarget_, signalDecodePipeline_);
    }

    // NOTE: The glow reads the source rather than the decoded signal. It is
    // blurred far beyond the detail that decoding changes.
    if (parameters_.glowStrength > 0.0f) {
        auto& [glowTarget, blurTarget] = glowTargets_;
        drawPass(glowTarget, source, glowExtractPipeline_);
        drawPass(blurTarget, glowTarget, glowBlurXPipeline_);
        drawPass(glowTarget, blurTarget, glowBlurYPipeline_);
    }
}

void TrueCrtEffect::apply(
    gpu::CommandList& commandList,
    const std::shared_ptr<gpu::RenderTarget2D>& source,
    const std::shared_ptr<gpu::ConstantBuffer>& constantBuffer)
{
    POMDOG_ASSERT(source);
    POMDOG_ASSERT(constantBuffer);
    POMDOG_ASSERT(source->getWidth() == sourceWidth_);
    POMDOG_ASSERT(source->getHeight() == sourceHeight_);

    // NOTE: With the glow off, preRender leaves the glow target stale. Bind the
    // source in its place so the slot stays valid; the shader multiplies the
    // sample by a zero strength.
    const auto& glowTexture = (parameters_.glowStrength > 0.0f) ? glowTargets_[0] : source;

    // NOTE: For S-Video and composite, preRender has decoded the signal into
    // an image with the same rows as the source.
    const auto& image = (parameters_.signal != TrueCrtSignal::RGB) ? decodedTarget_ : source;

    // NOTE: Only the misconverged variant reads each channel from its own
    // position, which takes 6 samples, so aligned channels keep the 2-sample pass.
    const bool misconverged = (parameters_.misconvergence.x != 0.0f) || (parameters_.misconvergence.y != 0.0f);

    commandList.setConstantBuffer(0, constantBuffer);
    commandList.setConstantBuffer(1, constantBufferTrueCrt_);
    commandList.setSamplerState(0, samplerState_);
    commandList.setSamplerState(1, samplerState_);
    commandList.setTexture(0, image);
    commandList.setTexture(1, glowTexture);
    commandList.setPipelineState(misconverged ? convergencePipeline_ : pipelineState_);
}

} // namespace pomdog
