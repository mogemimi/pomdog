// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/gpu/backends/back_buffer.h"
#include "pomdog/gpu/presentation_parameters.h"
#include "pomdog/math/rect2d.h"
#include "pomdog/utility/assert.h"

namespace pomdog::gpu::detail {

BackBufferRenderTarget2D::BackBufferRenderTarget2D() noexcept = default;

BackBufferRenderTarget2D::~BackBufferRenderTarget2D() = default;

i32 BackBufferRenderTarget2D::getWidth() const noexcept
{
    return width_;
}

i32 BackBufferRenderTarget2D::getHeight() const noexcept
{
    return height_;
}

PixelFormat BackBufferRenderTarget2D::getFormat() const noexcept
{
    return format_;
}

i32 BackBufferRenderTarget2D::getLevelCount() const noexcept
{
    return 1;
}

Rect2D BackBufferRenderTarget2D::getBounds() const noexcept
{
    return Rect2D{0, 0, width_, height_};
}

void BackBufferRenderTarget2D::getData(
    [[maybe_unused]] void* result,
    [[maybe_unused]] std::size_t offsetInBytes,
    [[maybe_unused]] std::size_t sizeInBytes) const
{
    // NOTE: The back buffer changes every frame and may not be readable, such as a
    // framebuffer-only Metal drawable. Render to a RenderTarget2D to read pixels.
    POMDOG_ASSERT(false && "the back buffer cannot be read back");
}

void BackBufferRenderTarget2D::setSize(i32 width, i32 height) noexcept
{
    width_ = width;
    height_ = height;
}

void BackBufferRenderTarget2D::setFormat(PixelFormat format) noexcept
{
    format_ = format;
}

BackBufferDepthStencilBuffer::BackBufferDepthStencilBuffer() noexcept = default;

BackBufferDepthStencilBuffer::~BackBufferDepthStencilBuffer() = default;

i32 BackBufferDepthStencilBuffer::getWidth() const noexcept
{
    return width_;
}

i32 BackBufferDepthStencilBuffer::getHeight() const noexcept
{
    return height_;
}

PixelFormat BackBufferDepthStencilBuffer::getFormat() const noexcept
{
    return format_;
}

Rect2D BackBufferDepthStencilBuffer::getBounds() const noexcept
{
    return Rect2D{0, 0, width_, height_};
}

void BackBufferDepthStencilBuffer::setSize(i32 width, i32 height) noexcept
{
    width_ = width;
    height_ = height;
}

void BackBufferDepthStencilBuffer::setFormat(PixelFormat format) noexcept
{
    format_ = format;
}

void BackBufferAttachments::configure(const PresentationParameters& presentationParameters)
{
    const auto width = presentationParameters.backBufferWidth;
    const auto height = presentationParameters.backBufferHeight;

    if (renderTarget_ == nullptr) {
        renderTarget_ = std::make_shared<BackBufferRenderTarget2D>();
    }
    renderTarget_->setSize(width, height);
    renderTarget_->setFormat(presentationParameters.backBufferFormat);

    if (presentationParameters.depthStencilFormat == PixelFormat::Invalid) {
        depthStencil_ = nullptr;
        return;
    }
    if (depthStencil_ == nullptr) {
        depthStencil_ = std::make_shared<BackBufferDepthStencilBuffer>();
    }
    depthStencil_->setSize(width, height);
    depthStencil_->setFormat(presentationParameters.depthStencilFormat);
}

std::shared_ptr<RenderTarget2D>
BackBufferAttachments::getRenderTarget() const noexcept
{
    return renderTarget_;
}

std::shared_ptr<DepthStencilBuffer>
BackBufferAttachments::getDepthStencil() const noexcept
{
    return depthStencil_;
}

bool isBackBuffer(const Texture* texture) noexcept
{
    return dynamic_cast<const BackBufferRenderTarget2D*>(texture) != nullptr;
}

bool isBackBufferDepthStencil(const Texture* texture) noexcept
{
    return dynamic_cast<const BackBufferDepthStencilBuffer*>(texture) != nullptr;
}

} // namespace pomdog::gpu::detail
