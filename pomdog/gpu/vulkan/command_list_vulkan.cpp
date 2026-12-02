// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/gpu/vulkan/command_list_vulkan.h"
#include "pomdog/gpu/backends/back_buffer.h"
#include "pomdog/gpu/backends/render_pass_helper.h"
#include "pomdog/gpu/constant_buffer.h"
#include "pomdog/gpu/index_buffer.h"
#include "pomdog/gpu/index_format.h"
#include "pomdog/gpu/pipeline_state.h"
#include "pomdog/gpu/render_pass.h"
#include "pomdog/gpu/render_target2d.h"
#include "pomdog/gpu/sampler_state.h"
#include "pomdog/gpu/texture2d.h"
#include "pomdog/gpu/vertex_buffer.h"
#include "pomdog/gpu/viewport.h"
#include "pomdog/gpu/vulkan/buffer_vulkan.h"
#include "pomdog/gpu/vulkan/depth_stencil_buffer_vulkan.h"
#include "pomdog/gpu/vulkan/pipeline_state_vulkan.h"
#include "pomdog/gpu/vulkan/render_target2d_vulkan.h"
#include "pomdog/gpu/vulkan/sampler_state_vulkan.h"
#include "pomdog/gpu/vulkan/swap_chain_vulkan.h"
#include "pomdog/gpu/vulkan/texture2d_vulkan.h"
#include "pomdog/gpu/vulkan/vulkan_format_helper.h"
#include "pomdog/math/color.h"
#include "pomdog/math/rect2d.h"
#include "pomdog/math/vector4.h"
#include "pomdog/utility/assert.h"
#include "pomdog/utility/string_format.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <vector>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::gpu::detail::vulkan {
namespace {

[[nodiscard]] VkIndexType
toVkIndexType(IndexFormat format) noexcept
{
    switch (format) {
    case IndexFormat::UInt16:
        return VK_INDEX_TYPE_UINT16;
    case IndexFormat::UInt32:
        return VK_INDEX_TYPE_UINT32;
    }
    return VK_INDEX_TYPE_UINT32;
}

[[nodiscard]] VkAttachmentLoadOp
toVkLoadOp(AttachmentLoadOp operation, bool initialized) noexcept
{
    switch (operation) {
    case AttachmentLoadOp::Load:
        // NOTE: An image in the undefined layout has no contents to load yet.
        if (!initialized) {
            return VK_ATTACHMENT_LOAD_OP_CLEAR;
        }
        return VK_ATTACHMENT_LOAD_OP_LOAD;
    case AttachmentLoadOp::Clear:
        return VK_ATTACHMENT_LOAD_OP_CLEAR;
    case AttachmentLoadOp::Discard:
        return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    }
    return VK_ATTACHMENT_LOAD_OP_LOAD;
}

[[nodiscard]] VkAttachmentStoreOp
toVkStoreOp(AttachmentStoreOp operation) noexcept
{
    if (operation == AttachmentStoreOp::Discard) {
        return VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    return VK_ATTACHMENT_STORE_OP_STORE;
}

[[nodiscard]] RenderPassAttachmentVulkan
makeColorAttachment(const ColorAttachment& attachment, VkFormat format, VkImageLayout layout, bool initialized) noexcept
{
    RenderPassAttachmentVulkan result;
    result.format = format;
    result.loadOp = toVkLoadOp(attachment.loadOp, initialized);
    result.storeOp = toVkStoreOp(attachment.storeOp);
    if (result.loadOp == VK_ATTACHMENT_LOAD_OP_LOAD) {
        result.initialLayout = layout;
    }
    result.finalLayout = layout;
    return result;
}

[[nodiscard]] RenderPassAttachmentVulkan
makeDepthStencilAttachment(const DepthStencilAttachment& attachment, VkFormat format, bool initialized) noexcept
{
    RenderPassAttachmentVulkan result;
    result.format = format;
    result.loadOp = toVkLoadOp(attachment.depthLoadOp, initialized);
    result.storeOp = toVkStoreOp(attachment.depthStoreOp);

    if ((format == VK_FORMAT_D24_UNORM_S8_UINT) || (format == VK_FORMAT_D32_SFLOAT_S8_UINT)) {
        result.stencilLoadOp = toVkLoadOp(attachment.stencilLoadOp, initialized);
        result.stencilStoreOp = toVkStoreOp(attachment.stencilStoreOp);
    }

    result.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    if ((result.loadOp == VK_ATTACHMENT_LOAD_OP_LOAD) || (result.stencilLoadOp == VK_ATTACHMENT_LOAD_OP_LOAD)) {
        result.initialLayout = result.finalLayout;
    }
    return result;
}

#if defined(POMDOG_DEBUG_BUILD)
void checkPipelineAttachmentFormats(
    const PipelineStateVulkan* pipelineState,
    const RenderPassDescVulkan& renderPassDesc)
{
    POMDOG_ASSERT(pipelineState != nullptr);

    // NOTE: A pipeline can draw only in a render pass compatible with the one it was created for.
    POMDOG_ASSERT(isCompatibleRenderPass(pipelineState->getRenderPassDesc(), renderPassDesc));
}
#endif

} // namespace

CommandListVulkan::CommandListVulkan(
    ::VkDevice deviceIn,
    ::VkCommandPool commandPoolIn)
    : device_(deviceIn)
    , commandPool_(commandPoolIn)
    , commandBuffer_(nullptr)
    , descriptorPool_(nullptr)
    , indexType_(VK_INDEX_TYPE_UINT16)
    , isRecording_(false)
    , isInRenderPass_(false)
    , descriptorsDirty_(false)
{
    POMDOG_ASSERT(device_ != nullptr);
    POMDOG_ASSERT(commandPool_ != nullptr);

    VkCommandBufferAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = commandPool_;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;

    auto result = vkAllocateCommandBuffers(device_, &allocInfo, &commandBuffer_);
    if (result != VK_SUCCESS) {
        // NOTE: Failed to allocate command buffer
        commandBuffer_ = nullptr;
    }

    // NOTE: Create a descriptor pool for per-frame descriptor set allocation.
    // Each draw call allocates kDescriptorSetCount (2) descriptor sets.
    // A complex GUI can easily exceed 64 draw calls per frame due to scissor
    // rect changes and texture switches, so we need a large enough pool to
    // avoid silent allocation failures.
    std::array<VkDescriptorPoolSize, 2> poolSizes = {{
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kMaxConstantBufferSlots * 512},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxTextureSlots * 512},
    }};

    VkDescriptorPoolCreateInfo poolCreateInfo = {};
    poolCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolCreateInfo.maxSets = 1024;
    poolCreateInfo.poolSizeCount = static_cast<u32>(poolSizes.size());
    poolCreateInfo.pPoolSizes = poolSizes.data();

    result = vkCreateDescriptorPool(device_, &poolCreateInfo, nullptr, &descriptorPool_);
    if (result != VK_SUCCESS) {
        descriptorPool_ = nullptr;
    }
}

