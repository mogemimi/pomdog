#pragma once

#include "devgui_overlay/devgui_overlay.h"
#include "pomdog/experimental/image_effects/post_process_compositor.h"
#include "pomdog/experimental/image_effects/true_crt_effect.h"
#include "pomdog/experimental/texture_atlas/texture_atlas.h"
#include "pomdog/graphics/primitive_batch.h"
#include "pomdog/graphics/sprite_batch.h"
#include "pomdog/graphics/sprite_font.h"
#include "pomdog/graphics/texture_region.h"
#include "pomdog/pomdog.h"
#include "pomdog/vfs/file_system.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <memory>
#include <vector>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace feature_showcase {

using namespace pomdog;

/// TrueCrtTest draws a 320x240 scene and upscales it to the window in one of
/// three ways: nearest-neighbor, the RetroCrtEffect chain, or TrueCrtEffect.
/// The scene has small white text, dark tiles, primary color dots, a gray
/// ramp, and a horizontal scroll, which show how beams widen, how dark areas
/// crush, how the mask stripes colors, and how scanlines shimmer in motion.
class TrueCrtTest final : public Game {
public:
    explicit TrueCrtTest(
        const std::shared_ptr<GameHost>& gameHost,
        const std::shared_ptr<vfs::FileSystemContext>& fs);

    [[nodiscard]] std::unique_ptr<Error>
    initialize(const std::shared_ptr<GameHost>& gameHost) override;

    void update() override;

    void draw() override;

private:
    [[nodiscard]] std::unique_ptr<Error>
    resizeViewport(i32 width, i32 height);

    void buildUI(devgui::UI& ui);

    void drawScene();

    void drawUpscaled(const gpu::Viewport& viewport);

    std::shared_ptr<GameHost> gameHost_;
    std::shared_ptr<vfs::FileSystemContext> fs_;
    std::shared_ptr<gpu::GraphicsDevice> graphicsDevice_;
    std::shared_ptr<gpu::CommandQueue> commandQueue_;
    std::shared_ptr<gpu::CommandList> commandList_;
    ConnectionList connect_;

    // NOTE: The low-resolution scene.
    std::shared_ptr<gpu::RenderTarget2D> sceneTarget_;
    std::shared_ptr<gpu::DepthStencilBuffer> sceneDepthStencil_;

    // NOTE: The nearest-neighbor upscale that the RetroCrtEffect chain reads.
    std::shared_ptr<gpu::RenderTarget2D> upscaledTarget_;
    std::shared_ptr<gpu::DepthStencilBuffer> upscaledDepthStencil_;

    std::shared_ptr<PrimitiveBatch> primitiveBatch_;
    std::shared_ptr<PrimitivePipeline> primitivePipeline_;
    std::shared_ptr<SpriteBatch> spriteBatch_;
    std::shared_ptr<SpritePipeline> spritePipeline_;
    std::shared_ptr<SpritePipeline> fontPipeline_;
    std::shared_ptr<SpriteFont> spriteFont_;

    // NOTE: A separate batch, because each batch holds one transform per frame
    // and the upscale draws in output pixels instead of scene pixels.
    std::shared_ptr<SpriteBatch> upscaleBatch_;
    std::shared_ptr<SpritePipeline> upscalePipeline_;

    std::shared_ptr<TextureAtlas> atlas_;
    std::vector<TextureRegion> coinFrames_;
    std::vector<TextureRegion> walkFrames_;

    PostProcessCompositor retroCrtCompositor_;
    PostProcessCompositor trueCrtCompositor_;
    std::shared_ptr<TrueCrtEffect> trueCrtEffect_;
    TrueCrtParameters trueCrtParameters_;

    DevGUIOverlay overlay_;

    // NOTE: Starts at the window pixel ratio, so the mask and the RetroCrtEffect
    // lines keep their logical size on high-DPI displays. 1 sizes them in
    // physical pixels.
    f32 pixelRatio_ = 1.0f;

    i32 displayMode_ = 2;
    bool scrolling_ = true;
    f32 scrollSpeed_ = 60.0f;
    f64 scrollPosition_ = 0.0;
    f64 animationTime_ = 0.0;
};

} // namespace feature_showcase
