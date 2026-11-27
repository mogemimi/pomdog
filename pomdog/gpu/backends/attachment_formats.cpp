// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/gpu/backends/attachment_formats.h"
#include "pomdog/gpu/pipeline_desc.h"
#include "pomdog/utility/assert.h"

namespace pomdog::gpu::detail {

AttachmentFormats
makeAttachmentFormats(const PipelineDesc& desc) noexcept
{
    AttachmentFormats formats;
    POMDOG_ASSERT(desc.renderTargetViewFormats.size() <= formats.colors.size());
    for (const auto format : desc.renderTargetViewFormats) {
        if (formats.colorCount >= formats.colors.size()) {
            break;
        }
        formats.colors[formats.colorCount] = format;
        ++formats.colorCount;
    }
    formats.depthStencil = desc.depthStencilViewFormat;
    return formats;
}

} // namespace pomdog::gpu::detail