CommandListVulkan::~CommandListVulkan()
{
    if (commandBuffer_ != nullptr) {
        POMDOG_ASSERT(commandPool_ != nullptr);
        vkFreeCommandBuffers(device_, commandPool_, 1, &commandBuffer_);
    }
    for (const auto& cached : framebufferCache_) {
        vkDestroyFramebuffer(device_, cached.handle, nullptr);
    }
    for (const auto& cached : renderPassCache_) {
        vkDestroyRenderPass(device_, cached.handle, nullptr);
    }
    if (descriptorPool_ != nullptr) {
        POMDOG_ASSERT(device_ != nullptr);
        vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
    }
}

VkCommandBuffer CommandListVulkan::getCommandBuffer() const noexcept
{
    return commandBuffer_;
}

unsafe_ptr<const Error> CommandListVulkan::getFatalError() const noexcept
{
    return fatalError_.get();
}

bool CommandListVulkan::usesBackBuffer() const noexcept
{
    return usesBackBuffer_;
}

void CommandListVulkan::close()
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);

    if (isInRenderPass_) {
        endRenderPass();
    }

    if (isRecording_) {
        vkEndCommandBuffer(commandBuffer_);
        isRecording_ = false;
    }
}

void CommandListVulkan::reset()
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);

    vkResetCommandBuffer(commandBuffer_, 0);

    // NOTE: Keep offscreen framebuffers reusable through an intervening back-buffer submission.
    // Drop older entries after resetting the command buffer that could refer to them.
    for (auto& cached : framebufferCache_) {
        ++cached.resetsSinceUse;
    }
    std::erase_if(framebufferCache_, [this](const CachedFramebuffer& cached) {
        if (cached.resetsSinceUse <= kFramebufferRetentionResets) {
            return false;
        }
        vkDestroyFramebuffer(device_, cached.handle, nullptr);
        return true;
    });

    VkCommandBufferBeginInfo beginInfo = {};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    vkBeginCommandBuffer(commandBuffer_, &beginInfo);
    isRecording_ = true;
    isInRenderPass_ = false;
    isDiscarded_ = false;
    usesBackBuffer_ = false;
    isViewportEmpty_ = false;
    fatalError_.reset();
