#include "sprite_font_test.h"
#include "pomdog/content/texture_loader.h"

namespace feature_showcase {

SpriteFontTest::SpriteFontTest(const std::shared_ptr<GameHost>& gameHostIn, const std::shared_ptr<vfs::FileSystemContext>& fs)
    : gameHost_(gameHostIn)
    , fs_(fs)
    , graphicsDevice_(gameHostIn->getGraphicsDevice())
    , commandQueue_(gameHostIn->getCommandQueue())
{
}

std::unique_ptr<Error>
SpriteFontTest::initialize(const std::shared_ptr<GameHost>& /*gameHost*/)
{
    auto clock = gameHost_->getClock();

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
        return errors::wrap(std::move(err), "failed to create SpritePipeline");
    }
    else {
        spritePipeline_ = std::move(p);
    }
    if (auto [p, err] = createSpriteBatch(graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create SpriteBatch");
    }
    else {
        spriteBatch_ = std::move(p);
    }

    auto [font, fontErr] = loadTrueTypeFont(fs_, "/assets/fonts/NotoSans-Regular.ttf");
    if (fontErr != nullptr) {
        return errors::wrap(std::move(fontErr), "failed to load a font file");
    }

    if (auto [p, err] = createSpriteFont(graphicsDevice_, font, 32.0f, 32.0f, true); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create SpriteFont");
    }
    else {
        spriteFont_ = std::move(p);
    }

    spriteFont_->prepareFonts(
        graphicsDevice_,
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ012345689.,!?-+/():;%&`'*#=[]\" ");

    return nullptr;
}

void SpriteFontTest::update()
{
}

void SpriteFontTest::draw()
{
    auto presentationParameters = graphicsDevice_->getPresentationParameters();
    const auto clientBounds = gameHost_->getWindow()->getClientBounds();
    const auto pixelRatio = gameHost_->getWindow()->getPixelRatio();
    const auto fontSDFParameters = computeSpriteFontSDFParameters(
        SpriteFontSDFDesc{.fontSize = 32.0f, .effectiveScale = pixelRatio});
    const auto smallFontSDFParameters = computeSpriteFontSDFParameters(
        SpriteFontSDFDesc{.fontSize = 32.0f, .effectiveScale = 0.7f * pixelRatio});

    auto projectionMatrix = Matrix4x4::createOrthographicLH(
        static_cast<f32>(clientBounds.width),
        static_cast<f32>(clientBounds.height),
        0.0f,
        100.0f);

    gpu::Viewport viewport = {0, 0, presentationParameters.backBufferWidth, presentationParameters.backBufferHeight};

    commandList_->reset();
    commandList_->beginRenderPass({
        .colorAttachments = {gpu::ColorAttachment{
            .texture = graphicsDevice_->getBackBuffer(),
            .loadOp = gpu::AttachmentLoadOp::Clear,
            .storeOp = gpu::AttachmentStoreOp::Store,
            .clearValue = Color::createCornflowerBlue().toVector4(),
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

    constexpr auto text = "Hello, world!\n0123456789\nABCDEFghijk";

    // Drawing line
    const auto w = static_cast<f32>(clientBounds.width);
    const auto h = static_cast<f32>(clientBounds.height);
    primitiveBatch_->reset();
    primitiveBatch_->setTransform(projectionMatrix);
    primitiveBatch_->drawLine(Vector2{-w * 0.5f, 0.0f}, Vector2{w * 0.5f, 0.0f}, Color{221, 220, 218, 160}, 1.0f);
    primitiveBatch_->drawLine(Vector2{0.0f, -h * 0.5f}, Vector2{0.0f, h * 0.5f}, Color{221, 220, 218, 160}, 1.0f);
    primitiveBatch_->drawLine(Vector2{-w * 0.5f, h * 0.25f}, Vector2{w * 0.5f, h * 0.25f}, Color{221, 220, 218, 60}, 1.0f);
    primitiveBatch_->drawLine(Vector2{-w * 0.5f, -h * 0.25f}, Vector2{w * 0.5f, -h * 0.25f}, Color{221, 220, 218, 60}, 1.0f);
    primitiveBatch_->drawLine(Vector2{-w * 0.25f, -h * 0.5f}, Vector2{-w * 0.25f, h * 0.5f}, Color{221, 220, 218, 60}, 1.0f);
    primitiveBatch_->drawLine(Vector2{w * 0.25f, -h * 0.5f}, Vector2{w * 0.25f, h * 0.5f}, Color{221, 220, 218, 60}, 1.0f);

    const auto size = spriteFont_->measureString(graphicsDevice_, text);
    primitiveBatch_->drawLine(Vector2::createZero(), Vector2{0.0f, 1.0f} * size, Color::createBlue(), 1.0f);
    primitiveBatch_->drawLine(Vector2::createZero(), Vector2{1.0f, 0.0f} * size, Color::createBlue(), 1.0f);
    primitiveBatch_->drawLine(size, Vector2{0.0f, 1.0f} * size, Color::createBlue(), 1.0f);
    primitiveBatch_->drawLine(size, Vector2{1.0f, 0.0f} * size, Color::createBlue(), 1.0f);

    primitiveBatch_->flush(commandList_, primitivePipeline_);
    primitiveBatch_->submit(graphicsDevice_);

    spriteBatch_->reset();
    spriteBatch_->setTransform(projectionMatrix);
    spriteFont_->draw(
        graphicsDevice_,
        *spriteBatch_,
        text,
        Vector2::createZero(),
        SpriteFontDrawParameters{
            .color = Color::createWhite(),
            .fontSmoothing = fontSDFParameters.fontSmoothing,
            .fontWeight = fontSDFParameters.fontWeight,
        });
    spriteFont_->draw(
        graphicsDevice_,
        *spriteBatch_,
        text,
        Vector2::createZero(),
        SpriteFontDrawParameters{
            .color = Color::createLime(),
            .fontSmoothing = fontSDFParameters.fontSmoothing,
            .fontWeight = fontSDFParameters.fontWeight,
            .rotation = math::toRadian(-90.0f),
        });
    spriteFont_->draw(
        graphicsDevice_,
        *spriteBatch_,
        text,
        Vector2::createZero(),
        SpriteFontDrawParameters{
            .color = Color::createRed(),
            .fontSmoothing = fontSDFParameters.fontSmoothing,
            .fontWeight = fontSDFParameters.fontWeight,
            .rotation = math::toRadian(90.0f),
            .originPivot = Vector2{0.5f, 0.0f},
            .scale = Vector2{-1.0f, 0.5f},
        });
    spriteFont_->draw(
        graphicsDevice_,
        *spriteBatch_,
        text,
        Vector2{-100.0f, 100.0f},
        SpriteFontDrawParameters{
            .color = Color::createBlue(),
            .fontSmoothing = smallFontSDFParameters.fontSmoothing,
            .fontWeight = smallFontSDFParameters.fontWeight,
            .rotation = math::toRadian(-45.0f),
            .originPivot = Vector2{0.5f, 0.5f},
            .scale = Vector2{0.7f, 0.7f},
        });
    spriteBatch_->flush(commandList_, spritePipeline_);
    spriteBatch_->submit(graphicsDevice_);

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
