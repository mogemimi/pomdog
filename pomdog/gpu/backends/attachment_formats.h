// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/basic/types.h"
#include "pomdog/gpu/pixel_format.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <array>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::gpu {
struct PipelineDesc;
} // namespace pomdog::gpu

namespace pomdog::gpu::detail {

/// AttachmentFormats lists the attachment formats that a pipeline and the render pass it draws in must share.
///
/// Metal and Vulkan reject a pipeline whose formats differ from the pass. Backends
/// compare these values in debug builds so that the mismatch also stops on
/// Direct3D 11 and OpenGL.
struct AttachmentFormats final {
    std::array<PixelFormat, 8> colors = {};
    u32 colorCount = 0;
    PixelFormat depthStencil = PixelFormat::Invalid;

    [[nodiscard]] bool
    operator==(const AttachmentFormats&) const noexcept = default;
};

/// Returns the attachment formats that a pipeline created from desc renders to.
[[nodiscard]] AttachmentFormats
makeAttachmentFormats(const PipelineDesc& desc) noexcept;

} // namespace pomdog::gpu::detail