#if defined(POMDOG_DEBUG_BUILD)
    isInRenderPassScope_ = false;
#endif

    // NOTE: Reset descriptor pool for this frame
    if (descriptorPool_ != nullptr) {
        vkResetDescriptorPool(device_, descriptorPool_, 0);
    }

    clearBoundResources();
}

void CommandListVulkan::draw(
    u32 vertexCount,
    u32 startVertexLocation)
{
    if (isDiscarded_) {
        return;
    }

    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);
    POMDOG_ASSERT(isInRenderPassScope_);
#if defined(POMDOG_DEBUG_BUILD)
    checkPipelineAttachmentFormats(pipelineState_.get(), renderPassDesc_);
#endif
    if (isViewportEmpty_) {
        return;
    }

    flushDescriptorSets();

    vkCmdDraw(
        commandBuffer_,
        vertexCount,
        1, // instanceCount
        startVertexLocation,
        0); // firstInstance
}

void CommandListVulkan::drawIndexed(
    u32 indexCount,
    u32 startIndexLocation)
{
    if (isDiscarded_) {
        return;
    }

    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);
    POMDOG_ASSERT(isInRenderPassScope_);
#if defined(POMDOG_DEBUG_BUILD)
    checkPipelineAttachmentFormats(pipelineState_.get(), renderPassDesc_);
#endif
    if (isViewportEmpty_) {
        return;
    }

    flushDescriptorSets();

    vkCmdDrawIndexed(
        commandBuffer_,
        indexCount,
        1, // instanceCount
        startIndexLocation,
        0,  // vertexOffset
        0); // firstInstance
}

void CommandListVulkan::drawInstanced(
    u32 vertexCountPerInstance,
    u32 instanceCount,
    u32 startVertexLocation,
    u32 startInstanceLocation)
{
    if (isDiscarded_) {
        return;
    }

    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);
    POMDOG_ASSERT(isInRenderPassScope_);
#if defined(POMDOG_DEBUG_BUILD)
    checkPipelineAttachmentFormats(pipelineState_.get(), renderPassDesc_);
#endif
    if (isViewportEmpty_) {
        return;
    }

    flushDescriptorSets();

    vkCmdDraw(
        commandBuffer_,
        vertexCountPerInstance,
        instanceCount,
        startVertexLocation,
        startInstanceLocation);
}

void CommandListVulkan::drawIndexedInstanced(
    u32 indexCountPerInstance,
    u32 instanceCount,
    u32 startIndexLocation,
    u32 startInstanceLocation)
{
    if (isDiscarded_) {
        return;
    }

    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);
    POMDOG_ASSERT(isInRenderPassScope_);
#if defined(POMDOG_DEBUG_BUILD)
    checkPipelineAttachmentFormats(pipelineState_.get(), renderPassDesc_);
