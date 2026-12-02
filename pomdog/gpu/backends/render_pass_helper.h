// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/types.h"

namespace pomdog {
class Rect2D;
} // namespace pomdog

namespace pomdog::gpu {
struct RenderPass;
} // namespace pomdog::gpu

namespace pomdog::gpu::detail::RenderPassHelper {

/// Returns whether every color attachment after the first null texture is also null.
///
/// Backends stop reading color attachments at the first null texture, so a texture
/// in a later slot would be ignored without notice.
[[nodiscard]] bool
hasContiguousColorAttachments(const RenderPass& renderPass) noexcept;

/// Returns whether renderPass uses the back buffer attachments in a way that every backend
/// can begin.
///
/// The back buffer must be the only color attachment, in slot zero. The back buffer's
/// depth-stencil buffer goes only with the back buffer, and the back buffer goes only with
/// that depth-stencil buffer or none, because OpenGL cannot mix the default framebuffer with
/// a framebuffer object.
[[nodiscard]] bool
hasValidBackBufferAttachments(const RenderPass& renderPass) noexcept;

/// Returns whether scissorRect has a non-negative origin and size and lies inside
/// an attachment of attachmentWidth by attachmentHeight physical pixels.
///
/// Metal and WebGPU reject a scissor rectangle outside the attachment, while
/// Direct3D 11, OpenGL, and Vulkan accept it. Backends check it in debug builds
/// so that the mistake also stops on them.
[[nodiscard]] bool
isScissorRectInsideAttachment(const Rect2D& scissorRect, i32 attachmentWidth, i32 attachmentHeight) noexcept;

/// Returns whether depthClearValue lies in [0, 1]. NaN does not.
///
/// Vulkan and WebGPU reject a depth clear value outside that range. Backends check it in
/// debug builds so that the mistake also stops on the others.
[[nodiscard]] bool
isDepthClearValueInRange(f32 depthClearValue) noexcept;

} // namespace pomdog::gpu::detail::RenderPassHelper
