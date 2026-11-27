// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/gpu/vulkan/render_pass_vulkan.h"
#include "pomdog/utility/assert.h"

namespace pomdog::gpu::detail::vulkan {
namespace {

[[nodiscard]] VkAttachmentDescription
toVkAttachment(const RenderPassAttachmentVulkan& attachment) noexcept
{
    VkAttachmentDescription desc = {};
    desc.format = attachment.format;
    desc.samples = VK_SAMPLE_COUNT_1_BIT;
    desc.loadOp = attachment.loadOp;
    desc.storeOp = attachment.storeOp;
    desc.stencilLoadOp = attachment.stencilLoadOp;
    desc.stencilStoreOp = attachment.stencilStoreOp;
    desc.initialLayout = attachment.initialLayout;
    desc.finalLayout = attachment.finalLayout;
    return desc;
}

} // namespace

bool isCompatibleRenderPass(const RenderPassDescVulkan& a, const RenderPassDescVulkan& b) noexcept
{
    if (a.colorCount != b.colorCount) {
        return false;
    }
    for (u32 index = 0; index < a.colorCount; ++index) {
        if (a.colors[index].format != b.colors[index].format) {
            return false;
        }
    }
    return a.depthStencil.format == b.depthStencil.format;
}

VkResult createRenderPass(
    VkDevice device,
    const RenderPassDescVulkan& desc,
    VkRenderPass& renderPass) noexcept
{
    POMDOG_ASSERT(desc.colorCount <= desc.colors.size());

    std::array<VkAttachmentDescription, 9> attachments = {};
    std::array<VkAttachmentReference, 8> colorRefs = {};
    for (u32 index = 0; index < desc.colorCount; ++index) {
        attachments[index] = toVkAttachment(desc.colors[index]);
        colorRefs[index] = {index, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    }

    const bool hasDepthStencil = (desc.depthStencil.format != VK_FORMAT_UNDEFINED);
    u32 attachmentCount = desc.colorCount;
    VkAttachmentReference depthRef = {desc.colorCount, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass = {};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = desc.colorCount;
    subpass.pColorAttachments = colorRefs.data();

    VkPipelineStageFlags attachmentStages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkAccessFlags attachmentWrites = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkAccessFlags attachmentReads = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
    if (hasDepthStencil) {
        attachments[attachmentCount++] = toVkAttachment(desc.depthStencil);
        subpass.pDepthStencilAttachment = &depthRef;
        attachmentStages |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        attachmentWrites |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        attachmentReads |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    }

    // NOTE: A previous pass may have written or sampled these attachments.
    // Keep the dependencies identical for pipeline and framebuffer render passes.
    std::array<VkSubpassDependency, 2> dependencies = {};
    dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[0].dstSubpass = 0;
    dependencies[0].srcStageMask = attachmentStages | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dependencies[0].dstStageMask = attachmentStages;
    dependencies[0].srcAccessMask = attachmentWrites;
    dependencies[0].dstAccessMask = attachmentReads | attachmentWrites;

    dependencies[1].srcSubpass = 0;
    dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[1].srcStageMask = attachmentStages;
    dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | attachmentStages;
    dependencies[1].srcAccessMask = attachmentWrites;
    dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | attachmentReads | attachmentWrites;

    VkRenderPassCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    info.attachmentCount = attachmentCount;
    info.pAttachments = attachments.data();
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = static_cast<u32>(dependencies.size());
    info.pDependencies = dependencies.data();

    return vkCreateRenderPass(device, &info, nullptr, &renderPass);
}

VkResult createFramebuffer(
    VkDevice device,
    VkRenderPass renderPass,
    VkExtent2D extent,
    std::span<const VkImageView> views,
    VkFramebuffer& framebuffer) noexcept
{
    VkFramebufferCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    info.renderPass = renderPass;
    info.attachmentCount = static_cast<u32>(views.size());
    info.pAttachments = views.data();
    info.width = extent.width;
    info.height = extent.height;
    info.layers = 1;
    return vkCreateFramebuffer(device, &info, nullptr, &framebuffer);
}

} // namespace pomdog::gpu::detail::vulkan
