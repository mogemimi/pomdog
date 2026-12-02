// Copyright mogemimi. Distributed under the MIT license.

#include "tests/testing/testing.h"
#include "pomdog/gpu/backends/back_buffer.h"
#include "pomdog/gpu/backends/render_pass_helper.h"
#include "pomdog/gpu/depth_stencil_buffer.h"
#include "pomdog/gpu/pixel_format.h"
#include "pomdog/gpu/presentation_parameters.h"
#include "pomdog/gpu/render_pass.h"
#include "pomdog/gpu/texture.h"
#include "pomdog/math/rect2d.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_TESTING_HEADERS_BEGIN
#include <doctest/doctest.h>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_TESTING_HEADERS_END

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <limits>
#include <memory>
#include <ostream>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

using pomdog::f32;
using pomdog::i32;
using pomdog::Rect2D;
using pomdog::gpu::ColorAttachment;
using pomdog::gpu::DepthStencilAttachment;
using pomdog::gpu::DepthStencilBuffer;
using pomdog::gpu::PixelFormat;
using pomdog::gpu::PresentationParameters;
using pomdog::gpu::RenderPass;
using pomdog::gpu::Texture;
using pomdog::gpu::TextureUsage;
using pomdog::gpu::detail::BackBufferAttachments;
namespace RenderPassHelper = pomdog::gpu::detail::RenderPassHelper;

namespace {

class FakeRenderTarget final : public Texture {
public:
    FakeRenderTarget() = default;
    FakeRenderTarget(const FakeRenderTarget&) = delete;
    FakeRenderTarget& operator=(const FakeRenderTarget&) = delete;

    [[nodiscard]] i32
    getWidth() const noexcept override
    {
        return 1;
    }

    [[nodiscard]] i32
    getHeight() const noexcept override
    {
        return 1;
    }

    [[nodiscard]] PixelFormat
    getFormat() const noexcept override
    {
        return PixelFormat::R8G8B8A8_UNorm;
    }

    [[nodiscard]] TextureUsage
    getUsage() const noexcept override
    {
        return TextureUsage::RenderTarget;
    }
};

class FakeDepthStencilBuffer final : public DepthStencilBuffer {
public:
    FakeDepthStencilBuffer() = default;
    FakeDepthStencilBuffer(const FakeDepthStencilBuffer&) = delete;
    FakeDepthStencilBuffer& operator=(const FakeDepthStencilBuffer&) = delete;

    [[nodiscard]] i32
    getWidth() const noexcept override
    {
        return 1;
    }

    [[nodiscard]] i32
    getHeight() const noexcept override
    {
        return 1;
    }

    [[nodiscard]] PixelFormat
    getFormat() const noexcept override
    {
        return PixelFormat::Depth24Stencil8;
    }

    [[nodiscard]] Rect2D
    getBounds() const noexcept override
    {
        return Rect2D{0, 0, 1, 1};
    }
};

[[nodiscard]] BackBufferAttachments
makeBackBufferAttachments()
{
    PresentationParameters presentationParameters = {};
    presentationParameters.backBufferWidth = 1;
    presentationParameters.backBufferHeight = 1;
    presentationParameters.backBufferFormat = PixelFormat::B8G8R8A8_UNorm;
    presentationParameters.depthStencilFormat = PixelFormat::Depth24Stencil8;

    BackBufferAttachments backBuffer;
    backBuffer.configure(presentationParameters);
    return backBuffer;
}

} // namespace

TEST_CASE("RenderPassHelper::hasContiguousColorAttachments")
{
    const auto a = std::make_shared<FakeRenderTarget>();
    const auto b = std::make_shared<FakeRenderTarget>();

    SUBCASE("no color attachments")
    {
        const RenderPass pass = {};
        REQUIRE(RenderPassHelper::hasContiguousColorAttachments(pass));
    }
    SUBCASE("offscreen targets from slot zero")
    {
        const RenderPass pass = {
            .colorAttachments = {
                ColorAttachment{.texture = a},
                ColorAttachment{.texture = b},
            },
        };
        REQUIRE(RenderPassHelper::hasContiguousColorAttachments(pass));
    }
    SUBCASE("all eight slots")
    {
        RenderPass pass = {};
        for (auto& attachment : pass.colorAttachments) {
            attachment.texture = a;
        }
        REQUIRE(RenderPassHelper::hasContiguousColorAttachments(pass));
    }
    SUBCASE("texture after a null slot zero")
    {
        RenderPass pass = {};
        pass.colorAttachments[1].texture = a;
        REQUIRE_FALSE(RenderPassHelper::hasContiguousColorAttachments(pass));
    }
    SUBCASE("texture after a gap")
    {
        RenderPass pass = {};
        pass.colorAttachments[0].texture = a;
        pass.colorAttachments[2].texture = b;
        REQUIRE_FALSE(RenderPassHelper::hasContiguousColorAttachments(pass));
    }
    SUBCASE("texture in the last slot after a gap")
    {
        RenderPass pass = {};
        pass.colorAttachments[0].texture = a;
        pass.colorAttachments[7].texture = b;
        REQUIRE_FALSE(RenderPassHelper::hasContiguousColorAttachments(pass));
    }
}