#endif
    if (isViewportEmpty_) {
        return;
    }

    flushDescriptorSets();

    vkCmdDrawIndexed(
        commandBuffer_,
        indexCountPerInstance,
        instanceCount,
        startIndexLocation,
        0, // vertexOffset
        startInstanceLocation);
}

VkResult CommandListVulkan::getOrCreateRenderPass(const RenderPassDescVulkan& desc, VkRenderPass& renderPass)
{
    for (const auto& cached : renderPassCache_) {
        if (cached.desc == desc) {
            renderPass = cached.handle;
            return VK_SUCCESS;
        }
    }

    const auto result = createRenderPass(device_, desc, renderPass);
    if (result == VK_SUCCESS) {
        renderPassCache_.push_back({desc, renderPass});
    }
    return result;
}

VkResult CommandListVulkan::getOrCreateFramebuffer(
    VkRenderPass renderPass,
    VkExtent2D extent,
    const std::array<std::shared_ptr<Texture>, 9>& attachments,
    std::span<const VkImageView> views,
    VkFramebuffer& framebuffer)
{
    for (auto& cached : framebufferCache_) {
        if (cached.attachments == attachments) {
            // NOTE: Load/store variants are compatible with the same framebuffer.
            cached.resetsSinceUse = 0;
            framebuffer = cached.handle;
            return VK_SUCCESS;
        }
    }

    const auto result = createFramebuffer(device_, renderPass, extent, views, framebuffer);
    if (result == VK_SUCCESS) {
        framebufferCache_.push_back({attachments, framebuffer});
    }
    return result;
}

