// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/basic/export.h"
#include "pomdog/basic/types.h"
#include "pomdog/gpu/viewport.h"
#include "pomdog/math/rect2d.h"
#include "pomdog/math/vector4.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <array>
#include <memory>
#include <optional>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::gpu {
class Texture;
} // namespace pomdog::gpu

namespace pomdog::gpu {

/// Selects how a render pass initializes the contents of an attachment when it begins.
enum class AttachmentLoadOp : u8 {
    /// Keeps the contents that an earlier pass stored.
    Load,

    /// Fills the entire attachment with its clear value, regardless of the viewport and scissor rectangle.
    Clear,

    /// Leaves the previous contents undefined. Write every pixel that the pass reads or stores.
    Discard,
};

/// Selects whether a render pass keeps the contents of an attachment when it ends.
enum class AttachmentStoreOp : u8 {
    /// Keeps the contents for later passes, sampling, or presentation.
    Store,

    /// Leaves the contents undefined after the pass.
    Discard,
};

/// ColorAttachment describes a color attachment of a render pass.
struct ColorAttachment final {
    /// The render target that the pass draws into, such as GraphicsDevice::getBackBuffer().
    /// A null texture ends the attachment list, and slot zero needs a texture.
    std::shared_ptr<Texture> texture = nullptr;

    /// How the pass initializes the attachment.
    AttachmentLoadOp loadOp = AttachmentLoadOp::Clear;

    /// Whether the pass keeps its result.
    AttachmentStoreOp storeOp = AttachmentStoreOp::Store;

    /// The color that AttachmentLoadOp::Clear writes.
    Vector4 clearValue = Vector4{0.0f, 0.0f, 0.0f, 0.0f};
};

/// DepthStencilAttachment describes the depth and stencil attachment of a render pass.
struct DepthStencilAttachment final {
    /// The depth-stencil buffer that the pass uses. GraphicsDevice::getBackBufferDepthStencil()
    /// goes only with GraphicsDevice::getBackBuffer(), and an offscreen buffer goes only with
    /// offscreen render targets.
    std::shared_ptr<Texture> texture = nullptr;

    /// How the pass initializes the depth aspect.
    AttachmentLoadOp depthLoadOp = AttachmentLoadOp::Clear;

    /// Whether the pass keeps the depth aspect.
    AttachmentStoreOp depthStoreOp = AttachmentStoreOp::Discard;

    /// The depth that AttachmentLoadOp::Clear writes, from 0 to 1.
    f32 depthClearValue = 1.0f;

    /// How the pass initializes the stencil aspect. Ignored for formats without stencil.
    AttachmentLoadOp stencilLoadOp = AttachmentLoadOp::Clear;

    /// Whether the pass keeps the stencil aspect. Ignored for formats without stencil.
    AttachmentStoreOp stencilStoreOp = AttachmentStoreOp::Discard;

    /// The stencil value that AttachmentLoadOp::Clear writes.
    u8 stencilClearValue = 0;
};

/// RenderPass describes the attachments of a rendering pass and their contents at its boundaries.
///
/// The attachment formats must match the formats of every pipeline that draws in the pass.
///
/// The default member initializers are a fallback for unset fields: they clear every
/// attachment, keep the color result, and discard depth and stencil.
struct POMDOG_EXPORT RenderPass final {
    /// Contiguous color attachments starting at slot zero. The back buffer is the only color
    /// attachment of its pass. Offscreen color and depth-stencil attachments must have the same size.
    std::array<ColorAttachment, 8> colorAttachments = {};

    /// The depth and stencil attachment, or nullopt for a pass without depth and stencil.
    std::optional<DepthStencilAttachment> depthStencilAttachment = std::nullopt;

    /// The viewport at the start of the pass, which draws nothing when it is empty. Covers the
    /// entire attachment when nullopt.
    std::optional<Viewport> viewport = std::nullopt;

    /// The scissor rectangle at the start of the pass, which must lie inside the attachment and
    /// may be empty. Covers the entire attachment when nullopt.
    std::optional<Rect2D> scissorRect = std::nullopt;
};

} // namespace pomdog::gpu
