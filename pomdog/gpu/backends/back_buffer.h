// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/basic/types.h"
#include "pomdog/gpu/depth_stencil_buffer.h"
#include "pomdog/gpu/pixel_format.h"
#include "pomdog/gpu/render_target2d.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <cstddef>
#include <memory>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::gpu {
class Texture;
struct PresentationParameters;
} // namespace pomdog::gpu

namespace pomdog::gpu::detail {

/// BackBufferRenderTarget2D stands for the back buffer in render passes.
///
/// A backend resolves it to the drawable, swap chain image, or default framebuffer of the
/// current frame when a pass begins, so one object serves every frame. It cannot be sampled or
/// read back.
class BackBufferRenderTarget2D final : public RenderTarget2D {
private:
    i32 width_ = 0;
    i32 height_ = 0;
    PixelFormat format_ = PixelFormat::Invalid;

public:
    BackBufferRenderTarget2D() noexcept;
    BackBufferRenderTarget2D(const BackBufferRenderTarget2D&) = delete;
    BackBufferRenderTarget2D& operator=(const BackBufferRenderTarget2D&) = delete;

    ~BackBufferRenderTarget2D() override;

    /// Gets the width of the back buffer, in pixels.
    [[nodiscard]] i32
    getWidth() const noexcept override;

    /// Gets the height of the back buffer, in pixels.
    [[nodiscard]] i32
    getHeight() const noexcept override;

    /// Gets the format of the back buffer.
    [[nodiscard]] PixelFormat
    getFormat() const noexcept override;

    /// Gets the mipmap level count, which is always one.
    [[nodiscard]] i32
    getLevelCount() const noexcept override;

    /// Gets the size of the back buffer.
    [[nodiscard]] Rect2D
    getBounds() const noexcept override;

    /// Fails an assertion, because the back buffer cannot be read back.
    void getData(void* result, std::size_t offsetInBytes, std::size_t sizeInBytes) const override;

    /// Sets the size of the back buffer, in pixels.
    void setSize(i32 width, i32 height) noexcept;

    /// Sets the format of the back buffer.
    void setFormat(PixelFormat format) noexcept;
};

/// BackBufferDepthStencilBuffer stands for the depth-stencil buffer that a backend keeps with
/// the back buffer.
class BackBufferDepthStencilBuffer final : public DepthStencilBuffer {
private:
    i32 width_ = 0;
    i32 height_ = 0;
    PixelFormat format_ = PixelFormat::Invalid;

public:
    BackBufferDepthStencilBuffer() noexcept;
    BackBufferDepthStencilBuffer(const BackBufferDepthStencilBuffer&) = delete;
    BackBufferDepthStencilBuffer& operator=(const BackBufferDepthStencilBuffer&) = delete;

    ~BackBufferDepthStencilBuffer() override;

    /// Gets the width of the depth-stencil buffer, in pixels.
    [[nodiscard]] i32
    getWidth() const noexcept override;

    /// Gets the height of the depth-stencil buffer, in pixels.
    [[nodiscard]] i32
    getHeight() const noexcept override;

    /// Gets the format of the depth-stencil buffer.
    [[nodiscard]] PixelFormat
    getFormat() const noexcept override;

    /// Gets the size of the depth-stencil buffer.
    [[nodiscard]] Rect2D
    getBounds() const noexcept override;

    /// Sets the size of the depth-stencil buffer, in pixels.
    void setSize(i32 width, i32 height) noexcept;

    /// Sets the format of the depth-stencil buffer.
    void setFormat(PixelFormat format) noexcept;
};

/// BackBufferAttachments holds the objects that GraphicsDevice::getBackBuffer() and
/// GraphicsDevice::getBackBufferDepthStencil() return.
///
/// The objects keep their identity across window resizes, so callers can hold them.
class BackBufferAttachments final {
private:
    std::shared_ptr<BackBufferRenderTarget2D> renderTarget_;
    std::shared_ptr<BackBufferDepthStencilBuffer> depthStencil_;

public:
    /// Configures the objects for the size and formats of presentationParameters.
    ///
    /// Call it when the presentation parameters change, such as when the window
    /// resizes. The first call creates the objects, and later calls keep them.
    /// The depth-stencil buffer is null when presentationParameters has no
    /// depth-stencil format.
    void configure(const PresentationParameters& presentationParameters);

    /// Returns the back buffer.
    [[nodiscard]] std::shared_ptr<RenderTarget2D>
    getRenderTarget() const noexcept;

    /// Returns the back buffer's depth-stencil buffer, or null when there is none.
    [[nodiscard]] std::shared_ptr<DepthStencilBuffer>
    getDepthStencil() const noexcept;
};

/// Returns whether texture is the back buffer that GraphicsDevice::getBackBuffer() returns.
[[nodiscard]] bool
isBackBuffer(const Texture* texture) noexcept;

/// Returns whether texture is the depth-stencil buffer that
/// GraphicsDevice::getBackBufferDepthStencil() returns.
[[nodiscard]] bool
isBackBufferDepthStencil(const Texture* texture) noexcept;

} // namespace pomdog::gpu::detail