void CommandListVulkan::beginRenderPass(RenderPass renderPass)
{
    // NOTE: Depth-only passes are not supported yet, so slot zero needs a texture.
    POMDOG_ASSERT(renderPass.colorAttachments.front().texture != nullptr);
    POMDOG_ASSERT(!renderPass.depthStencilAttachment.has_value() || (renderPass.depthStencilAttachment->texture != nullptr));
    POMDOG_ASSERT(!renderPass.depthStencilAttachment.has_value() || RenderPassHelper::isDepthClearValueInRange(renderPass.depthStencilAttachment->depthClearValue));

    // NOTE: Color attachments after the first null texture are ignored.
    POMDOG_ASSERT(RenderPassHelper::hasContiguousColorAttachments(renderPass));
    POMDOG_ASSERT(RenderPassHelper::hasValidBackBufferAttachments(renderPass));
    POMDOG_ASSERT(!renderPass.viewport.has_value() || ((renderPass.viewport->width >= 0) && (renderPass.viewport->height >= 0)));

    if (isInRenderPass_) {
        endRenderPass();
    }
#if defined(POMDOG_DEBUG_BUILD)
    isInRenderPassScope_ = true;
#endif

    if (isDiscarded_) {
        return;
    }

    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);

    if ((swapChain_ != nullptr) && (swapChain_->isOutOfDate() || (swapChain_->getFatalError() != nullptr))) {
        isDiscarded_ = true;
        return;
    }

    const bool useBackBuffer = isBackBuffer(renderPass.colorAttachments.front().texture.get());
    const auto& depthStencilAttachment = renderPass.depthStencilAttachment;
    POMDOG_ASSERT(!depthStencilAttachment.has_value() || (useBackBuffer == isBackBufferDepthStencil(depthStencilAttachment->texture.get())));

    RenderPassDescVulkan desc;
    VkExtent2D extent = {};
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    bool depthInitialized = true;
    std::array<std::shared_ptr<Texture>, 9> attachments;
    std::array<VkImageView, 9> views = {};

    if (useBackBuffer) {
        if (swapChain_ == nullptr) {
            fatalError_ = errors::make("a Vulkan back buffer render pass requires a swap chain");
            isDiscarded_ = true;
            return;
        }
        const auto acquireResult = swapChain_->acquireNextImage();
        if ((acquireResult != VK_SUCCESS) && (acquireResult != VK_SUBOPTIMAL_KHR)) {
            isDiscarded_ = true;
            return;
        }

        extent = swapChain_->getExtent();
        desc.colorCount = 1;
        desc.colors[0] = makeColorAttachment(
            renderPass.colorAttachments.front(), swapChain_->getSurfaceFormat(),
            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, swapChain_->isCurrentImageInitialized());
        if (depthStencilAttachment.has_value()) {
            depthFormat = swapChain_->getDepthFormat();
            depthInitialized = swapChain_->isDepthInitialized();
        }
    }
    else {
        for (const auto& color : renderPass.colorAttachments) {
            if (color.texture == nullptr) {
                break;
            }
            const auto* renderTarget = dynamic_cast<RenderTarget2DVulkan*>(color.texture.get());
            POMDOG_ASSERT(renderTarget != nullptr);
            const VkExtent2D targetExtent = {
                static_cast<u32>(renderTarget->getWidth()),
                static_cast<u32>(renderTarget->getHeight()),
            };
            if (desc.colorCount == 0) {
                extent = targetExtent;
            }
            else if ((extent.width != targetExtent.width) || (extent.height != targetExtent.height)) {
                fatalError_ = errors::make("Vulkan render pass color attachments must have the same dimensions");
                isDiscarded_ = true;
                return;
            }

            const auto index = desc.colorCount;
            ++desc.colorCount;
            desc.colors[index] = makeColorAttachment(
                color, toSurfaceFormat(renderTarget->getFormat()), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true);
            attachments[index] = color.texture;
            views[index] = renderTarget->getAttachmentView();
        }

        if (depthStencilAttachment.has_value()) {
            const auto* depthStencil = dynamic_cast<DepthStencilBufferVulkan*>(depthStencilAttachment->texture.get());
            POMDOG_ASSERT(depthStencil != nullptr);
            if ((extent.width != static_cast<u32>(depthStencil->getWidth())) ||
                (extent.height != static_cast<u32>(depthStencil->getHeight()))) {
                fatalError_ = errors::make("Vulkan render pass depth and color attachments must have the same dimensions");
                isDiscarded_ = true;
                return;
            }

            depthFormat = depthStencil->getVkFormat();
            attachments[desc.colorCount] = depthStencilAttachment->texture;
            views[desc.colorCount] = depthStencil->getImageView();
        }
    }

    const bool hasDepthStencil = (depthFormat != VK_FORMAT_UNDEFINED);
    if (hasDepthStencil) {
        desc.depthStencil = makeDepthStencilAttachment(*depthStencilAttachment, depthFormat, depthInitialized);
    }

    VkRenderPass nativeRenderPass = nullptr;
    if (const auto result = getOrCreateRenderPass(desc, nativeRenderPass); result != VK_SUCCESS) {
        fatalError_ = errors::make(pomdog::format("vkCreateRenderPass() failed with error code: {}", static_cast<i32>(result)));
        isDiscarded_ = true;
        return;
    }

    const u32 attachmentCount = desc.colorCount + (hasDepthStencil ? 1u : 0u);
    VkFramebuffer framebuffer = nullptr;
    const auto framebufferResult = useBackBuffer
                                       ? swapChain_->getCurrentFramebuffer(nativeRenderPass, hasDepthStencil, framebuffer)
                                       : getOrCreateFramebuffer(nativeRenderPass, extent, attachments, std::span{views}.first(attachmentCount), framebuffer);
    if (framebufferResult != VK_SUCCESS) {
        fatalError_ = errors::make(pomdog::format("vkCreateFramebuffer() failed with error code: {}", static_cast<i32>(framebufferResult)));
        isDiscarded_ = true;
        return;
    }

    std::array<VkClearValue, 9> clearValues = {};
    for (u32 index = 0; index < desc.colorCount; ++index) {
        const auto& color = renderPass.colorAttachments[index].clearValue;
        VkClearColorValue clearColor = {{color.x, color.y, color.z, color.w}};
        clearValues[index].color = clearColor;
    }
    if (hasDepthStencil) {
        clearValues[desc.colorCount].depthStencil.depth = depthStencilAttachment->depthClearValue;
        clearValues[desc.colorCount].depthStencil.stencil = depthStencilAttachment->stencilClearValue;
    }

    VkRenderPassBeginInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    info.renderPass = nativeRenderPass;
    info.framebuffer = framebuffer;
    info.renderArea.extent = extent;
    info.clearValueCount = attachmentCount;
    info.pClearValues = clearValues.data();
    vkCmdBeginRenderPass(commandBuffer_, &info, VK_SUBPASS_CONTENTS_INLINE);
    isInRenderPass_ = true;

