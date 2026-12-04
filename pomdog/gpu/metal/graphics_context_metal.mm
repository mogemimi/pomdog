// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/gpu/metal/graphics_context_metal.h"
#include "pomdog/basic/unreachable.h"
#include "pomdog/gpu/backends/back_buffer.h"
#include "pomdog/gpu/backends/command_list_immediate.h"
#include "pomdog/gpu/backends/graphics_capabilities.h"
#include "pomdog/gpu/backends/render_pass_helper.h"
#include "pomdog/gpu/index_buffer.h"
#include "pomdog/gpu/metal/buffer_metal.h"
#include "pomdog/gpu/metal/constants_metal.h"
#include "pomdog/gpu/metal/depth_stencil_buffer_metal.h"
#include "pomdog/gpu/metal/pipeline_state_metal.h"
#include "pomdog/gpu/metal/render_target2d_metal.h"
#include "pomdog/gpu/metal/sampler_state_metal.h"
#include "pomdog/gpu/metal/texture2d_metal.h"
#include "pomdog/gpu/presentation_parameters.h"
#include "pomdog/gpu/render_pass.h"
#include "pomdog/gpu/render_target2d.h"
#include "pomdog/gpu/texture.h"
#include "pomdog/gpu/texture2d.h"
#include "pomdog/gpu/texture_usage.h"
#include "pomdog/gpu/vertex_buffer.h"
#include "pomdog/gpu/viewport.h"
#include "pomdog/math/rect2d.h"
#include "pomdog/math/vector4.h"
#include "pomdog/utility/assert.h"
#include "pomdog/utility/static_down_cast.h"

using pomdog::detail::static_down_cast;

