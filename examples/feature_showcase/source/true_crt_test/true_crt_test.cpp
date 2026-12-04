#include "true_crt_test.h"
#include "pomdog/experimental/image_effects/chromatic_aberration.h"
#include "pomdog/experimental/image_effects/fish_eye_effect.h"
#include "pomdog/experimental/image_effects/retro_crt_effect.h"
#include "pomdog/experimental/image_effects/vignette_effect.h"
#include "pomdog/graphics/sprite_font_sdf.h"
#include "pomdog/graphics/truetype_font.h"
#include "pomdog/utility/string_format.h"
#include "pomdog/utility/string_hash32.h"
#include "pomdog/utility/string_hash64.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace feature_showcase {
namespace {

constexpr i32 sceneWidth = 320;
constexpr i32 sceneHeight = 240;

constexpr i32 displayModeNearest = 0;
constexpr i32 displayModeRetroCrt = 1;
constexpr i32 displayModeTrueCrt = 2;
constexpr std::array<std::string_view, 3> displayModeNames = {
    "Nearest",
    "Retro CRT",
    "True CRT",
};

// NOTE: Follows the order of TrueCrtSignal.
constexpr std::array<std::string_view, 3> signalNames = {
    "RGB",
    "S-Video",
    "Composite",
};

// NOTE: Follows the order of TrueCrtCombFilter.
constexpr std::array<std::string_view, 3> combFilterNames = {
    "None",
    "2-Line",
    "3-Line",
};

// NOTE: The SDF font is rasterized at 32 px and drawn at 12 px in the scene.
constexpr f32 fontSize = 32.0f;
constexpr f32 textScale = 12.0f / fontSize;

// NOTE: The scroll position wraps at a common multiple of the tile periods.
constexpr f64 scrollWrap = 640.0;

/// Converts a point in scene pixels (origin at the top-left, y-down) to the
/// coordinates of the scene projection (origin at the center, y-up).
[[nodiscard]] Vector2 toScene(f32 x, f32 y) noexcept
{
    return Vector2{x - static_cast<f32>(sceneWidth) * 0.5f, static_cast<f32>(sceneHeight) * 0.5f - y};
}

/// Fills a rectangle given by its top-left corner in scene pixels.
void fillRect(PrimitiveBatch& batch, f32 x, f32 y, f32 width, f32 height, const Color& color)
{
    batch.drawRectangle(toScene(x, y + height), width, height, Vector2{0.0f, 0.0f}, color);
}

/// Returns the scroll offset in whole pixels within one period.
[[nodiscard]] f32 scrollOffset(f64 position, f64 period) noexcept
{
    return static_cast<f32>(std::fmod(std::floor(position), period));
}

/// Looks up all consecutively named frames (name_1, name_2, ...) from an atlas.
[[nodiscard]] std::vector<TextureRegion>
fetchFrames(const TextureAtlas& atlas, std::string_view base, i32 count)
{
    std::vector<TextureRegion> frames;
    frames.reserve(static_cast<std::size_t>(count));
    for (i32 i = 1; i <= count; ++i) {
        const auto name = pomdog::format("{}_{}", base, i);
        frames.push_back(atlas.getRegionByKey(computeStringHash32(name)));
    }
    return frames;
}

[[nodiscard]] const TextureRegion&
pickFrame(const std::vector<TextureRegion>& frames, f64 time, f64 framesPerSecond)
{
    const auto index = static_cast<std::size_t>(time * framesPerSecond) % frames.size();
    return frames[index];
}

} // namespace

TrueCrtTest::TrueCrtTest(
    const std::shared_ptr<GameHost>& gameHostIn,
    const std::shared_ptr<vfs::FileSystemContext>& fs)
    : gameHost_(gameHostIn)
    , fs_(fs)
    , graphicsDevice_(gameHostIn->getGraphicsDevice())
    , commandQueue_(gameHostIn->getCommandQueue())
{
}

