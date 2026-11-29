// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/gpu/backends/render_pass_helper.h"
#include "pomdog/gpu/backends/back_buffer.h"
#include "pomdog/gpu/render_pass.h"

namespace pomdog::gpu::detail::RenderPassHelper {

bool hasContiguousColorAttachments(const RenderPass& renderPass) noexcept
{
    bool ended = false;
    for (const auto& attachment : renderPass.colorAttachments) {
        if (attachment.texture == nullptr) {
            ended = true;
        }
        else if (ended) {
            return false;
        }
    }
    return true;
}

bool hasValidBackBufferAttachments(const RenderPass& renderPass) noexcept
{
    const auto& colors = renderPass.colorAttachments;
    for (std::size_t index = 1; index < colors.size(); ++index) {
        if (isBackBuffer(colors[index].texture.get())) {
            return false;
        }
    }

    const bool useBackBuffer = isBackBuffer(colors.front().texture.get());
    if (useBackBuffer && (colors[1].texture != nullptr)) {
        return false;
    }

    if (const auto& depthStencil = renderPass.depthStencilAttachment; depthStencil.has_value()) {
        return useBackBuffer == isBackBufferDepthStencil(depthStencil->texture.get());
    }
    return true;
}

} // namespace pomdog::gpu::detail::RenderPassHelper
