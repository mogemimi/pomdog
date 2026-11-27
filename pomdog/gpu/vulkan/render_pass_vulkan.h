// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/types.h"
#include "pomdog/gpu/vulkan/prerequisites_vulkan.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <array>
#include <span>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::gpu::detail::vulkan {

/// Describes an attachment's format, load and store operations, and image layouts at pass boundaries.
struct RenderPassAttachmentVulkan final {
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkAttachmentLoadOp loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    VkAttachmentStoreOp storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkAttachmentLoadOp stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    VkAttachmentStoreOp stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    VkImageLayout initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    bool operator==(const RenderPassAttachmentVulkan&) const noexcept = default;
};

/// Lists color attachments in slot order, followed by an optional depth-stencil attachment.
/// Uses VK_FORMAT_UNDEFINED in depthStencil.format to omit depth and stencil.
struct RenderPassDescVulkan final {
    std::array<RenderPassAttachmentVulkan, 8> colors = {};
    RenderPassAttachmentVulkan depthStencil;
    u32 colorCount = 0;

    bool operator==(const RenderPassDescVulkan&) const noexcept = default;
};

/// Returns whether a pipeline created for one render pass description can draw in a render pass created from the other.
/// Vulkan requires matching attachment counts and formats; load and store operations and layouts may differ.
[[nodiscard]] bool
isCompatibleRenderPass(const RenderPassDescVulkan& a, const RenderPassDescVulkan& b) noexcept;

/// Creates a single-subpass graphics render pass with dependencies for reusing and sampling attachments.
[[nodiscard]] VkResult
createRenderPass(
    VkDevice device,
    const RenderPassDescVulkan& desc,
    VkRenderPass& renderPass) noexcept;

/// Creates a single-layer framebuffer from image views in the render pass's attachment order.
[[nodiscard]] VkResult
createFramebuffer(
    VkDevice device,
    VkRenderPass renderPass,
    VkExtent2D extent,
    std::span<const VkImageView> views,
    VkFramebuffer& framebuffer) noexcept;

} // namespace pomdog::gpu::detail::vulkan