std::unique_ptr<Error>
TrueCrtTest::initialize(const std::shared_ptr<GameHost>& /*gameHost*/)
{
    if (auto [commandList, err] = graphicsDevice_->createCommandList(); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create graphics command list");
    }
    else {
        commandList_ = std::move(commandList);
    }

    if (auto [p, err] = createPrimitivePipeline(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create PrimitivePipeline");
    }
    else {
        primitivePipeline_ = std::move(p);
    }
    if (auto [p, err] = createPrimitiveBatch(graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create PrimitiveBatch");
    }
    else {
        primitiveBatch_ = std::move(p);
    }

    // NOTE: The tileset uses premultiplied alpha, and pixel art needs point sampling.
    if (auto [p, err] = createSpritePipeline(
            fs_,
            graphicsDevice_,
            gpu::BlendDesc::createAlphaBlend(),
            std::nullopt,
            gpu::SamplerDesc::createPointClamp(),
            std::nullopt,
            std::nullopt,
            SpriteBatchPixelShaderMode::Sprite);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to create SpritePipeline");
    }
    else {
        spritePipeline_ = std::move(p);
    }
    if (auto [p, err] = createSpritePipeline(
            fs_,
            graphicsDevice_,
            gpu::BlendDesc::createNonPremultiplied(),
            std::nullopt,
            gpu::SamplerDesc::createLinearClamp(),
            std::nullopt,
            std::nullopt,
            SpriteBatchPixelShaderMode::DistanceField);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to create SpritePipeline for fonts");
    }
    else {
        fontPipeline_ = std::move(p);
    }
    if (auto [p, err] = createSpritePipeline(
            fs_,
            graphicsDevice_,
            gpu::BlendDesc::createOpaque(),
            std::nullopt,
            gpu::SamplerDesc::createPointClamp(),
            std::nullopt,
            std::nullopt,
            SpriteBatchPixelShaderMode::Sprite);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to create SpritePipeline for upscaling");
    }
    else {
        upscalePipeline_ = std::move(p);
    }
    if (auto [p, err] = createSpriteBatch(graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create SpriteBatch");
    }
    else {
        spriteBatch_ = std::move(p);
    }
    if (auto [p, err] = createSpriteBatch(graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create SpriteBatch for upscaling");
    }
    else {
        upscaleBatch_ = std::move(p);
    }

    auto [font, fontErr] = loadTrueTypeFont(fs_, "/assets/fonts/NotoSans-Regular.ttf");
    if (fontErr != nullptr) {
        return errors::wrap(std::move(fontErr), "failed to load a font file");
    }
    if (auto [p, err] = createSpriteFont(graphicsDevice_, font, fontSize, fontSize, true); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create SpriteFont");
    }
    else {
        spriteFont_ = std::move(p);
    }
    spriteFont_->prepareFonts(
        graphicsDevice_,
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,:x ");

    if (auto [atlas, err] = createTextureAtlas(
            fs_,
            graphicsDevice_,
            computeStringHash64("/assets"),
            computeStringHash64("pixelart/misc.tileset"),
            computeStringHash64("pixelart/misc.png"));
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to load misc.tileset");
    }
    else {
        atlas_ = std::move(atlas);
    }
    coinFrames_ = fetchFrames(*atlas_, "coin", 6);
    walkFrames_ = fetchFrames(*atlas_, "sailor_walk", 4);

    // NOTE: The low-resolution scene that every display mode upscales.
    const auto presentationParameters = graphicsDevice_->getPresentationParameters();
    if (auto [rt, err] = graphicsDevice_->createRenderTarget2D(
            sceneWidth,
            sceneHeight,
            false,
            presentationParameters.backBufferFormat);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to create scene render target");
    }
    else {
        sceneTarget_ = std::move(rt);
    }
    if (auto [ds, err] = graphicsDevice_->createDepthStencilBuffer(
            sceneWidth,
            sceneHeight,
            presentationParameters.depthStencilFormat);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to create scene depth stencil buffer");
    }
    else {
        sceneDepthStencil_ = std::move(ds);
    }

    // NOTE: The RetroCrtEffect chain, as the pong example uses it.
    auto retroCrtEffect = std::make_shared<RetroCrtEffect>();
    if (auto err = retroCrtEffect->initialize(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize RetroCrtEffect");
    }
    auto chromaticAberration = std::make_shared<ChromaticAberration>();
    if (auto err = chromaticAberration->initialize(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize ChromaticAberration");
    }
    auto fishEyeEffect = std::make_shared<FishEyeEffect>();
    if (auto err = fishEyeEffect->initialize(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize FishEyeEffect");
    }
    auto vignetteEffect = std::make_shared<VignetteEffect>();
    if (auto err = vignetteEffect->initialize(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize VignetteEffect");
    }
    fishEyeEffect->setStrength(0.2f);
    vignetteEffect->setIntensity(1.0f);

    if (auto err = retroCrtCompositor_.initialize(graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize post process compositor for RetroCrtEffect");
    }
    retroCrtCompositor_.composite({
        retroCrtEffect,
        chromaticAberration,
        fishEyeEffect,
        vignetteEffect,
    });

    trueCrtEffect_ = std::make_shared<TrueCrtEffect>();
    if (auto err = trueCrtEffect_->initialize(fs_, graphicsDevice_, sceneWidth, sceneHeight); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize TrueCrtEffect");
    }
    trueCrtParameters_ = trueCrtEffect_->getParameters();

    // NOTE: TrueCrtEffect reads the scene target directly, so it is the only
    // effect in its compositor.
    if (auto err = trueCrtCompositor_.initialize(graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize post process compositor for TrueCrtEffect");
    }
    trueCrtCompositor_.composite({trueCrtEffect_});

    if (auto err = resizeViewport(
            presentationParameters.backBufferWidth,
            presentationParameters.backBufferHeight);
        err != nullptr) {
        return err;
    }

    if (auto err = overlay_.initialize(gameHost_, fs_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize DevGUIOverlay");
    }

    auto window = gameHost_->getWindow();
    pixelRatio_ = window->getPixelRatio();
    connect_(window->displayMetricsChanged, [this](const DisplayMetrics& m) {
        pixelRatio_ = m.pixelRatio;

        // NOTE: Ignore errors in resize callback
        [[maybe_unused]] auto err = resizeViewport(m.backBufferWidth, m.backBufferHeight);
    });

    return nullptr;
}

std::unique_ptr<Error>
TrueCrtTest::resizeViewport(i32 width, i32 height)
{
    const auto presentationParameters = graphicsDevice_->getPresentationParameters();

    if (auto [rt, err] = graphicsDevice_->createRenderTarget2D(
            width,
            height,
            false,
            presentationParameters.backBufferFormat);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to create upscaled render target");
    }
    else {
        upscaledTarget_ = std::move(rt);
    }
    if (auto [ds, err] = graphicsDevice_->createDepthStencilBuffer(
            width,
            height,
            presentationParameters.depthStencilFormat);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to create upscaled depth stencil buffer");
    }
    else {
        upscaledDepthStencil_ = std::move(ds);
    }

    if (auto err = retroCrtCompositor_.setViewportSize(
            *graphicsDevice_, width, height, presentationParameters.depthStencilFormat);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to set viewport size for RetroCrtEffect");
    }
    if (auto err = trueCrtCompositor_.setViewportSize(
            *graphicsDevice_, width, height, presentationParameters.depthStencilFormat);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to set viewport size for TrueCrtEffect");
    }
    return nullptr;
}

void TrueCrtTest::buildUI(devgui::UI& ui)
{
    using namespace pomdog::devgui::literals;

    const auto options = devgui::WindowOptions{
        .position = Vector2{8.0f, 48.0f},
        .size = Vector2{320.0f, 900.0f},
        .collapsed = false,
    };
    auto window = devgui::window(ui, "trueCrt"_key, "True CRT", options);
    if (!window.isOpen()) {
        return;
    }

    devgui::combo(ui, "displayMode"_key, "Display", displayMode_, displayModeNames);

    const auto presentationParameters = graphicsDevice_->getPresentationParameters();
    const auto pixelsPerRow = std::min(
        static_cast<f32>(presentationParameters.backBufferWidth) / static_cast<f32>(sceneWidth),
        static_cast<f32>(presentationParameters.backBufferHeight) / static_cast<f32>(sceneHeight));
    devgui::labelText(ui, "Source", pomdog::format("{}x{}, {:.2f} px per row", sceneWidth, sceneHeight, static_cast<f64>(pixelsPerRow)));
    devgui::sliderFloat(ui, "pixelRatio"_key, "Pixel Ratio", pixelRatio_, 1.0f, 4.0f);

    devgui::checkbox(ui, "scrolling"_key, "Scroll", scrolling_);
    devgui::sliderFloat(ui, "scrollSpeed"_key, "Scroll Speed", scrollSpeed_, 0.0f, 240.0f);

    devgui::separator(ui);

    auto& p = trueCrtParameters_;
    {
        auto row = devgui::horizontal(ui);
        if (devgui::button(ui, "rgbMonitor"_key, "RGB Monitor").clicked) {
            p = TrueCrtParameters{};
        }
        if (devgui::button(ui, "svideoTV"_key, "S-Video TV").clicked) {
            p = TrueCrtParameters::createSVideoTV();
        }
        if (devgui::button(ui, "compositeTV"_key, "Composite TV").clicked) {
            p = TrueCrtParameters::createCompositeTV();
        }
    }
    {
        auto row = devgui::horizontal(ui);
        if (devgui::button(ui, "combFilterTV"_key, "Comb Filter TV").clicked) {
            p = TrueCrtParameters::createCombFilterTV();
        }
        if (devgui::button(ui, "flickerFreeTV"_key, "Flicker-Free TV").clicked) {
            p = TrueCrtParameters::createFlickerFreeTV();
        }
    }

    const auto nodeOptions = devgui::TreeNodeOptions{.defaultOpen = true};
    if (auto node = devgui::treeNode(ui, "signal"_key, "Signal", nodeOptions); node.isOpen()) {
        auto signalIndex = static_cast<i32>(p.signal);
        devgui::combo(ui, "type"_key, "Signal", signalIndex, signalNames);
        p.signal = static_cast<TrueCrtSignal>(signalIndex);
        devgui::sliderFloat(ui, "chromaBlur"_key, "Chroma Blur", p.chromaBlur, 0.0f, 4.0f);
        devgui::sliderFloat(ui, "rowPhase"_key, "Row Phase", p.rowPhaseShift, 0.0f, 1.0f);
        devgui::sliderFloat(ui, "framePhase"_key, "Frame Phase", p.framePhaseShift, 0.0f, 1.0f);
        auto combFilterIndex = static_cast<i32>(p.combFilter);
        devgui::combo(ui, "combFilter"_key, "Comb Filter", combFilterIndex, combFilterNames);
        p.combFilter = static_cast<TrueCrtCombFilter>(combFilterIndex);
    }
    if (auto node = devgui::treeNode(ui, "beam"_key, "Beam", nodeOptions); node.isOpen()) {
        devgui::sliderFloat(ui, "scanline"_key, "Scanline", p.scanlineStrength, 0.0f, 1.0f);
        devgui::sliderFloat(ui, "beamMin"_key, "Beam Min", p.beamWidthMin, 0.05f, 1.0f);
        devgui::sliderFloat(ui, "beamMax"_key, "Beam Max", p.beamWidthMax, 0.05f, 1.0f);
        devgui::sliderFloat(ui, "sharpness"_key, "Sharpness", p.sharpness, 1.0f, 8.0f);
    }
    if (auto node = devgui::treeNode(ui, "screen"_key, "Screen", nodeOptions); node.isOpen()) {
        devgui::sliderFloat(ui, "mask"_key, "Mask", p.maskStrength, 0.0f, 1.0f);
        devgui::sliderFloat(ui, "curvatureX"_key, "Curvature X", p.curvature.x, 0.0f, 0.25f);
        devgui::sliderFloat(ui, "curvatureY"_key, "Curvature Y", p.curvature.y, 0.0f, 0.25f);
        devgui::sliderFloat(ui, "corner"_key, "Corner", p.cornerRadius, 0.0f, 0.15f);
        devgui::sliderFloat(ui, "brightness"_key, "Brightness", p.brightness, 0.5f, 2.0f);
        devgui::sliderFloat(ui, "convergenceX"_key, "Convergence X", p.misconvergence.x, -2.0f, 2.0f);
        devgui::sliderFloat(ui, "convergenceY"_key, "Convergence Y", p.misconvergence.y, -2.0f, 2.0f);
    }
    if (auto node = devgui::treeNode(ui, "glow"_key, "Glow", nodeOptions); node.isOpen()) {
        devgui::sliderFloat(ui, "strength"_key, "Glow", p.glowStrength, 0.0f, 1.0f);
        devgui::sliderFloat(ui, "threshold"_key, "Threshold", p.glowThreshold, 0.0f, 0.95f);
        devgui::sliderFloat(ui, "radius"_key, "Radius", p.glowRadius, 0.5f, 6.0f);
    }
}

void TrueCrtTest::update()
{
    const auto frameDuration = gameHost_->getClock()->getFrameDuration().count();
    animationTime_ += frameDuration;
    if (scrolling_) {
        scrollPosition_ = std::fmod(scrollPosition_ + frameDuration * static_cast<f64>(scrollSpeed_), scrollWrap);
    }

    overlay_.update([this](devgui::UI& ui) { buildUI(ui); });
    trueCrtEffect_->setParameters(trueCrtParameters_);
    retroCrtCompositor_.setPixelRatio(pixelRatio_);
    trueCrtCompositor_.setPixelRatio(pixelRatio_);
}

void TrueCrtTest::drawScene()
{
    const gpu::Viewport viewport = {0, 0, sceneWidth, sceneHeight};

    commandList_->beginRenderPass({
        .colorAttachments = {gpu::ColorAttachment{
            .texture = sceneTarget_,
            .loadOp = gpu::AttachmentLoadOp::Clear,
            .storeOp = gpu::AttachmentStoreOp::Store,
            .clearValue = Color::createBlack().toVector4(),
        }},
        .depthStencilAttachment = gpu::DepthStencilAttachment{
            .texture = sceneDepthStencil_,
            .depthLoadOp = gpu::AttachmentLoadOp::Clear,
            .depthStoreOp = gpu::AttachmentStoreOp::Discard,
            .depthClearValue = 1.0f,
            .stencilLoadOp = gpu::AttachmentLoadOp::Clear,
            .stencilStoreOp = gpu::AttachmentStoreOp::Discard,
            .stencilClearValue = 0,
        },
        .viewport = viewport,
        .scissorRect = viewport.getBounds(),
    });

    const auto projectionMatrix = Matrix4x4::createOrthographicLH(
        static_cast<f32>(sceneWidth),
        static_cast<f32>(sceneHeight),
        0.0f,
        100.0f);

    const auto w = static_cast<f32>(sceneWidth);

    // NOTE: The far layer scrolls at half speed and the ground at full speed,
    // both in whole pixels as on retro hardware.
    const auto farOffset = scrollOffset(scrollPosition_ * 0.5, 32.0);
    const auto groundOffset = scrollOffset(scrollPosition_, 32.0);

    primitiveBatch_->reset();
    primitiveBatch_->setTransform(projectionMatrix);

    // NOTE: Dark tiles with one-pixel highlights show how scanlines and the
    // beam gaps treat dim detail.
    {
        constexpr f32 tileSize = 16.0f;
        const std::array<Color, 2> tileColors = {Color{18, 20, 34, 255}, Color{28, 32, 54, 255}};
        const auto highlight = Color{46, 54, 88, 255};
        for (i32 row = 0; row < 12; ++row) {
            const auto y = static_cast<f32>(row) * tileSize + 48.0f;
            for (i32 column = 0; column < 22; ++column) {
                const auto x = static_cast<f32>(column) * tileSize - farOffset;
                fillRect(*primitiveBatch_, x, y, tileSize, tileSize, tileColors[static_cast<std::size_t>((row + column) % 2)]);
            }
            fillRect(*primitiveBatch_, 0.0f, y, w, 1.0f, highlight);
        }
        for (i32 column = 0; column < 22; ++column) {
            const auto x = static_cast<f32>(column) * tileSize - farOffset;
            fillRect(*primitiveBatch_, x, 48.0f, 1.0f, 144.0f, highlight);
        }
    }

    // NOTE: A gray ramp in 16 steps and saturated color bars.
    for (i32 i = 0; i < 16; ++i) {
        const auto value = static_cast<u8>(i * 17);
        fillRect(*primitiveBatch_, static_cast<f32>(i) * 20.0f, 48.0f, 20.0f, 10.0f, Color{value, value, value, 255});
    }
    {
        const std::array<Color, 8> bars = {
            Color::createWhite(),
            Color{255, 255, 0, 255},
            Color{0, 255, 255, 255},
            Color{0, 255, 0, 255},
            Color{255, 0, 255, 255},
            Color{255, 0, 0, 255},
            Color{0, 0, 255, 255},
            Color::createBlack(),
        };
        for (std::size_t i = 0; i < bars.size(); ++i) {
            fillRect(*primitiveBatch_, static_cast<f32>(i) * 40.0f, 58.0f, 40.0f, 10.0f, bars[i]);
        }
    }

    // NOTE: Primary color dots and lines on black. Single pixels show how the
    // beam and the mask spread them.
    {
        const std::array<Color, 4> colors = {
            Color{255, 0, 0, 255},
            Color{0, 255, 0, 255},
            Color{0, 0, 255, 255},
            Color::createWhite(),
        };
        fillRect(*primitiveBatch_, 8.0f, 76.0f, 152.0f, 56.0f, Color::createBlack());
        fillRect(*primitiveBatch_, 168.0f, 76.0f, 144.0f, 56.0f, Color::createBlack());
        for (i32 i = 0; i < 35; ++i) {
            const auto x = 12.0f + static_cast<f32>(i) * 4.0f;
            const auto& color = colors[static_cast<std::size_t>(i % 4)];
            fillRect(*primitiveBatch_, x, 80.0f, 1.0f, 1.0f, color);
            fillRect(*primitiveBatch_, x, 85.0f, 2.0f, 2.0f, color);
        }
        for (std::size_t i = 0; i < colors.size(); ++i) {
            const auto y = 92.0f + static_cast<f32>(i) * 3.0f;
            fillRect(*primitiveBatch_, 12.0f, y, 140.0f, 1.0f, colors[i]);
        }
        for (i32 i = 0; i < 24; ++i) {
            const auto x = 12.0f + static_cast<f32>(i) * 3.0f;
            fillRect(*primitiveBatch_, x, 108.0f, 1.0f, 20.0f, colors[static_cast<std::size_t>(i % 4)]);
        }
        // NOTE: A one-pixel checkerboard, the finest detail the source can hold.
        for (i32 y = 0; y < 20; ++y) {
            for (i32 x = (y % 2); x < 64; x += 2) {
                fillRect(*primitiveBatch_, 88.0f + static_cast<f32>(x), 108.0f + static_cast<f32>(y), 1.0f, 1.0f, Color::createWhite());
            }
        }
    }

    // NOTE: The ground with grass and bricks.
    {
        fillRect(*primitiveBatch_, 0.0f, 196.0f, w, 1.0f, Color{150, 230, 110, 255});
        fillRect(*primitiveBatch_, 0.0f, 197.0f, w, 3.0f, Color{56, 168, 72, 255});
        fillRect(*primitiveBatch_, 0.0f, 200.0f, w, 40.0f, Color{70, 38, 24, 255});
        for (i32 row = 0; row < 5; ++row) {
            const auto y = 200.0f + static_cast<f32>(row) * 8.0f;
            const auto shift = ((row % 2) == 0) ? 0.0f : 8.0f;
            for (i32 column = 0; column < 22; ++column) {
                const auto x = static_cast<f32>(column) * 16.0f + shift - groundOffset;
                fillRect(*primitiveBatch_, x, y + 1.0f, 15.0f, 7.0f, Color{168, 92, 52, 255});
            }
        }
    }

    primitiveBatch_->flush(commandList_, primitivePipeline_);
    primitiveBatch_->submit(graphicsDevice_);

    spriteBatch_->reset();
    spriteBatch_->setTransform(projectionMatrix);

    // NOTE: Pixel art from the tileset: spinning coins, a row of them on the
    // ground layer, and a character that walks while the ground scrolls.
    {
        const auto texture = atlas_->getTexture();
        const auto& coin = pickFrame(coinFrames_, animationTime_, 10.0);
        for (i32 i = 0; i < 6; ++i) {
            const auto x = 172.0f + static_cast<f32>(i) * 22.0f;
            spriteBatch_->draw(texture, toScene(x, 100.0f), coin, Color::createWhite(), Radian32{0.0f}, Vector2{0.0f, 0.0f}, 1.0f);
        }
        for (i32 i = 0; i < 11; ++i) {
            const auto x = static_cast<f32>(i) * 32.0f + 8.0f - groundOffset;
            spriteBatch_->draw(texture, toScene(x, 176.0f), coin, Color::createWhite(), Radian32{0.0f}, Vector2{0.0f, 0.0f}, 1.0f);
        }

        const auto walkTime = scrolling_ ? animationTime_ : 0.0;
        const auto& walk = pickFrame(walkFrames_, walkTime, 8.0);
        spriteBatch_->draw(texture, toScene(120.0f, 196.0f), walk, Color::createWhite(), Radian32{0.0f}, Vector2{0.0f, 0.0f}, 1.0f);
    }
    spriteBatch_->flush(commandList_, spritePipeline_);

    // NOTE: Small white text on black, where scanlines show between rows.
    {
        const auto sdf = computeSpriteFontSDFParameters(
            SpriteFontSDFDesc{.fontSize = fontSize, .effectiveScale = textScale});
        const auto textParams = SpriteFontDrawParameters{
            .color = Color::createWhite(),
            .fontSmoothing = sdf.fontSmoothing,
            .fontWeight = sdf.fontWeight,
            .originPivot = Vector2{0.0f, 1.0f},
            .scale = Vector2{textScale, textScale},
        };
        spriteFont_->draw(graphicsDevice_, *spriteBatch_, "SCORE 012300    HI 050000    x3", toScene(6.0f, 2.0f), textParams);
        spriteFont_->draw(graphicsDevice_, *spriteBatch_, "the quick brown fox jumps over the lazy dog", toScene(6.0f, 16.0f), textParams);
        spriteFont_->draw(graphicsDevice_, *spriteBatch_, "Pixel art, scanlines, masks: 0123456789", toScene(6.0f, 30.0f), textParams);
    }
    spriteBatch_->flush(commandList_, fontPipeline_);
    spriteBatch_->submit(graphicsDevice_);

    commandList_->endRenderPass();
}

void TrueCrtTest::drawUpscaled(const gpu::Viewport& viewport)
{
    upscaleBatch_->reset();

    if (displayMode_ == displayModeTrueCrt) {
        trueCrtCompositor_.draw(*commandList_, sceneTarget_);
        return;
    }

    // NOTE: Fit the scene into the output with square pixels, as TrueCrtEffect
    // does, so that the modes compare at the same size.
    const auto isNearest = (displayMode_ == displayModeNearest);
    commandList_->beginRenderPass({
        .colorAttachments = {gpu::ColorAttachment{
            .texture = isNearest ? graphicsDevice_->getBackBuffer() : upscaledTarget_,
            .loadOp = gpu::AttachmentLoadOp::Clear,
            .storeOp = gpu::AttachmentStoreOp::Store,
            .clearValue = Color::createBlack().toVector4(),
        }},
        .depthStencilAttachment = gpu::DepthStencilAttachment{
            .texture = isNearest ? graphicsDevice_->getBackBufferDepthStencil() : upscaledDepthStencil_,
            .depthLoadOp = gpu::AttachmentLoadOp::Clear,
            .depthStoreOp = gpu::AttachmentStoreOp::Discard,
            .depthClearValue = 1.0f,
            .stencilLoadOp = gpu::AttachmentLoadOp::Clear,
            .stencilStoreOp = gpu::AttachmentStoreOp::Discard,
            .stencilClearValue = 0,
        },
        .viewport = viewport,
        .scissorRect = viewport.getBounds(),
    });

    const auto outputWidth = static_cast<f32>(viewport.width);
    const auto outputHeight = static_cast<f32>(viewport.height);
    const auto scale = std::min(outputWidth / static_cast<f32>(sceneWidth), outputHeight / static_cast<f32>(sceneHeight));
    auto drawScale = Vector2{scale, scale};
    if (graphicsDevice_->isRenderTargetTextureFlipped()) {
        // NOTE: Flip vertically for the OpenGL coordinate system.
        drawScale.y = -drawScale.y;
    }

    upscaleBatch_->setTransform(Matrix4x4::createOrthographicLH(outputWidth, outputHeight, 0.0f, 100.0f));
    upscaleBatch_->draw(
        sceneTarget_,
        Vector2::createZero(),
        Rect2D{0, 0, sceneWidth, sceneHeight},
        Color::createWhite(),
        Radian32{0.0f},
        Vector2{0.5f, 0.5f},
        drawScale);
    upscaleBatch_->flush(commandList_, upscalePipeline_);
    upscaleBatch_->submit(graphicsDevice_);
    commandList_->endRenderPass();

    if (displayMode_ == displayModeRetroCrt) {
        retroCrtCompositor_.draw(*commandList_, upscaledTarget_);
    }
}

void TrueCrtTest::draw()
{
    const auto presentationParameters = graphicsDevice_->getPresentationParameters();
    const gpu::Viewport viewport = {0, 0, presentationParameters.backBufferWidth, presentationParameters.backBufferHeight};

    commandList_->reset();

    drawScene();
    drawUpscaled(viewport);

    // NOTE: Draw the panel over the result, outside the effects.
    commandList_->beginRenderPass({
        .colorAttachments = {gpu::ColorAttachment{
            .texture = graphicsDevice_->getBackBuffer(),
            .loadOp = gpu::AttachmentLoadOp::Load,
            .storeOp = gpu::AttachmentStoreOp::Store,
        }},
        .depthStencilAttachment = gpu::DepthStencilAttachment{
            .texture = graphicsDevice_->getBackBufferDepthStencil(),
            .depthLoadOp = gpu::AttachmentLoadOp::Clear,
            .depthStoreOp = gpu::AttachmentStoreOp::Discard,
            .depthClearValue = 1.0f,
            .stencilLoadOp = gpu::AttachmentLoadOp::Clear,
            .stencilStoreOp = gpu::AttachmentStoreOp::Discard,
            .stencilClearValue = 0,
        },
        .viewport = viewport,
        .scissorRect = viewport.getBounds(),
    });
    overlay_.draw(commandList_);
    commandList_->endRenderPass();
    commandList_->close();

    constexpr bool isStandalone = false;
    if constexpr (isStandalone) {
        commandQueue_->reset();
        commandQueue_->pushBackCommandList(commandList_);
        commandQueue_->executeCommandLists();
        commandQueue_->present();
    }
    else {
        commandQueue_->pushBackCommandList(commandList_);
    }
}

} // namespace feature_showcase