#if defined(POMDOG_DEBUG_BUILD)
    renderPassDesc_ = desc;
    renderPassExtent_ = extent;
#endif

    if (useBackBuffer) {
        usesBackBuffer_ = true;
        swapChain_->markCurrentImageInitialized();
        if (hasDepthStencil) {
            swapChain_->markDepthInitialized();
        }
    }

    // NOTE: Each pass starts with a viewport and scissor rectangle that cover the
    // entire attachment unless the caller supplies them, as Metal and WebGPU do.
    const Rect2D bounds{0, 0, static_cast<i32>(extent.width), static_cast<i32>(extent.height)};
    setViewport(renderPass.viewport.value_or(Viewport{bounds}));
    setScissorRect(renderPass.scissorRect.value_or(bounds));
}

void CommandListVulkan::endRenderPass()
{
    if (isInRenderPass_) {
        vkCmdEndRenderPass(commandBuffer_);
        isInRenderPass_ = false;
    }
#if defined(POMDOG_DEBUG_BUILD)
    isInRenderPassScope_ = false;
#endif
}

void CommandListVulkan::setViewport(const Viewport& viewportIn)
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);

    POMDOG_ASSERT(isInRenderPassScope_);

    POMDOG_ASSERT((viewportIn.width >= 0) && (viewportIn.height >= 0));

    if (isDiscarded_) {
        return;
    }

    // NOTE: Vulkan rejects a viewport with zero width or height, which draws
    // nothing, so skip the draws until the next viewport instead.
    isViewportEmpty_ = (viewportIn.width == 0) || (viewportIn.height == 0);
    if (isViewportEmpty_) {
        return;
    }

    VkViewport viewport = {};
    viewport.x = static_cast<f32>(viewportIn.topLeftX);
    viewport.y = static_cast<f32>(viewportIn.topLeftY + viewportIn.height);
    viewport.width = static_cast<f32>(viewportIn.width);
    viewport.height = -static_cast<f32>(viewportIn.height);
    viewport.minDepth = viewportIn.minDepth;
    viewport.maxDepth = viewportIn.maxDepth;

    vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
}

void CommandListVulkan::setScissorRect(const Rect2D& rect)
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);

    POMDOG_ASSERT(isInRenderPassScope_);

    if (isDiscarded_) {
        return;
    }

    // NOTE: Vulkan accepts a scissor rectangle outside the render area, but
    // drawing there is undefined.
    POMDOG_ASSERT(RenderPassHelper::isScissorRectInsideAttachment(
        rect, static_cast<i32>(renderPassExtent_.width), static_cast<i32>(renderPassExtent_.height)));

    VkRect2D scissor = {};
    scissor.offset.x = rect.x;
    scissor.offset.y = rect.y;
    scissor.extent.width = static_cast<u32>(rect.width);
    scissor.extent.height = static_cast<u32>(rect.height);

    vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
}

void CommandListVulkan::setBlendFactor(const Vector4& blendFactor)
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);
    POMDOG_ASSERT(isInRenderPassScope_);

    const f32 constants[4] = {
        blendFactor.x,
        blendFactor.y,
        blendFactor.z,
        blendFactor.w,
    };

    vkCmdSetBlendConstants(commandBuffer_, constants);
}

void CommandListVulkan::setVertexBuffer(
    u32 index,
    const std::shared_ptr<VertexBuffer>& vertexBuffer)
{
    setVertexBuffer(index, vertexBuffer, 0);
}

