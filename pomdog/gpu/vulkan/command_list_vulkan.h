// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/basic/types.h"
#include "pomdog/gpu/command_list.h"
#include "pomdog/gpu/vulkan/prerequisites_vulkan.h"
#include "pomdog/gpu/vulkan/render_pass_vulkan.h"
#include "pomdog/memory/unsafe_ptr.h"
#include "pomdog/utility/errors.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <array>
#include <memory>
#include <optional>
#include <vector>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::gpu::detail::vulkan {
class PipelineStateVulkan;
class SwapChainVulkan;
} // namespace pomdog::gpu::detail::vulkan

namespace pomdog::gpu::detail::vulkan {

class CommandListVulkan final : public CommandList {
private:
    static constexpr u32 kMaxConstantBufferSlots = 4;
    static constexpr u32 kMaxTextureSlots = 4;
    static constexpr u32 kFramebufferRetentionResets = 2;

    /// Describes the byte range referenced by a uniform buffer descriptor.
    struct BoundBuffer final {
        VkBuffer buffer = nullptr;
        VkDeviceSize offset = 0;
        VkDeviceSize range = 0;
    };

    /// Associates a native render pass with the full attachment description used for cache lookup.
    struct CachedRenderPass final {
        RenderPassDescVulkan desc;
        VkRenderPass handle = nullptr;
    };

    /// Keeps the offscreen attachments alive and tracks resets since the framebuffer was last used.
    struct CachedFramebuffer final {
        std::array<std::shared_ptr<Texture>, 9> attachments;
        VkFramebuffer handle = nullptr;
        u32 resetsSinceUse = 0;
    };

    ::VkDevice device_ = nullptr;
    ::VkCommandPool commandPool_ = nullptr;
    ::VkCommandBuffer commandBuffer_ = nullptr;
    ::VkDescriptorPool descriptorPool_ = nullptr;
    std::shared_ptr<PipelineStateVulkan> pipelineState_;
    unsafe_ptr<SwapChainVulkan> swapChain_ = nullptr;
    std::array<std::optional<BoundBuffer>, kMaxConstantBufferSlots> boundConstantBuffers_;
    std::array<VkImageView, kMaxTextureSlots> boundTextures_ = {};
    std::array<VkSampler, kMaxTextureSlots> boundSamplers_ = {};
    std::vector<CachedRenderPass> renderPassCache_;
    std::vector<CachedFramebuffer> framebufferCache_;
    std::unique_ptr<Error> fatalError_;

    ::VkIndexType indexType_ = {};
    bool isRecording_ = false;
    bool isInRenderPass_ = false;
    bool isDiscarded_ = false;
    bool descriptorsDirty_ = false;
    bool usesBackBuffer_ = false;

    /// True while the viewport has zero width or height, which draws nothing.
    bool isViewportEmpty_ = false;
#if defined(POMDOG_DEBUG_BUILD)
    RenderPassDescVulkan renderPassDesc_ = {};
    VkExtent2D renderPassExtent_ = {};

    /// True between beginRenderPass() and endRenderPass(), even for a discarded pass.
    bool isInRenderPassScope_ = false;
#endif

    void flushDescriptorSets();
    void clearBoundResources();

    /// Gets or creates a render pass keyed by attachment formats, operations, and layouts.
    [[nodiscard]] VkResult
    getOrCreateRenderPass(const RenderPassDescVulkan& desc, VkRenderPass& renderPass);

    /// Gets or creates an offscreen framebuffer keyed by its attachments.
    /// Compatible load and store variants share the same framebuffer.
    [[nodiscard]] VkResult
    getOrCreateFramebuffer(
        VkRenderPass renderPass,
        VkExtent2D extent,
        const std::array<std::shared_ptr<Texture>, 9>& attachments,
        std::span<const VkImageView> views,
        VkFramebuffer& framebuffer);

public:
    CommandListVulkan() = delete;

    CommandListVulkan(
        ::VkDevice device,
        ::VkCommandPool commandPool);

    ~CommandListVulkan() override;

    /// Gets the underlying Vulkan command buffer.
    [[nodiscard]] ::VkCommandBuffer
    getCommandBuffer() const noexcept;

    /// Returns the error that prevents this command list from being submitted.
    [[nodiscard]] unsafe_ptr<const Error>
    getFatalError() const noexcept;

    /// Returns whether the recorded commands render to the acquired back buffer.
    [[nodiscard]] bool
    usesBackBuffer() const noexcept;

    /// Declares that recording to the command list is completed.
    void close() override;

    /// Clears the graphics commands.
    void reset() override;

    /// Draws the specified non-indexed primitives.
    void draw(
        u32 vertexCount,
        u32 startVertexLocation) override;

    /// Draws the specified indexed primitives.
    void drawIndexed(
        u32 indexCount,
        u32 startIndexLocation) override;

    /// Draws the specified instanced primitives.
    void drawInstanced(
        u32 vertexCountPerInstance,
        u32 instanceCount,
        u32 startVertexLocation,
        u32 startInstanceLocation) override;

    /// Draws the specified indexed, instanced primitives.
    void drawIndexedInstanced(
        u32 indexCountPerInstance,
        u32 instanceCount,
        u32 startIndexLocation,
        u32 startInstanceLocation) override;

    /// Begins a new render pass.
    ///
    /// While the swap chain is out of date or unusable, such as after an image
    /// cannot be acquired, skips render passes and draws until reset().
    void beginRenderPass(RenderPass renderPass) override;

    /// Ends the current render pass.
    void endRenderPass() override;

    /// Sets the viewport dynamically to the rasterizer stage.
    void setViewport(const Viewport& viewport) override;

    /// Sets the scissor rectangle dynamically for a scissor test.
    void setScissorRect(const Rect2D& scissorRect) override;

    /// Sets the constant blend color and alpha values.
    void setBlendFactor(const Vector4& blendFactor) override;

    /// Sets a vertex buffer.
    void setVertexBuffer(u32 index, const std::shared_ptr<VertexBuffer>& vertexBuffer) override;

    /// Sets a vertex buffer.
    void setVertexBuffer(
        u32 index,
        const std::shared_ptr<VertexBuffer>& vertexBuffer,
        u32 offset) override;

    /// Sets an index buffer.
    void setIndexBuffer(const std::shared_ptr<IndexBuffer>& indexBuffer) override;

    /// Sets a pipeline state.
    void setPipelineState(const std::shared_ptr<PipelineState>& pipelineState) override;

    /// Sets the swap chain for render pass operations.
    void setSwapChain(unsafe_ptr<SwapChainVulkan> swapChain) noexcept;

    /// Sets a constant buffer.
    void setConstantBuffer(u32 index, const std::shared_ptr<ConstantBuffer>& constantBuffer) override;

    /// Sets a constant buffer.
    void setConstantBuffer(
        u32 index,
        const std::shared_ptr<ConstantBuffer>& constantBuffer,
        u32 offset) override;

    /// Sets an empty texture to the specified slot.
    void setTexture(u32 index) override;

    /// Sets a texture to the specified slot.
    void setTexture(u32 index, const std::shared_ptr<gpu::Texture>& texture) override;

    /// Sets a sampler state to the specified slot.
    void setSamplerState(u32 index, const std::shared_ptr<SamplerState>& samplerState) override;
};

} // namespace pomdog::gpu::detail::vulkan