TEST_CASE("RenderPassHelper::hasValidBackBufferAttachments")
{
    const auto backBuffer = makeBackBufferAttachments();
    const auto offscreenColor = std::make_shared<FakeRenderTarget>();
    const auto offscreenDepth = std::make_shared<FakeDepthStencilBuffer>();

    SUBCASE("offscreen color and depth")
    {
        const RenderPass pass = {
            .colorAttachments = {ColorAttachment{.texture = offscreenColor}},
            .depthStencilAttachment = DepthStencilAttachment{.texture = offscreenDepth},
        };
        REQUIRE(RenderPassHelper::hasValidBackBufferAttachments(pass));
    }
    SUBCASE("back buffer without depth")
    {
        const RenderPass pass = {
            .colorAttachments = {ColorAttachment{.texture = backBuffer.getRenderTarget()}},
        };
        REQUIRE(RenderPassHelper::hasValidBackBufferAttachments(pass));
    }
    SUBCASE("back buffer with its depth-stencil buffer")
    {
        const RenderPass pass = {
            .colorAttachments = {ColorAttachment{.texture = backBuffer.getRenderTarget()}},
            .depthStencilAttachment = DepthStencilAttachment{.texture = backBuffer.getDepthStencil()},
        };
        REQUIRE(RenderPassHelper::hasValidBackBufferAttachments(pass));
    }
    SUBCASE("back buffer with an offscreen depth-stencil buffer")
    {
        const RenderPass pass = {
            .colorAttachments = {ColorAttachment{.texture = backBuffer.getRenderTarget()}},
            .depthStencilAttachment = DepthStencilAttachment{.texture = offscreenDepth},
        };
        REQUIRE_FALSE(RenderPassHelper::hasValidBackBufferAttachments(pass));
    }
    SUBCASE("offscreen color with the back buffer's depth-stencil buffer")
    {
        const RenderPass pass = {
            .colorAttachments = {ColorAttachment{.texture = offscreenColor}},
            .depthStencilAttachment = DepthStencilAttachment{.texture = backBuffer.getDepthStencil()},
        };
        REQUIRE_FALSE(RenderPassHelper::hasValidBackBufferAttachments(pass));
    }
    SUBCASE("back buffer with another color attachment")
    {
        const RenderPass pass = {
            .colorAttachments = {
                ColorAttachment{.texture = backBuffer.getRenderTarget()},
                ColorAttachment{.texture = offscreenColor},
            },
        };
        REQUIRE_FALSE(RenderPassHelper::hasValidBackBufferAttachments(pass));
    }
    SUBCASE("back buffer after slot zero")
    {
        const RenderPass pass = {
            .colorAttachments = {
                ColorAttachment{.texture = offscreenColor},
                ColorAttachment{.texture = backBuffer.getRenderTarget()},
            },
        };
        REQUIRE_FALSE(RenderPassHelper::hasValidBackBufferAttachments(pass));
    }
}