void CommandListVulkan::setVertexBuffer(
    u32 index,
    const std::shared_ptr<VertexBuffer>& vertexBuffer,
    u32 offset)
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);
    POMDOG_ASSERT(isInRenderPassScope_);
    POMDOG_ASSERT(vertexBuffer != nullptr);

    auto nativeBuffer = dynamic_cast<BufferVulkan*>(vertexBuffer->getBuffer());
    POMDOG_ASSERT(nativeBuffer != nullptr);

    VkBuffer buffers[] = {nativeBuffer->getBuffer()};
    VkDeviceSize offsets[] = {static_cast<VkDeviceSize>(offset)};

    vkCmdBindVertexBuffers(
        commandBuffer_,
        index,
        1,
        buffers,
        offsets);
}

void CommandListVulkan::setIndexBuffer(
    const std::shared_ptr<IndexBuffer>& indexBuffer)
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);
    POMDOG_ASSERT(isInRenderPassScope_);
    POMDOG_ASSERT(indexBuffer != nullptr);

    auto nativeBuffer = dynamic_cast<BufferVulkan*>(indexBuffer->getBuffer());
    POMDOG_ASSERT(nativeBuffer != nullptr);

    indexType_ = toVkIndexType(indexBuffer->getElementSize());

    vkCmdBindIndexBuffer(
        commandBuffer_,
        nativeBuffer->getBuffer(),
        0, // offset
        indexType_);
}

void CommandListVulkan::setPipelineState(
    const std::shared_ptr<PipelineState>& pipelineState)
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);
    POMDOG_ASSERT(isInRenderPassScope_);
    POMDOG_ASSERT(pipelineState != nullptr);

    pipelineState_ = std::dynamic_pointer_cast<PipelineStateVulkan>(pipelineState);
    POMDOG_ASSERT(pipelineState_ != nullptr);

    vkCmdBindPipeline(
        commandBuffer_,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipelineState_->getPipeline());

    descriptorsDirty_ = true;
}

void CommandListVulkan::setConstantBuffer(
    u32 index,
    const std::shared_ptr<ConstantBuffer>& constantBuffer)
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);
    POMDOG_ASSERT(isInRenderPassScope_);
    POMDOG_ASSERT(constantBuffer != nullptr);
    POMDOG_ASSERT(index < kMaxConstantBufferSlots);

    auto* nativeBuffer = dynamic_cast<BufferVulkan*>(constantBuffer->getBuffer());
    POMDOG_ASSERT(nativeBuffer != nullptr);

    boundConstantBuffers_[index] = BoundBuffer{
        nativeBuffer->getBuffer(),
        0,
        static_cast<VkDeviceSize>(constantBuffer->getSizeInBytes()),
    };
    descriptorsDirty_ = true;
}

void CommandListVulkan::setConstantBuffer(
    u32 index,
    const std::shared_ptr<ConstantBuffer>& constantBuffer,
    u32 offset)
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isRecording_);
    POMDOG_ASSERT(isInRenderPassScope_);
    POMDOG_ASSERT(constantBuffer != nullptr);
    POMDOG_ASSERT(index < kMaxConstantBufferSlots);

    auto* nativeBuffer = dynamic_cast<BufferVulkan*>(constantBuffer->getBuffer());
    POMDOG_ASSERT(nativeBuffer != nullptr);

    const auto bufferSize = static_cast<VkDeviceSize>(constantBuffer->getSizeInBytes());
    const auto byteOffset = static_cast<VkDeviceSize>(offset);

    boundConstantBuffers_[index] = BoundBuffer{
        nativeBuffer->getBuffer(),
        byteOffset,
        bufferSize - byteOffset,
    };
    descriptorsDirty_ = true;
}

void CommandListVulkan::setTexture(u32 index)
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isInRenderPassScope_);
    POMDOG_ASSERT(index < kMaxTextureSlots);

    boundTextures_[index] = nullptr;
    descriptorsDirty_ = true;
}

