// Copyright mogemimi. Distributed under the MIT license.

#pragma once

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

} // namespace pomdog::gpu::detail::RenderPassHelper
