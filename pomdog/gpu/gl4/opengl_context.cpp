// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/gpu/gl4/opengl_context.h"

namespace pomdog::gpu::detail::gl4 {

OpenGLContext::~OpenGLContext() = default;

[[nodiscard]] bool
OpenGLContext::usesOffscreenBackBuffer() const noexcept
{
    return false;
}

} // namespace pomdog::gpu::detail::gl4
