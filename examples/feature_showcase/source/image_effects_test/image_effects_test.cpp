#include "image_effects_test.h"
#include "pomdog/experimental/image_effects/chromatic_aberration.h"
#include "pomdog/experimental/image_effects/fish_eye_effect.h"
#include "pomdog/experimental/image_effects/grayscale_effect.h"
#include "pomdog/experimental/image_effects/retro_crt_effect.h"
#include "pomdog/experimental/image_effects/sepia_tone_effect.h"
#include "pomdog/experimental/image_effects/vignette_effect.h"

namespace feature_showcase {

ImageEffectsTest::ImageEffectsTest(const std::shared_ptr<GameHost>& gameHostIn, const std::shared_ptr<vfs::FileSystemContext>& fs)
    : gameHost_(gameHostIn)
    , fs_(fs)
    , graphicsDevice_(gameHostIn->getGraphicsDevice())
    , commandQueue_(gameHostIn->getCommandQueue())
{
}

std::unique_ptr<Error>
ImageEffectsTest::initialize(const std::shared_ptr<GameHost>& /*gameHost*/)
{
    // NOTE: Create graphics command list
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

    if (auto err = postProcessCompositor_.initialize(graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize post process compositor");
    }

    fxaa_ = std::make_shared<FXAA>();
    if (auto err = fxaa_->initialize(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize FXAA");
    }
    auto fishEyeEffect = std::make_shared<FishEyeEffect>();
    if (auto err = fishEyeEffect->initialize(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize FishEyeEffect");
    }
    auto vignetteEffect = std::make_shared<VignetteEffect>();
    if (auto err = vignetteEffect->initialize(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize VignetteEffect");
    }
    auto chromaticAberration = std::make_shared<ChromaticAberration>();
    if (auto err = chromaticAberration->initialize(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize ChromaticAberration");
    }
    auto sepiaToneEffect = std::make_shared<SepiaToneEffect>();
    if (auto err = sepiaToneEffect->initialize(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize SepiaToneEffect");
    }
    auto retroCrtEffect = std::make_shared<RetroCrtEffect>();
    if (auto err = retroCrtEffect->initialize(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize RetroCrtEffect");
    }
    auto grayscaleEffect = std::make_shared<GrayscaleEffect>();
    if (auto err = grayscaleEffect->initialize(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize GrayscaleEffect");
    }

    vignetteEffect->setIntensity(1.0f);
    fishEyeEffect->setStrength(0.3f);

    // NOTE: Register effects with toggle state
    effectEntries_ = {
        {"FXAA", fxaa_, true},
        {"Fish Eye", fishEyeEffect, true},
        {"Vignette", vignetteEffect, true},
        {"Chromatic Aberration", chromaticAberration, true},
        {"Sepia Tone", sepiaToneEffect, false},
        {"Retro CRT", retroCrtEffect, true},
        {"Grayscale", grayscaleEffect, false},
    };

    auto presentationParameters = graphicsDevice_->getPresentationParameters();

    // NOTE: Create render target
    if (auto [renderTarget, err] = graphicsDevice_->createRenderTarget2D(
            presentationParameters.backBufferWidth,
            presentationParameters.backBufferHeight,
            false,
            presentationParameters.backBufferFormat);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to create render target");
    }
    else {
        renderTarget_ = std::move(renderTarget);
    }

    // NOTE: Create depth stencil buffer
    if (auto [depthStencilBuffer, err] = graphicsDevice_->createDepthStencilBuffer(
            presentationParameters.backBufferWidth,
            presentationParameters.backBufferHeight,
            presentationParameters.depthStencilFormat);
        err != nullptr) {
        return errors::wrap(std::move(err), "failed to create depth stencil buffer");
    }
    else {
        depthStencilBuffer_ = std::move(depthStencilBuffer);
    }

    if (auto viewportErr = postProcessCompositor_.setViewportSize(
            *graphicsDevice_,
            presentationParameters.backBufferWidth,
            presentationParameters.backBufferHeight,
            presentationParameters.depthStencilFormat);
        viewportErr != nullptr) {
        return errors::wrap(std::move(viewportErr), "failed to set viewport size");
    }

    rebuildComposite();

    // NOTE: Setup GUI
    if (auto err = overlay_.initialize(gameHost_, fs_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to initialize DevGUIOverlay");
    }

    auto window = gameHost_->getWindow();

    // NOTE: Keep pixel-sized patterns, such as the RetroCrtEffect lines, the
    // same logical size on high-DPI displays.
    postProcessCompositor_.setPixelRatio(window->getPixelRatio());

    connect_(window->displayMetricsChanged, [this](const DisplayMetrics& m) {
        postProcessCompositor_.setPixelRatio(m.pixelRatio);

        auto presentationParameters = graphicsDevice_->getPresentationParameters();
        renderTarget_ = std::get<0>(graphicsDevice_->createRenderTarget2D(
            m.backBufferWidth,
            m.backBufferHeight,
            false,
            presentationParameters.backBufferFormat));

        depthStencilBuffer_ = std::get<0>(graphicsDevice_->createDepthStencilBuffer(
            m.backBufferWidth,
            m.backBufferHeight,
            presentationParameters.depthStencilFormat));

        // NOTE: Ignore errors in resize callback
        [[maybe_unused]] auto err = postProcessCompositor_.setViewportSize(
            *graphicsDevice_, m.backBufferWidth, m.backBufferHeight,
            presentationParameters.depthStencilFormat);
    });

    return nullptr;
}

void ImageEffectsTest::rebuildComposite()
{
    std::vector<std::shared_ptr<ImageEffectBase>> activeEffects;
    for (const auto& entry : effectEntries_) {
        if (entry.enabled) {
            activeEffects.push_back(entry.effect);
        }
    }
    postProcessCompositor_.composite(std::move(activeEffects));
}

void ImageEffectsTest::buildUI(devgui::UI& ui)
{
    using namespace pomdog::devgui::literals;

    const auto options = devgui::WindowOptions{
        .position = Vector2{8.0f, 48.0f},
        .size = Vector2{300.0f, 316.0f},
        .collapsed = false,
    };
    auto window = devgui::window(ui, "imageEffects"_key, "Image Effects", options);
    if (!window.isOpen()) {
        return;
    }

    for (u32 i = 0; i < effectEntries_.size(); ++i) {
        auto& entry = effectEntries_[i];
        if (devgui::checkbox(ui, "effect"_key.at(i), entry.name, entry.enabled).changed) {
            rebuildComposite();
        }
    }

    devgui::separator(ui);
    if (devgui::sliderFloat(ui, "fxaaEdgeThreshold"_key, "FXAA Edge", fxaaEdgeThreshold_, 0.063f, 0.333f).changed) {
        fxaa_->setEdgeThreshold(fxaaEdgeThreshold_);
    }
    if (devgui::sliderFloat(ui, "fxaaEdgeThresholdMin"_key, "FXAA Edge Min", fxaaEdgeThresholdMin_, 0.0312f, 0.0833f).changed) {
        fxaa_->setEdgeThresholdMin(fxaaEdgeThresholdMin_);
    }
}

void ImageEffectsTest::update()
{
    overlay_.update([this](devgui::UI& ui) { buildUI(ui); });
}

void ImageEffectsTest::draw()
{
    auto presentationParameters = graphicsDevice_->getPresentationParameters();

    // NOTE: The 2D scene is positioned in logical pixels, so the projection
    // uses the logical client size. The viewport below keeps the actual
    // rendering at physical resolution.
    const auto clientBounds = gameHost_->getWindow()->getClientBounds();

    // NOTE: With every effect off, draw the scene straight to the back buffer
    // instead of to the render target that the effects read.
    const bool usesPostProcess = !postProcessCompositor_.canSkipPostProcess();

    gpu::Viewport viewport = {0, 0, presentationParameters.backBufferWidth, presentationParameters.backBufferHeight};

    commandList_->reset();
    commandList_->beginRenderPass({
        .colorAttachments = {gpu::ColorAttachment{
            .texture = usesPostProcess ? renderTarget_ : graphicsDevice_->getBackBuffer(),
            .loadOp = gpu::AttachmentLoadOp::Clear,
            .storeOp = gpu::AttachmentStoreOp::Store,
            .clearValue = Color::createCornflowerBlue().toVector4(),
        }},
        .depthStencilAttachment = gpu::DepthStencilAttachment{
            .texture = usesPostProcess ? depthStencilBuffer_ : graphicsDevice_->getBackBufferDepthStencil(),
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

    auto projectionMatrix = Matrix4x4::createOrthographicLH(
        static_cast<f32>(clientBounds.width),
        static_cast<f32>(clientBounds.height),
        0.0f,
        100.0f);

    primitiveBatch_->reset();
    primitiveBatch_->setTransform(projectionMatrix);

    // Drawing line
    const auto w = static_cast<f32>(clientBounds.width);
    const auto h = static_cast<f32>(clientBounds.height);
    primitiveBatch_->drawLine(Vector2{-w * 0.5f, 0.0f}, Vector2{w * 0.5f, 0.0f}, Color{221, 220, 218, 160}, 1.0f);
    primitiveBatch_->drawLine(Vector2{0.0f, -h * 0.5f}, Vector2{0.0f, h * 0.5f}, Color{221, 220, 218, 160}, 1.0f);
    primitiveBatch_->drawLine(Vector2{-w * 0.5f, h * 0.25f}, Vector2{w * 0.5f, h * 0.25f}, Color{221, 220, 218, 60}, 1.0f);
    primitiveBatch_->drawLine(Vector2{-w * 0.5f, -h * 0.25f}, Vector2{w * 0.5f, -h * 0.25f}, Color{221, 220, 218, 60}, 1.0f);
    primitiveBatch_->drawLine(Vector2{-w * 0.25f, -h * 0.5f}, Vector2{-w * 0.25f, h * 0.5f}, Color{221, 220, 218, 60}, 1.0f);
    primitiveBatch_->drawLine(Vector2{w * 0.25f, -h * 0.5f}, Vector2{w * 0.25f, h * 0.5f}, Color{221, 220, 218, 60}, 1.0f);

    // Drawing rectangle
    primitiveBatch_->drawRectangle(Vector2::createZero(), 100, 40, Vector2{1.0f, 1.0f}, Color::createWhite());
    primitiveBatch_->drawRectangle(Vector2::createZero(), 40, 100, Vector2{0.0f, 0.0f}, Color::createBlack());
    primitiveBatch_->drawRectangle(Vector2::createZero(), 30, 30, Vector2{0.5f, 0.5f}, Color::createLime());

    // Drawing triangle
    primitiveBatch_->drawTriangle(
        Vector2{0.0f, -40.0f}, Vector2{40.0f, 0.0f}, Vector2{40.0f, -40.0f},
        Color::createBlack(), Color::createLime(), Color::createRed());

    // NOTE: Draw shapes whose edges show aliasing clearly, so that turning
    // FXAA on and off shows the difference.
    {
        const auto time = static_cast<f32>(gameHost_->getClock()->getTotalGameTime().count());

        // NOTE: A slowly rotating square shows jagged edges that crawl.
        const auto squareMatrix =
            Matrix3x2::createRotation(Turn32{time * 0.02f}) *
            Matrix3x2::createTranslation(Vector2{290.0f, 20.0f});
        primitiveBatch_->drawRectangle(squareMatrix, Vector2{-32.0f, -32.0f}, 64.0f, 64.0f, Color::createWhite());

        // NOTE: Thin lines at many angles show stair steps of many lengths.
        // Lines at shallow angles have long steps, which need the edge search
        // to look smooth.
        constexpr i32 fanLineCount = 12;
        const auto fanCenter = Vector2{110.0f, -150.0f};
        for (i32 i = 0; i < fanLineCount; ++i) {
            const auto angle = Turn32{0.5f * static_cast<f32>(i) / static_cast<f32>(fanLineCount)};
            const auto end = math::transform(Vector2{120.0f, 0.0f}, Matrix3x2::createRotation(angle));
            primitiveBatch_->drawLine(fanCenter, fanCenter + end, Color::createWhite(), 1.0f);
        }

        primitiveBatch_->drawCircle(Vector2{170.0f, 110.0f}, 40.0f, 64, Color{255, 200, 80, 255});

        // NOTE: A long line that is almost horizontal.
        primitiveBatch_->drawLine(Vector2{-250.0f, -205.0f}, Vector2{250.0f, -190.0f}, Color::createBlack(), 3.0f);
    }

    primitiveBatch_->flush(commandList_, primitivePipeline_);
    primitiveBatch_->submit(graphicsDevice_);

    commandList_->endRenderPass();

    if (usesPostProcess) {
        postProcessCompositor_.draw(*commandList_, renderTarget_);
    }

    // NOTE: Draw the panel over the scene, outside the effects.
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