namespace pomdog::gpu::detail::metal {
namespace {

[[nodiscard]] MTLIndexType
toMTLIndexType(IndexFormat elementSize) noexcept
{
    switch (elementSize) {
    case IndexFormat::UInt16:
        return MTLIndexTypeUInt16;
    case IndexFormat::UInt32:
        return MTLIndexTypeUInt32;
    }
    POMDOG_UNREACHABLE("Unsupported index element size");
}

[[nodiscard]] u32
toIndexByteSize(MTLIndexType elementSize) noexcept
{
    switch (elementSize) {
    case MTLIndexTypeUInt16:
        return 2;
    case MTLIndexTypeUInt32:
        return 4;
    }
    POMDOG_UNREACHABLE("Unsupported index element size");
}

[[nodiscard]] MTLClearColor
toMTLClearColor(const Vector4& color) noexcept
{
    return MTLClearColorMake(
        static_cast<double>(color.x),
        static_cast<double>(color.y),
        static_cast<double>(color.z),
        static_cast<double>(color.w));
}

[[nodiscard]] MTLLoadAction
toMTLLoadAction(AttachmentLoadOp operation) noexcept
{
    switch (operation) {
    case AttachmentLoadOp::Load:
        return MTLLoadActionLoad;
    case AttachmentLoadOp::Clear:
        return MTLLoadActionClear;
    case AttachmentLoadOp::Discard:
        return MTLLoadActionDontCare;
    }
    POMDOG_UNREACHABLE("Unsupported attachment load operation");
}

[[nodiscard]] MTLStoreAction
toMTLStoreAction(AttachmentStoreOp operation) noexcept
{
    if (operation == AttachmentStoreOp::Discard) {
        return MTLStoreActionDontCare;
    }
    return MTLStoreActionStore;
}

void setViewportImpl(
    id<MTLRenderCommandEncoder> commandEncoder, const Viewport& viewportIn)
{
    POMDOG_ASSERT(viewportIn.width > 0);
    POMDOG_ASSERT(viewportIn.height > 0);
    POMDOG_ASSERT(commandEncoder != nullptr);

    // NOTE: The MinDepth and MaxDepth must be between 0.0 and 1.0, respectively.
    // Please see https://developer.apple.com/documentation/metal/mtlrendercommandencoder/1515527-setviewport
    POMDOG_ASSERT((0.0f <= viewportIn.minDepth) && (viewportIn.minDepth <= 1.0f));
    POMDOG_ASSERT((0.0f <= viewportIn.maxDepth) && (viewportIn.maxDepth <= 1.0f));

    MTLViewport viewport;
    viewport.originX = viewportIn.topLeftX;
    viewport.originY = viewportIn.topLeftY;
    viewport.width = viewportIn.width;
    viewport.height = viewportIn.height;
    viewport.znear = static_cast<double>(viewportIn.minDepth);
    viewport.zfar = static_cast<double>(viewportIn.maxDepth);
    [commandEncoder setViewport:viewport];
}

void setScissorRectImpl(
    id<MTLRenderCommandEncoder> commandEncoder, const Rect2D& rectangle)
{
    POMDOG_ASSERT(rectangle.width >= 0);
    POMDOG_ASSERT(rectangle.height >= 0);
    POMDOG_ASSERT(commandEncoder != nullptr);

    MTLScissorRect rect;
    rect.x = rectangle.x;
    rect.y = rectangle.y;
    rect.width = rectangle.width;
    rect.height = rectangle.height;
    [commandEncoder setScissorRect:rect];
}

#if defined(POMDOG_DEBUG_BUILD)
void checkUnbindingRenderTargetsError(
    const std::vector<std::weak_ptr<Texture>>& renderTargets,
    const std::vector<std::weak_ptr<Texture>>& textures)
{
    for (auto& renderTarget : renderTargets) {
        for (auto& texture : textures) {
            if (!renderTarget.expired() && !texture.expired()) {
                POMDOG_ASSERT(renderTarget.lock() != texture.lock());
            }
        }
    }
}
#endif

} // namespace

GraphicsContextMetal::GraphicsContextMetal(
    id<MTLDevice> nativeDevice,
    [[maybe_unused]] const PresentationParameters& presentationParameters)
{
    POMDOG_ASSERT(nativeDevice != nullptr);

#if defined(POMDOG_DEBUG_BUILD)
    backBufferFormat_ = presentationParameters.backBufferFormat;
    backBufferDepthFormat_ = presentationParameters.depthStencilFormat;
#endif

    // NOTE: The max number of command buffers in flight.
    //       Pomdog's metal renderer uses triple buffering.
    constexpr NSUInteger inflightBufferCount = 3;

    // NOTE: Create semaphore for Metal
    inflightSemaphore_ = dispatch_semaphore_create(inflightBufferCount);

    // NOTE: Create a new command queue
    commandQueue_ = [nativeDevice newCommandQueue];

#if defined(POMDOG_DEBUG_BUILD)
    const auto graphicsCapbilities = getCapabilities();

    POMDOG_ASSERT(graphicsCapbilities.SamplerSlotCount > 0);
    weakTextures_.resize(graphicsCapbilities.SamplerSlotCount);
#endif
}

GraphicsContextMetal::~GraphicsContextMetal() = default;

GraphicsCapabilities
GraphicsContextMetal::getCapabilities() const noexcept
{
    // NOTE: For more information, please see:
    // https://developer.apple.com/library/ios/documentation/Miscellaneous/Conceptual/MetalProgrammingGuide/MetalFeatureSetTables/MetalFeatureSetTables.html
    GraphicsCapabilities caps = {};
    caps.ConstantBufferSlotCount = 31;
    caps.SamplerSlotCount = 16;
    return caps;
}

void GraphicsContextMetal::beginFrame()
{
    POMDOG_ASSERT(framePendingWork_ == nullptr);

    // NOTE: The frame takes its in-flight slot before it writes any dynamic
    // buffer. With three slots, the two frames that may still be in flight use
    // the other two per-frame buffer copies.
    dispatch_semaphore_wait(inflightSemaphore_, DISPATCH_TIME_FOREVER);
    framePendingWork_ = std::make_shared<std::atomic<i32>>(1);
}

void GraphicsContextMetal::endFrame()
{
    POMDOG_ASSERT(framePendingWork_ != nullptr);

    // NOTE: Release the frame's own count. The slot returns here when the frame
    // committed no command buffer, or the GPU has already completed them all.
    if (framePendingWork_->fetch_sub(1) == 1) {
        dispatch_semaphore_signal(inflightSemaphore_);
    }
    framePendingWork_ = nullptr;
}

void GraphicsContextMetal::setMTKView(MTKView* view)
{
    POMDOG_ASSERT(view != nullptr);
    targetView_ = view;
}

void GraphicsContextMetal::executeCommandLists(
    std::span<std::shared_ptr<CommandListImmediate>> commandLists)
{
    POMDOG_ASSERT(commandQueue_ != nullptr);
    POMDOG_ASSERT(targetView_ != nullptr);
    POMDOG_ASSERT(commandBuffer_ == nullptr);
    POMDOG_ASSERT(commandEncoder_ == nullptr);

    // NOTE: Create a new command buffer for each renderpass to the current drawable
    commandBuffer_ = [commandQueue_ commandBuffer];
    commandBuffer_.label = @"PomdogCommand";

    // NOTE: A command buffer committed outside beginFrame() / endFrame(), such
    // as during Game::initialize(), takes an in-flight slot of its own.
    auto pendingWork = framePendingWork_;
    if (pendingWork == nullptr) {
        dispatch_semaphore_wait(inflightSemaphore_, DISPATCH_TIME_FOREVER);
        pendingWork = std::make_shared<std::atomic<i32>>(0);
    }
    pendingWork->fetch_add(1);

    // NOTE: The last of the frame's work to finish returns its in-flight slot.
    dispatch_semaphore_t semaphore = inflightSemaphore_;
    [commandBuffer_ addCompletedHandler:^(id<MTLCommandBuffer> buffer) {
        if (pendingWork->fetch_sub(1) == 1) {
            dispatch_semaphore_signal(semaphore);
        }
    }];

    POMDOG_ASSERT(commandBuffer_ != nullptr);

    // NOTE: Skip rendering when the graphics device is lost.
    const bool skipRender = (targetView_.currentDrawable.texture.pixelFormat == MTLPixelFormatInvalid);

    if (!skipRender) {
        for (auto& commandList : commandLists) {
            POMDOG_ASSERT(commandList);
            commandList->executeImmediate(*this);
        }
    }

    POMDOG_ASSERT(commandEncoder_ == nullptr);
    POMDOG_ASSERT(commandBuffer_ != nullptr);

    if (auto drawable = targetView_.currentDrawable; drawable != nullptr) {
        // Schedule a present once the framebuffer is complete using the current drawable
        [commandBuffer_ presentDrawable:static_cast<id<CAMetalDrawable> _Nonnull>(drawable)];
    }

    // Finalize rendering here & push the command buffer to the GPU
    [commandBuffer_ commit];
    commandBuffer_ = nullptr;
}

void GraphicsContextMetal::present()
{
    // NOTE: commandBuffer::commit() has already been called at GraphicsContextMetal::ExecuteCommandLists().
}

void GraphicsContextMetal::draw(
    u32 vertexCount,
    u32 startVertexLocation)
{
    POMDOG_ASSERT(commandEncoder_ != nullptr);
    POMDOG_ASSERT(vertexCount > 0);

#if defined(POMDOG_DEBUG_BUILD)
    checkUnbindingRenderTargetsError(weakRenderTargets_, weakTextures_);
#endif

    [commandEncoder_ drawPrimitives:primitiveType_
                        vertexStart:startVertexLocation
                        vertexCount:vertexCount];
}

void GraphicsContextMetal::drawIndexed(
    u32 indexCount,
    u32 startIndexLocation)
{
    POMDOG_ASSERT(commandEncoder_ != nullptr);
    POMDOG_ASSERT(indexCount > 0);

#if defined(POMDOG_DEBUG_BUILD)
    checkUnbindingRenderTargetsError(weakRenderTargets_, weakTextures_);
#endif
    const auto indexBufferOffset = startIndexLocation * toIndexByteSize(indexType_);

    [commandEncoder_ drawIndexedPrimitives:primitiveType_
                                indexCount:indexCount
                                 indexType:indexType_
                               indexBuffer:indexBuffer_
                         indexBufferOffset:indexBufferOffset];
}

void GraphicsContextMetal::drawInstanced(
    u32 vertexCountPerInstance,
    u32 instanceCount,
    u32 startVertexLocation,
    u32 startInstanceLocation)
{
    POMDOG_ASSERT(commandEncoder_ != nullptr);
    POMDOG_ASSERT(vertexCountPerInstance > 0);
    POMDOG_ASSERT(instanceCount > 0);

#if defined(POMDOG_DEBUG_BUILD)
    checkUnbindingRenderTargetsError(weakRenderTargets_, weakTextures_);
#endif

    [commandEncoder_ drawPrimitives:primitiveType_
                        vertexStart:startVertexLocation
                        vertexCount:vertexCountPerInstance
                      instanceCount:instanceCount
                       baseInstance:startInstanceLocation];
}

void GraphicsContextMetal::drawIndexedInstanced(
    u32 indexCountPerInstance,
    u32 instanceCount,
    u32 startIndexLocation,
    u32 startInstanceLocation)
{
    POMDOG_ASSERT(commandEncoder_ != nullptr);
    POMDOG_ASSERT(indexCountPerInstance > 0);
    POMDOG_ASSERT(instanceCount > 0);

#if defined(POMDOG_DEBUG_BUILD)
    checkUnbindingRenderTargetsError(weakRenderTargets_, weakTextures_);
#endif
    const auto indexBufferOffset = startIndexLocation * toIndexByteSize(indexType_);

    [commandEncoder_ drawIndexedPrimitives:primitiveType_
                                indexCount:indexCountPerInstance
                                 indexType:indexType_
                               indexBuffer:indexBuffer_
                         indexBufferOffset:indexBufferOffset
                             instanceCount:instanceCount
                                baseVertex:0
                              baseInstance:startInstanceLocation];
}

void GraphicsContextMetal::setViewport(const Viewport& viewport)
{
    POMDOG_ASSERT(commandEncoder_ != nullptr);
    setViewportImpl(commandEncoder_, viewport);
}

void GraphicsContextMetal::setScissorRect(const Rect2D& scissorRect)
{
    POMDOG_ASSERT(commandEncoder_ != nullptr);
    POMDOG_ASSERT(RenderPassHelper::isScissorRectInsideAttachment(scissorRect, renderPassWidth_, renderPassHeight_));
    setScissorRectImpl(commandEncoder_, scissorRect);
}

void GraphicsContextMetal::setBlendFactor(const Vector4& blendFactor)
{
    POMDOG_ASSERT(commandEncoder_ != nullptr);
    [commandEncoder_ setBlendColorRed:blendFactor.x green:blendFactor.y blue:blendFactor.z alpha:blendFactor.w];
}

void GraphicsContextMetal::setVertexBuffer(
    u32 index,
    const std::shared_ptr<VertexBuffer>& vertexBuffer,
    u32 offset)
{
    POMDOG_ASSERT(index >= 0);
    POMDOG_ASSERT(vertexBuffer != nullptr);
    POMDOG_ASSERT(vertexBuffer->getBuffer() != nullptr);
    POMDOG_ASSERT((offset % 256) == 0);

    const auto nativeVertexBuffer = static_down_cast<BufferMetal>(vertexBuffer->getBuffer());
    POMDOG_ASSERT(nativeVertexBuffer != nullptr);
    POMDOG_ASSERT(nativeVertexBuffer->getBuffer() != nullptr);

    const auto slotIndex = index + VertexBufferSlotOffset;
    POMDOG_ASSERT(slotIndex < MaxVertexBufferSlotCount);

    [commandEncoder_ setVertexBuffer:nativeVertexBuffer->getBuffer()
                              offset:offset
                             atIndex:slotIndex];
}

void GraphicsContextMetal::setIndexBuffer(const std::shared_ptr<IndexBuffer>& indexBufferIn)
{
    POMDOG_ASSERT(indexBufferIn != nullptr);

    const auto nativeIndexBuffer = static_down_cast<BufferMetal>(indexBufferIn->getBuffer());
    POMDOG_ASSERT(nativeIndexBuffer != nullptr);

    indexType_ = toMTLIndexType(indexBufferIn->getElementSize());
    indexBuffer_ = nativeIndexBuffer->getBuffer();
}

void GraphicsContextMetal::setPipelineState(const std::shared_ptr<PipelineState>& pipelineState)
{
    POMDOG_ASSERT(pipelineState != nullptr);

    const auto nativePipelineState = static_down_cast<PipelineStateMetal>(pipelineState.get());
    POMDOG_ASSERT(nativePipelineState != nullptr);

    primitiveType_ = nativePipelineState->getPrimitiveType();

#if defined(POMDOG_DEBUG_BUILD)
    // NOTE: Metal rejects a pipeline whose attachment formats differ from the render
    // pass, but reports it only while Metal API validation is enabled.
    POMDOG_ASSERT(nativePipelineState->getAttachmentFormats() == renderPassFormats_);
#endif

    POMDOG_ASSERT(commandEncoder_ != nullptr);
    nativePipelineState->apply(commandEncoder_);
}

void GraphicsContextMetal::setConstantBuffer(
    u32 index,
    const std::shared_ptr<Buffer>& constantBufferIn,
    u32 offset,
    [[maybe_unused]] u32 sizeInBytes)
{
    POMDOG_ASSERT(index >= 0);
    POMDOG_ASSERT(constantBufferIn);
    POMDOG_ASSERT(offset >= 0);
    POMDOG_ASSERT(sizeInBytes > 0);

#if defined(POMDOG_DEBUG_BUILD)
    static const auto capabilities = getCapabilities();
    POMDOG_ASSERT(index < static_cast<u32>(capabilities.ConstantBufferSlotCount));
#endif

    const auto constantBuffer = static_down_cast<BufferMetal>(constantBufferIn.get());
    POMDOG_ASSERT(constantBuffer != nullptr);

    POMDOG_ASSERT(constantBuffer->getBuffer() != nullptr);
    [commandEncoder_ setVertexBuffer:constantBuffer->getBuffer()
                              offset:offset
                             atIndex:index];
    [commandEncoder_ setFragmentBuffer:constantBuffer->getBuffer()
                                offset:offset
                               atIndex:index];
}

void GraphicsContextMetal::setSampler(u32 index, const std::shared_ptr<SamplerState>& sampler)
{
    POMDOG_ASSERT(sampler != nullptr);
    POMDOG_ASSERT(index >= 0);

    const auto samplerStateMetal = static_down_cast<SamplerStateMetal>(sampler.get());
    POMDOG_ASSERT(samplerStateMetal != nullptr);
    POMDOG_ASSERT(samplerStateMetal->getSamplerState() != nullptr);

    POMDOG_ASSERT(commandEncoder_ != nullptr);
    [commandEncoder_ setVertexSamplerState:samplerStateMetal->getSamplerState() atIndex:index];
    [commandEncoder_ setFragmentSamplerState:samplerStateMetal->getSamplerState() atIndex:index];
}

void GraphicsContextMetal::setTexture(u32 index)
{
    POMDOG_ASSERT(index >= 0);
    POMDOG_ASSERT(commandEncoder_ != nullptr);

#if defined(POMDOG_DEBUG_BUILD)
    POMDOG_ASSERT(!weakTextures_.empty());
    POMDOG_ASSERT(index < static_cast<u32>(weakTextures_.size()));
    weakTextures_[index].reset();
#endif

    [commandEncoder_ setVertexTexture:nullptr
                              atIndex:index];
    [commandEncoder_ setFragmentTexture:nullptr atIndex:index];
}

void GraphicsContextMetal::setTexture(u32 index, const std::shared_ptr<gpu::Texture>& textureIn)
{
    POMDOG_ASSERT(index >= 0);
    POMDOG_ASSERT(textureIn);

#if defined(POMDOG_DEBUG_BUILD)
    POMDOG_ASSERT(!weakTextures_.empty());
    POMDOG_ASSERT(index < static_cast<u32>(weakTextures_.size()));
    weakTextures_[index] = textureIn;
#endif

    id<MTLTexture> nativeTexture = nullptr;

    const auto usage = textureIn->getUsage();
    if (hasFlag(usage, TextureUsage::Sampled)) {
        const auto textureMetal = static_down_cast<Texture2DMetal>(textureIn.get());
        POMDOG_ASSERT(textureMetal != nullptr);
        POMDOG_ASSERT(textureMetal->getTexture() != nullptr);
        nativeTexture = textureMetal->getTexture();
    }
    else if (hasFlag(usage, TextureUsage::RenderTarget)) {
        const auto renderTargetMetal = static_down_cast<RenderTarget2DMetal>(textureIn.get());
        POMDOG_ASSERT(renderTargetMetal != nullptr);
        POMDOG_ASSERT(renderTargetMetal->getTexture() != nullptr);
        nativeTexture = renderTargetMetal->getTexture();
    }
    else {
        POMDOG_ASSERT(false);
    }

    POMDOG_ASSERT(commandEncoder_ != nullptr);
    [commandEncoder_ setVertexTexture:nativeTexture atIndex:index];
    [commandEncoder_ setFragmentTexture:nativeTexture atIndex:index];
}

void GraphicsContextMetal::beginRenderPass(const RenderPass& renderPass)
{
#if defined(POMDOG_DEBUG_BUILD)
    // NOTE: A new encoder starts without bound textures, so forget those of the last pass.
    for (auto& texture : weakTextures_) {
        texture.reset();
    }
    weakRenderTargets_.clear();
    for (const auto& attachment : renderPass.colorAttachments) {
        weakRenderTargets_.push_back(attachment.texture);
    }
    renderPassFormats_ = {};
#endif

    MTLRenderPassDescriptor* renderPassDescriptor = [[MTLRenderPassDescriptor alloc] init];
    POMDOG_ASSERT(renderPassDescriptor != nullptr);

    const auto& firstColor = renderPass.colorAttachments.front();
    POMDOG_ASSERT(firstColor.texture != nullptr);
    const bool useBackBuffer = isBackBuffer(firstColor.texture.get());

    const auto setColorAttachment = [&](NSUInteger index, id<MTLTexture> texture, const ColorAttachment& attachment) {
        auto* nativeAttachment = renderPassDescriptor.colorAttachments[index];
        nativeAttachment.texture = texture;
        nativeAttachment.loadAction = toMTLLoadAction(attachment.loadOp);
        nativeAttachment.storeAction = toMTLStoreAction(attachment.storeOp);
        nativeAttachment.clearColor = toMTLClearColor(attachment.clearValue);
    };

    if (useBackBuffer) {
        setColorAttachment(0, targetView_.currentDrawable.texture, firstColor);
#if defined(POMDOG_DEBUG_BUILD)
        renderPassFormats_.colors[0] = backBufferFormat_;
        renderPassFormats_.colorCount = 1;
#endif
    }
    else {
        NSUInteger index = 0;
        for (const auto& attachment : renderPass.colorAttachments) {
            if (attachment.texture == nullptr) {
                break;
            }
            const auto renderTargetMetal = static_down_cast<RenderTarget2DMetal>(attachment.texture.get());
            POMDOG_ASSERT(renderTargetMetal != nullptr);
            setColorAttachment(index, renderTargetMetal->getTexture(), attachment);
#if defined(POMDOG_DEBUG_BUILD)
            POMDOG_ASSERT(attachment.texture->getWidth() == firstColor.texture->getWidth());
            POMDOG_ASSERT(attachment.texture->getHeight() == firstColor.texture->getHeight());
            renderPassFormats_.colors[index] = renderTargetMetal->getFormat();
            ++renderPassFormats_.colorCount;
#endif
            ++index;
        }
    }

    if (const auto& attachment = renderPass.depthStencilAttachment; attachment.has_value()) {
        POMDOG_ASSERT(useBackBuffer == isBackBufferDepthStencil(attachment->texture.get()));
        auto* depthAttachment = renderPassDescriptor.depthAttachment;
        auto* stencilAttachment = renderPassDescriptor.stencilAttachment;

        if (useBackBuffer) {
            auto* backBufferPass = targetView_.currentRenderPassDescriptor;
            depthAttachment.texture = backBufferPass.depthAttachment.texture;
            stencilAttachment.texture = backBufferPass.stencilAttachment.texture;
#if defined(POMDOG_DEBUG_BUILD)
            renderPassFormats_.depthStencil = backBufferDepthFormat_;
#endif
        }
        else {
            const auto depthStencilBuffer = static_down_cast<DepthStencilBufferMetal>(attachment->texture.get());
            POMDOG_ASSERT(depthStencilBuffer != nullptr);
            const auto texture = depthStencilBuffer->getTexture();
            depthAttachment.texture = texture;

            switch (texture.pixelFormat) {
            case MTLPixelFormatStencil8:
            case MTLPixelFormatX24_Stencil8:
            case MTLPixelFormatX32_Stencil8:
            case MTLPixelFormatDepth24Unorm_Stencil8:
            case MTLPixelFormatDepth32Float_Stencil8:
                stencilAttachment.texture = texture;
                break;
            default:
                break;
            }
#if defined(POMDOG_DEBUG_BUILD)
            POMDOG_ASSERT(depthStencilBuffer->getWidth() == firstColor.texture->getWidth());
            POMDOG_ASSERT(depthStencilBuffer->getHeight() == firstColor.texture->getHeight());
            renderPassFormats_.depthStencil = depthStencilBuffer->getFormat();
#endif
        }

        if (depthAttachment.texture != nullptr) {
            depthAttachment.loadAction = toMTLLoadAction(attachment->depthLoadOp);
            depthAttachment.storeAction = toMTLStoreAction(attachment->depthStoreOp);
            depthAttachment.clearDepth = static_cast<double>(attachment->depthClearValue);
        }
        if (stencilAttachment.texture != nullptr) {
            stencilAttachment.loadAction = toMTLLoadAction(attachment->stencilLoadOp);
            stencilAttachment.storeAction = toMTLStoreAction(attachment->stencilStoreOp);
            stencilAttachment.clearStencil = attachment->stencilClearValue;
        }
    }

#if defined(POMDOG_DEBUG_BUILD)
    // NOTE: Metal validates scissor rectangles against the texture it renders to,
    // which is the drawable rather than the back buffer object in the pass.
    renderPassWidth_ = static_cast<i32>(renderPassDescriptor.colorAttachments[0].texture.width);
    renderPassHeight_ = static_cast<i32>(renderPassDescriptor.colorAttachments[0].texture.height);
#endif

    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(commandEncoder_ == nullptr);

    // NOTE: Create a render command encoder so we can render into something
    commandEncoder_ = [commandBuffer_ renderCommandEncoderWithDescriptor:renderPassDescriptor];
    commandEncoder_.label = @"PomdogRenderEncoder";
    [commandEncoder_ pushDebugGroup:@"PomdogDraw"];

    [commandEncoder_ setFrontFacingWinding:MTLWindingClockwise];

    // NOTE: A new encoder starts with a viewport and scissor rectangle that cover
    // the entire attachment, which is the default for a pass without them.
    if (renderPass.viewport) {
        setViewportImpl(commandEncoder_, *renderPass.viewport);
    }
    if (renderPass.scissorRect) {
        POMDOG_ASSERT(RenderPassHelper::isScissorRectInsideAttachment(*renderPass.scissorRect, renderPassWidth_, renderPassHeight_));
        setScissorRectImpl(commandEncoder_, *renderPass.scissorRect);
    }
}

void GraphicsContextMetal::endRenderPass()
{
    POMDOG_ASSERT(commandEncoder_ != nullptr);

    indexBuffer_ = nullptr;

    if (commandEncoder_ != nullptr) {
        // NOTE: We're done encoding commands
        [commandEncoder_ popDebugGroup];
        [commandEncoder_ endEncoding];
        commandEncoder_ = nullptr;
    }
}

} // namespace pomdog::gpu::detail::metal
