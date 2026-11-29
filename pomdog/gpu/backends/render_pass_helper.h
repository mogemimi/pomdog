// Copyright mogemimi. Distributed under the MIT license.

#pragma once

namespace pomdog::gpu {
struct RenderPass;
} // namespace pomdog::gpu

namespace pomdog::gpu::detail::RenderPassHelper {

/// Returns whether every color attachment after the first null texture is also null.
///
/// Backends stop reading color attachments at the first null texture, so a texture
/// in a later slot would be ignored without notice. This includes the later slots
/// of a pass whose null slot zero selects the back buffer.
[[nodiscard]] bool
hasContiguousColorAttachments(const RenderPass& renderPass) noexcept;

} // namespace pomdog::gpu::detail::RenderPassHelper