void CommandListVulkan::setTexture(
    u32 index,
    const std::shared_ptr<gpu::Texture>& texture)
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isInRenderPassScope_);
    POMDOG_ASSERT(texture != nullptr);
    POMDOG_ASSERT(index < kMaxTextureSlots);

    if (auto* tex2d = dynamic_cast<Texture2DVulkan*>(texture.get())) {
        boundTextures_[index] = tex2d->getImageView();
    }
    else if (auto* rt = dynamic_cast<RenderTarget2DVulkan*>(texture.get())) {
        boundTextures_[index] = rt->getImageView();
    }
    descriptorsDirty_ = true;
}

void CommandListVulkan::setSamplerState(
    u32 index,
    const std::shared_ptr<SamplerState>& samplerState)
{
    POMDOG_ASSERT(commandBuffer_ != nullptr);
    POMDOG_ASSERT(isInRenderPassScope_);
    POMDOG_ASSERT(samplerState != nullptr);
    POMDOG_ASSERT(index < kMaxTextureSlots);

    auto* sampler = dynamic_cast<SamplerStateVulkan*>(samplerState.get());
    POMDOG_ASSERT(sampler != nullptr);

    boundSamplers_[index] = sampler->getSamplerState();
    descriptorsDirty_ = true;
}

void CommandListVulkan::flushDescriptorSets()
{
    if (!descriptorsDirty_ || pipelineState_ == nullptr || descriptorPool_ == nullptr) {
        return;
    }
    descriptorsDirty_ = false;

    const auto& setLayouts = pipelineState_->getDescriptorSetLayouts();

    VkDescriptorSetAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descriptorPool_;
    allocInfo.descriptorSetCount = PipelineStateVulkan::kDescriptorSetCount;
    allocInfo.pSetLayouts = setLayouts.data();

    std::array<VkDescriptorSet, PipelineStateVulkan::kDescriptorSetCount> sets = {};
    auto result = vkAllocateDescriptorSets(device_, &allocInfo, sets.data());
    if (result != VK_SUCCESS) {
        return;
    }

    // Write descriptors
    std::array<VkDescriptorBufferInfo, kMaxConstantBufferSlots> bufferInfos = {};
    std::array<VkDescriptorImageInfo, kMaxTextureSlots> imageInfos = {};
    std::array<VkWriteDescriptorSet, kMaxConstantBufferSlots + kMaxTextureSlots> writes = {};
    u32 writeCount = 0;

    for (u32 i = 0; i < kMaxConstantBufferSlots; ++i) {
        if (boundConstantBuffers_[i].has_value()) {
            auto& info = bufferInfos[i];
            info.buffer = boundConstantBuffers_[i]->buffer;
            info.offset = boundConstantBuffers_[i]->offset;
            info.range = boundConstantBuffers_[i]->range;

            auto& w = writes[writeCount++];
            w = {};
            w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet = sets[0];
            w.dstBinding = i;
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            w.pBufferInfo = &info;
        }
    }

    for (u32 i = 0; i < kMaxTextureSlots; ++i) {
        if (boundTextures_[i] != nullptr && boundSamplers_[i] != nullptr) {
            auto& info = imageInfos[i];
            info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            info.imageView = boundTextures_[i];
            info.sampler = boundSamplers_[i];

            auto& w = writes[writeCount++];
            w = {};
            w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet = sets[1];
            w.dstBinding = i;
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w.pImageInfo = &info;
        }
    }

    if (writeCount > 0) {
        vkUpdateDescriptorSets(device_, writeCount, writes.data(), 0, nullptr);
    }

    vkCmdBindDescriptorSets(
        commandBuffer_,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipelineState_->getPipelineLayout(),
        0,
        static_cast<u32>(sets.size()),
        sets.data(),
        0, nullptr);
}

void CommandListVulkan::clearBoundResources()
{
    for (auto& cb : boundConstantBuffers_) {
        cb.reset();
    }
    boundTextures_.fill(nullptr);
    boundSamplers_.fill(nullptr);
    pipelineState_.reset();
    descriptorsDirty_ = false;
}

void CommandListVulkan::setSwapChain(unsafe_ptr<SwapChainVulkan> swapChain) noexcept
{
    swapChain_ = swapChain;
}

} // namespace pomdog::gpu::detail::vulkan
