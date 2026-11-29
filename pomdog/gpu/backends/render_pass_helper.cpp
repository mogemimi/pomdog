// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/gpu/backends/render_pass_helper.h"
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

} // namespace pomdog::gpu::detail::RenderPassHelper