TEST_CASE("RenderPassHelper::isScissorRectInsideAttachment")
{
    constexpr i32 width = 800;
    constexpr i32 height = 480;
    constexpr i32 maxI32 = std::numeric_limits<i32>::max();

    SUBCASE("entire attachment")
    {
        REQUIRE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{0, 0, width, height}, width, height));
    }
    SUBCASE("inner rectangle")
    {
        REQUIRE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{10, 20, 30, 40}, width, height));
    }
    SUBCASE("empty rectangles")
    {
        REQUIRE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{0, 0, 0, 0}, width, height));
        REQUIRE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{width, height, 0, 0}, width, height));
    }
    SUBCASE("one pixel past the right or bottom edge")
    {
        REQUIRE_FALSE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{1, 0, width, height}, width, height));
        REQUIRE_FALSE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{0, 1, width, height}, width, height));
        REQUIRE_FALSE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{0, 0, width + 1, height}, width, height));
        REQUIRE_FALSE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{0, 0, width, height + 1}, width, height));
    }
    SUBCASE("larger than the attachment")
    {
        REQUIRE_FALSE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{0, 0, 1200, 720}, width, height));
    }
    SUBCASE("negative origin or size")
    {
        REQUIRE_FALSE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{-1, 0, 10, 10}, width, height));
        REQUIRE_FALSE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{0, -1, 10, 10}, width, height));
        REQUIRE_FALSE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{10, 10, -1, 10}, width, height));
        REQUIRE_FALSE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{10, 10, 10, -1}, width, height));
    }
    SUBCASE("edges that overflow 32 bits")
    {
        REQUIRE_FALSE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{1, 0, maxI32, 1}, maxI32, maxI32));
        REQUIRE_FALSE(RenderPassHelper::isScissorRectInsideAttachment(Rect2D{0, 1, 1, maxI32}, maxI32, maxI32));
    }
}

TEST_CASE("RenderPassHelper::isDepthClearValueInRange")
{
    SUBCASE("values from 0 to 1")
    {
        REQUIRE(RenderPassHelper::isDepthClearValueInRange(0.0f));
        REQUIRE(RenderPassHelper::isDepthClearValueInRange(0.5f));
        REQUIRE(RenderPassHelper::isDepthClearValueInRange(1.0f));
        REQUIRE(RenderPassHelper::isDepthClearValueInRange(-0.0f));
    }
    SUBCASE("values outside the range")
    {
        REQUIRE_FALSE(RenderPassHelper::isDepthClearValueInRange(-0.001f));
        REQUIRE_FALSE(RenderPassHelper::isDepthClearValueInRange(1.001f));
        REQUIRE_FALSE(RenderPassHelper::isDepthClearValueInRange(std::numeric_limits<f32>::infinity()));
    }
    SUBCASE("NaN")
    {
        REQUIRE_FALSE(RenderPassHelper::isDepthClearValueInRange(std::numeric_limits<f32>::quiet_NaN()));
    }
}

TEST_CASE("BackBufferAttachments")
{
    PresentationParameters presentationParameters = {};
    presentationParameters.backBufferWidth = 800;
    presentationParameters.backBufferHeight = 480;
    presentationParameters.backBufferFormat = PixelFormat::B8G8R8A8_UNorm;
    presentationParameters.depthStencilFormat = PixelFormat::Depth24Stencil8;

    BackBufferAttachments backBuffer;
    REQUIRE(backBuffer.getRenderTarget() == nullptr);
    REQUIRE(backBuffer.getDepthStencil() == nullptr);

    backBuffer.configure(presentationParameters);
    const auto renderTarget = backBuffer.getRenderTarget();
    const auto depthStencil = backBuffer.getDepthStencil();
    REQUIRE(renderTarget != nullptr);
    REQUIRE(depthStencil != nullptr);
    REQUIRE(pomdog::gpu::detail::isBackBuffer(renderTarget.get()));
    REQUIRE(pomdog::gpu::detail::isBackBufferDepthStencil(depthStencil.get()));
    REQUIRE_FALSE(pomdog::gpu::detail::isBackBuffer(depthStencil.get()));
    REQUIRE(renderTarget->getWidth() == 800);
    REQUIRE(renderTarget->getHeight() == 480);
    REQUIRE(renderTarget->getFormat() == PixelFormat::B8G8R8A8_UNorm);
    REQUIRE(depthStencil->getFormat() == PixelFormat::Depth24Stencil8);

    SUBCASE("resizing keeps the objects")
    {
        presentationParameters.backBufferWidth = 1024;
        presentationParameters.backBufferHeight = 768;
        backBuffer.configure(presentationParameters);
        REQUIRE(backBuffer.getRenderTarget() == renderTarget);
        REQUIRE(backBuffer.getDepthStencil() == depthStencil);
        REQUIRE(renderTarget->getWidth() == 1024);
        REQUIRE(renderTarget->getHeight() == 768);
        REQUIRE(depthStencil->getWidth() == 1024);
        REQUIRE(depthStencil->getHeight() == 768);
    }
    SUBCASE("no depth-stencil format")
    {
        presentationParameters.depthStencilFormat = PixelFormat::Invalid;
        backBuffer.configure(presentationParameters);
        REQUIRE(backBuffer.getRenderTarget() == renderTarget);
        REQUIRE(backBuffer.getDepthStencil() == nullptr);
    }
}
