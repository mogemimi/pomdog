// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/basic/export.h"
#include "pomdog/basic/types.h"
#include "pomdog/experimental/image_effects/image_effect_base.h"
#include "pomdog/experimental/image_effects/screen_quad.h"
#include "pomdog/math/rect2d.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <array>
#include <memory>
#include <vector>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::gpu {
class ConstantBuffer;
class DepthStencilBuffer;
class GraphicsDevice;
class RenderTarget2D;
enum class PixelFormat : u8;
} // namespace pomdog::gpu

namespace pomdog {
class Error;
} // namespace pomdog

namespace pomdog {

/// Manages a chain of post-processing image effects and renders them in sequence.
class POMDOG_EXPORT PostProcessCompositor final {
private:
    std::vector<std::shared_ptr<ImageEffectPreRenderable>> preRenderables_;
    std::vector<std::shared_ptr<ImageEffectBase>> imageEffects_;
    std::array<std::shared_ptr<gpu::RenderTarget2D>, 2> renderTargets_;
    std::shared_ptr<gpu::DepthStencilBuffer> depthStencilBuffer_;
    std::shared_ptr<gpu::RenderTarget2D> backBuffer_;
    std::shared_ptr<gpu::DepthStencilBuffer> backBufferDepthStencil_;
    std::shared_ptr<gpu::ConstantBuffer> constantBuffer_;
    ScreenQuad screenQuad_;
    Rect2D viewport_;
    f32 pixelRatio_ = 1.0f;

public:
    /// Initializes the compositor by creating GPU resources.
    [[nodiscard]] std::unique_ptr<Error>
    initialize(const std::shared_ptr<gpu::GraphicsDevice>& graphicsDevice);

    /// Sets the image effects to apply in order. An empty list turns post
    /// processing off: canSkipPostProcess() then returns true and draw() does
    /// nothing, so the caller draws the scene to the back buffer instead.
    void composite(
        std::vector<std::shared_ptr<ImageEffectBase>>&& imageEffects);

    /// Sets the image effects and pre-renderable effects to apply. An empty
    /// list of image effects turns post processing off, as in the overload
    /// above, and the pre-renderable effects then do not run either.
    void composite(
        std::vector<std::shared_ptr<ImageEffectBase>>&& imageEffects,
        std::vector<std::shared_ptr<ImageEffectPreRenderable>>&& preRenderableEffects);

    /// Updates the viewport size and recreates render targets.
    [[nodiscard]] std::unique_ptr<Error>
    setViewportSize(
        gpu::GraphicsDevice& graphicsDevice,
        int width,
        int height,
        gpu::PixelFormat depthFormat);

    /// Sets how many output pixels make up one pixel of the patterns that
    /// effects size in pixels, such as the RetroCrtEffect lines, the
    /// TrueCrtEffect mask stripes, and the ChromaticAberration fringes. The
    /// default of 1 sizes them in physical pixels, so they shrink on high-DPI
    /// displays. Pass GameWindow::getPixelRatio() to keep them the same size in
    /// logical pixels. Ratios below 1 count as 1, as a pattern cannot get
    /// thinner than a pixel.
    void setPixelRatio(f32 pixelRatio) noexcept;

    /// Draws the post-processing chain to the back buffer. Does nothing when
    /// canSkipPostProcess() returns true.
    void draw(
        gpu::CommandList& commandList,
        const std::shared_ptr<gpu::RenderTarget2D>& source);

    /// Returns true if there are no image effects to apply.
    bool canSkipPostProcess() const noexcept;

private:
    [[nodiscard]] std::unique_ptr<Error>
    buildRenderTargets(
        gpu::GraphicsDevice& graphicsDevice,
        int width,
        int height,
        gpu::PixelFormat surfaceFormat,
        gpu::PixelFormat depthFormat);

    void updateConstantBuffer();
};

} // namespace pomdog
