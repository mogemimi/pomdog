// Copyright mogemimi. Distributed under the MIT license.

#include "tests/testing/testing.h"
#include "pomdog/gpu/backends/render_pass_helper.h"
#include "pomdog/gpu/pixel_format.h"
#include "pomdog/gpu/render_pass.h"
#include "pomdog/gpu/texture.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_TESTING_HEADERS_BEGIN
#include <doctest/doctest.h>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_TESTING_HEADERS_END

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <memory>
#include <ostream>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

using pomdog::i32;
using pomdog::gpu::ColorAttachment;
using pomdog::gpu::PixelFormat;
using pomdog::gpu::RenderPass;
using pomdog::gpu::Texture;
using pomdog::gpu::TextureUsage;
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

} // namespace

TEST_CASE("RenderPassHelper::hasContiguousColorAttachments")
{
    const auto a = std::make_shared<FakeRenderTarget>();
    const auto b = std::make_shared<FakeRenderTarget>();

    SUBCASE("back buffer")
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
    SUBCASE("texture after the back buffer")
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
