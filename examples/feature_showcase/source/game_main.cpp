#include "game_main.h"
#include "animation_graph_test/animation_graph_test.h"
#include "audio_clip_test/audio_clip_test.h"
#include "basic_effect_test/basic_effect_test.h"
#include "beam2d_test/beam2d_test.h"
#include "billboard_batch_test/billboard_batch_test.h"
#include "bug_issue_49_test/bug_issue_49_test.h"
#include "clear_color_test/clear_color_test.h"
#include "devgui_test/devgui_test.h"
#include "display_settings_test/display_settings_test.h"
#include "distance_field_font_test/distance_field_font_test.h"
#include "emoji_font_test/emoji_font_test.h"
#include "gamepad_test/gamepad_test.h"
#include "hardware_instancing_test/hardware_instancing_test.h"
#include "http_client_test/http_client_test.h"
#include "image_effects_test/image_effects_test.h"
#include "line_batch_test/line_batch_test.h"
#include "mesh3d_test/mesh3d_test.h"
#include "multi_render_target_test/multi_render_target_test.h"
#include "particle3d_test/particle3d_test.h"
#include "particle_clip_loader_test/particle_clip_loader_test.h"
#include "polyline_drawing_test/polyline_drawing_test.h"
#include "primitive_batch_test/primitive_batch_test.h"
#include "skeletal2d_test/skeletal2d_test.h"
#include "skinning2d_test/skinning2d_test.h"
#include "sprite_batch_effect_test/sprite_batch_effect_test.h"
#include "sprite_batch_test/sprite_batch_test.h"
#include "sprite_font_test/sprite_font_test.h"
#include "sprite_line_test/sprite_line_test.h"
#include "svg_decode_test/svg_decode_test.h"
#include "text_wrap_test/text_wrap_test.h"
#include "texture2d_loader_test/texture2d_loader_test.h"
#include "texture_atlas_dynamic_test/texture_atlas_dynamic_test.h"
#include "texture_atlas_static_test/texture_atlas_static_test.h"
#include "triangle_test/triangle_test.h"
#include "true_crt_test/true_crt_test.h"
#include "voxel_model_test/voxel_model_test.h"
#include "pomdog/console/console.h"
#include "pomdog/utility/string_format.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <algorithm>
#include <cmath>
#include <utility>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace feature_showcase {

GameMain::GameMain(std::shared_ptr<vfs::FileSystemContext> fs)
    : fs_(std::move(fs))
{
}

std::unique_ptr<Error>
GameMain::initialize(const std::shared_ptr<GameHost>& gameHostIn)
{
    gameHost_ = gameHostIn;
    window_ = gameHostIn->getWindow();
    graphicsDevice_ = gameHostIn->getGraphicsDevice();
    clock_ = gameHostIn->getClock();
    commandQueue_ = gameHostIn->getCommandQueue();

    window_->requestTitle("Feature Showcase");
    window_->requestAllowUserResizing(true);

    if (auto [commandList, err] = graphicsDevice_->createCommandList(); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create graphics command list");
    }
    else {
        commandList_ = std::move(commandList);
    }

    auto [font, fontErr] = loadTrueTypeFont(fs_, "/assets/fonts/NotoSans-Regular.ttf");
    if (fontErr != nullptr) {
        return errors::wrap(std::move(fontErr), "failed to load TrueType font");
    }

    constexpr bool useSDF = true;

    if (auto [p, err] = createSpriteFont(graphicsDevice_, font, 32.0f, 24.0f, useSDF); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create SpriteFont");
    }
    else {
        spriteFont_ = std::move(p);
    }
    if (auto [p, err] = createSpritePipeline(
            fs_,
            graphicsDevice_,
            std::nullopt,
            std::nullopt,
            gpu::SamplerDesc::createLinearClamp(),
            std::nullopt,
            std::nullopt,
            SpriteBatchPixelShaderMode::DistanceFieldWithOutline);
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

    spriteFont_->prepareFonts(
        graphicsDevice_,
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ012345689.,!?-+/():;%&`'*#=[]\" ");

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
    timer_ = std::make_shared<Timer>(clock_);
    timer_->setInterval(std::chrono::seconds(1));
    timer_->setScale(1.0);

    buttons_.emplace_back("DisplaySettings Test", [this] {
        window_->requestTitle("Feature Showcase > DisplaySettings Test");
        subGame_ = std::make_shared<feature_showcase::DisplaySettingsTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("DevGUI Test", [this] {
        window_->requestTitle("Feature Showcase > DevGUI Test");
        subGame_ = std::make_shared<feature_showcase::DevGUITest>(gameHost_, fs_);
    });
    buttons_.emplace_back("LineBatch Test", [this] {
        window_->requestTitle("Feature Showcase > LineBatch Test");
        subGame_ = std::make_shared<feature_showcase::LineBatchTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("PolylineDrawing Test", [this] {
        window_->requestTitle("Feature Showcase > PolylineDrawing Test");
        subGame_ = std::make_shared<feature_showcase::PolylineDrawingTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("PrimitiveBatch Test", [this] {
        window_->requestTitle("Feature Showcase > PrimitiveBatch Test");
        subGame_ = std::make_shared<feature_showcase::PrimitiveBatchTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("ClearColor Test", [this] {
        window_->requestTitle("Feature Showcase > ClearColor Test");
        subGame_ = std::make_shared<feature_showcase::ClearColorTest>();
    });
    buttons_.emplace_back("Triangle Test", [this] {
        window_->requestTitle("Feature Showcase > Triangle Test");
        subGame_ = std::make_shared<feature_showcase::TriangleTest>(fs_);
    });
    buttons_.emplace_back("BasicEffect Test", [this] {
        window_->requestTitle("Feature Showcase > BasicEffect Test");
        subGame_ = std::make_shared<feature_showcase::BasicEffectTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("Mesh3D Test", [this] {
        window_->requestTitle("Feature Showcase > Mesh3D Test");
        subGame_ = std::make_shared<feature_showcase::Mesh3DTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("HardwareInstancing Test", [this] {
        window_->requestTitle("Feature Showcase > HardwareInstancing Test");
        subGame_ = std::make_shared<feature_showcase::HardwareInstancingTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("MultiRenderTarget Test", [this] {
        window_->requestTitle("Feature Showcase > MultiRenderTarget Test");
        subGame_ = std::make_shared<feature_showcase::MultiRenderTargetTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("SpriteBatch Test", [this] {
        window_->requestTitle("Feature Showcase > SpriteBatch Test");
        subGame_ = std::make_shared<feature_showcase::SpriteBatchTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("SpriteBatchEffect Test", [this] {
        window_->requestTitle("Feature Showcase > SpriteBatchEffect Test");
        subGame_ = std::make_shared<feature_showcase::SpriteBatchEffectTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("SpriteFont Test", [this] {
        window_->requestTitle("Feature Showcase > SpriteFont Test");
        subGame_ = std::make_shared<feature_showcase::SpriteFontTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("DistanceFieldFont Test", [this] {
        window_->requestTitle("Feature Showcase > DistanceFieldFont Test");
        subGame_ = std::make_shared<feature_showcase::DistanceFieldFontTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("TextWrap Test", [this] {
        window_->requestTitle("Feature Showcase > TextWrap Test");
        subGame_ = std::make_shared<feature_showcase::TextWrapTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("EmojiFont Test", [this] {
        window_->requestTitle("Feature Showcase > EmojiFont Test");
        subGame_ = std::make_shared<feature_showcase::EmojiFontTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("SpriteLine Test", [this] {
        window_->requestTitle("Feature Showcase > SpriteLine Test");
        subGame_ = std::make_shared<feature_showcase::SpriteLineTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("BillboardBatch Test", [this] {
        window_->requestTitle("Feature Showcase > BillboardBatch Test");
        subGame_ = std::make_shared<feature_showcase::BillboardBatchTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("ImageEffects Test", [this] {
        window_->requestTitle("Feature Showcase > ImageEffects Test");
        subGame_ = std::make_shared<feature_showcase::ImageEffectsTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("TrueCRT Test", [this] {
        window_->requestTitle("Feature Showcase > TrueCRT Test");
        subGame_ = std::make_shared<feature_showcase::TrueCrtTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("ParticleClipLoader Test", [this] {
        window_->requestTitle("Feature Showcase > ParticleClipLoader Test");
        subGame_ = std::make_shared<feature_showcase::ParticleClipLoaderTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("Particle3D Test", [this] {
        window_->requestTitle("Feature Showcase > Particle3D Test");
        subGame_ = std::make_shared<feature_showcase::Particle3DTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("Beam2D Test", [this] {
        window_->requestTitle("Feature Showcase > Beam2D Test");
        subGame_ = std::make_shared<feature_showcase::Beam2DTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("HTTPClient Test", [this] {
        window_->requestTitle("Feature Showcase > HTTPClient Test");
        subGame_ = std::make_shared<feature_showcase::HTTPClientTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("AudioClip Test", [this] {
        window_->requestTitle("Feature Showcase > AudioClip Test");
        subGame_ = std::make_shared<feature_showcase::AudioClipTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("Texture2DLoader Test", [this] {
        window_->requestTitle("Feature Showcase > Texture2DLoader Test");
        subGame_ = std::make_shared<feature_showcase::Texture2DLoaderTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("TextureAtlasDynamic Test", [this] {
        window_->requestTitle("Feature Showcase > TextureAtlasDynamic Test");
        subGame_ = std::make_shared<feature_showcase::TextureAtlasDynamicTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("TextureAtlasStatic Test", [this] {
        window_->requestTitle("Feature Showcase > TextureAtlasStatic Test");
        subGame_ = std::make_shared<feature_showcase::TextureAtlasStaticTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("SVGDecode Test", [this] {
        window_->requestTitle("Feature Showcase > SVGDecode Test");
        subGame_ = std::make_shared<feature_showcase::SVGDecodeTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("VoxelModel Test", [this] {
        window_->requestTitle("Feature Showcase > VoxelModel Test");
        subGame_ = std::make_shared<feature_showcase::VoxelModelTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("Gamepad Test", [this] {
        window_->requestTitle("Feature Showcase > Gamepad Test");
        subGame_ = std::make_shared<feature_showcase::GamepadTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("Skeletal2D Test", [this] {
        window_->requestTitle("Feature Showcase > Skeletal2D Test");
        subGame_ = std::make_shared<feature_showcase::Skeletal2DTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("Skinning2D Test", [this] {
        window_->requestTitle("Feature Showcase > Skinning2D Test");
        subGame_ = std::make_shared<feature_showcase::Skinning2DTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("AnimationGraph Test", [this] {
        window_->requestTitle("Feature Showcase > AnimationGraph Test");
        subGame_ = std::make_shared<feature_showcase::AnimationGraphTest>(gameHost_, fs_);
    });
    buttons_.emplace_back("Bug Issue #49", [this] {
        window_->requestTitle("Feature Showcase > Bug Issue #49 Test");
        subGame_ = std::make_shared<feature_showcase::BugIssue49Test>(gameHost_, fs_);
    });

    hudButtons_.emplace_back("Back", [this] {
        window_->requestTitle("Feature Showcase");
        subGame_.reset();
    });

    auto mouse = gameHost_->getMouse();

    fpsTimer_ = std::make_shared<Timer>(clock_);
    fpsTimer_->setInterval(std::chrono::milliseconds(150));
    connect_(fpsTimer_->elapsed, [this] {
        footerString_ = pomdog::format("{:.2f} fps", clock_->getFrameRate());
    });

    return nullptr;
}

void GameMain::update()
{
    const auto mouse = gameHost_->getMouse();
    const auto clientBounds = window_->getClientBounds();

    // NOTE: Combine mouse and touch into a single pointer so the menu works
    // with both clicks and taps. Positions are in logical pixels.
    gestureTracker_.update(getPrimaryGestureState(*mouse, gameHost_->getTouchscreen().get()));

    // NOTE: Wheel deltas are in notches. Drag deltas and client bounds are in logical pixels.
    const auto currentScrollWheel = mouse->getScrollY();
    const auto wheelDelta = currentScrollWheel - prevScrollWheel_;
    prevScrollWheel_ = currentScrollWheel;
    constexpr f64 pixelsPerNotch = 20.0;
    updateMenuLayout(clientBounds.height, wheelDelta * pixelsPerNotch + gestureTracker_.getDragDelta().y);

    // NOTE: Convert to the menu's coordinate space (origin at the bottom-left).
    auto position = gestureTracker_.getPosition();
    position.y = clientBounds.height - position.y;

    if (subGame_) {
        for (auto& button : hudButtons_) {
            button.Selected = button.Rect.contains(position);
        }
    }
    else {
        for (auto& button : buttons_) {
            button.Selected = button.Rect.contains(position);
        }
    }

    // NOTE: Tap / click detection. A press that does not move far is treated as
    // a tap and triggers the button under the pointer on release; a press that
    // drags is treated as a scroll gesture and does not click.
    if (gestureTracker_.pressedThisFrame()) {
        pressOriginInView_ = position;
        isTapCandidate_ = true;
    }
    if (isTapCandidate_ && gestureTracker_.isPressed()) {
        constexpr int tapMoveThreshold = 8;
        const auto moved = position - pressOriginInView_;
        if ((moved.x > tapMoveThreshold) || (moved.x < -tapMoveThreshold) ||
            (moved.y > tapMoveThreshold) || (moved.y < -tapMoveThreshold)) {
            isTapCandidate_ = false;
        }
    }
    if (gestureTracker_.releasedThisFrame() && isTapCandidate_) {
        isTapCandidate_ = false;
        // NOTE: Hit-test against the press position. On touch release the
        // pointer position falls back to the mouse, so the press position is
        // the reliable tap location.
        if (subGame_) {
            for (auto& button : hudButtons_) {
                if (button.Rect.contains(pressOriginInView_)) {
                    button.OnClicked();
                }
            }
        }
        else {
            for (auto& button : buttons_) {
                if (button.Rect.contains(pressOriginInView_)) {
                    button.OnClicked();
                    if (subGame_) {
                        if (auto err = subGame_->initialize(gameHost_); err != nullptr) {
                            pomdog::console::eprintln("failed to initialize game: {}", err->toString());
                            subGame_.reset();
                        }
                    }
                }
            }
        }
    }

    // NOTE: Update the scene after the menu, so that a scene opened in this
    // frame is updated before its first draw. Otherwise the scene draws its
    // buffers before it writes them, and they may still hold the vertices of
    // a scene closed earlier.
    if (subGame_) {
        subGame_->update();
    }
}

void GameMain::updateMenuLayout(i32 clientHeight, f64 scrollDelta)
{
    constexpr i32 margin = 8;
    constexpr i32 buttonHeight = 28;
    constexpr i32 gap = 5;
    constexpr i32 stride = buttonHeight + gap;
    const i32 contentHeight = 2 * margin + static_cast<i32>(buttons_.size()) * stride - gap;
    const f64 maxScroll = static_cast<f64>(std::max(0, contentHeight - clientHeight));
    scrollY_ = std::clamp(scrollY_ + scrollDelta, -maxScroll, 0.0);

    const auto layout = [](std::vector<Button>& buttons, i32 width, i32 y) {
        for (auto& button : buttons) {
            button.Rect = Rect2D{10, y, width, buttonHeight};
            y -= stride;
        }
    };
    const i32 firstY = clientHeight - margin - buttonHeight;
    layout(buttons_, 400, firstY - static_cast<i32>(scrollY_));
    layout(hudButtons_, 80, firstY);
}

void GameMain::draw()
{
    commandQueue_->reset();

    if (subGame_) {
        subGame_->draw();
    }

    drawMenu();
    commandQueue_->pushBackCommandList(commandList_);

    commandQueue_->executeCommandLists();
    commandQueue_->present();
}

void GameMain::drawMenu()
{
    auto presentationParameters = graphicsDevice_->getPresentationParameters();

    // NOTE: The viewport always covers the full back buffer in physical pixels.
    gpu::Viewport viewport = {0, 0, presentationParameters.backBufferWidth, presentationParameters.backBufferHeight};

    // NOTE: The menu is laid out and hit-tested in logical pixels (see
    // updateMenuLayout / update), so the projection uses the logical client
    // size. The GPU stretches the result across the physical viewport, keeping
    // text crisp while matching mouse / touch coordinates.
    const auto clientBounds = window_->getClientBounds();

    auto projectionMatrix = Matrix4x4::createOrthographicLH(
        static_cast<f32>(clientBounds.width),
        static_cast<f32>(clientBounds.height),
        0.0f,
        100.0f);

    auto viewMatrix = Matrix4x4::createTranslation(Vector3{
        static_cast<f32>(-clientBounds.width) * 0.5f,
        static_cast<f32>(-clientBounds.height) * 0.5f,
        0.0f});

    auto viewProjection = viewMatrix * projectionMatrix;

    const auto fontSDFParameters = [&]() -> auto {
        auto sdf = computeSpriteFontSDFParameters(SpriteFontSDFDesc{
            .fontSize = 32.0f,
            .effectiveScale = window_->getPixelRatio(),
            .weight = 0.05f,
            .outlineThickness = 2.0f,
        });
        return sdf;
    }();

    auto drawButton = [this, &fontSDFParameters](const Button& button) {
        {
            Color color = Color{121, 120, 118, 255};
            if (button.Selected) {
                color = math::lerp(
                    Color{160, 160, 160, 255},
                    Color{191, 190, 180, 255},
                    0.5f + 0.5f * std::cos(math::TwoPi<f32> * static_cast<f32>(timer_->getTotalTime().count())));
            }

            primitiveBatch_->drawRectangle(
                Vector2{static_cast<f32>(button.Rect.x), static_cast<f32>(button.Rect.y)},
                static_cast<f32>(button.Rect.width),
                static_cast<f32>(button.Rect.height),
                Vector2{0.0f, 0.0f}, color);
        }
        {
            Vector2 position = {static_cast<f32>(button.Rect.x), static_cast<f32>(button.Rect.y)};

            Color color = Color{221, 220, 218, 255};
            if (button.Selected) {
                color = Color::createWhite();
            }

            position.x += 10.0f;
            position.y += 9.0f;

            spriteFont_->draw(
                graphicsDevice_,
                *spriteBatch_,
                button.Text,
                position,
                SpriteFontDrawParameters{
                    .color = color,
                    .outlineColor = Color{84, 81, 89, 255},
                    .fontSmoothing = fontSDFParameters.fontSmoothing,
                    .fontWeight = fontSDFParameters.fontWeight,
                    .outlineWeight = fontSDFParameters.outlineWeight,
                    .scale = Vector2{0.625f, 0.625f},
                });
        }
    };

    commandList_->reset();
    commandList_->beginRenderPass({
        .colorAttachments = {gpu::ColorAttachment{
            .texture = graphicsDevice_->getBackBuffer(),
            // NOTE: Draw the menu over the sub game's output when one is running.
            .loadOp = subGame_ ? gpu::AttachmentLoadOp::Load : gpu::AttachmentLoadOp::Clear,
            .storeOp = gpu::AttachmentStoreOp::Store,
            .clearValue = Color{60, 60, 60, 255}.toVector4(),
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
    primitiveBatch_->reset();
    primitiveBatch_->setTransform(viewProjection);
    spriteBatch_->reset();
    spriteBatch_->setTransform(viewProjection);
    if (subGame_) {
        for (const auto& button : hudButtons_) {
            drawButton(button);
        }

        spriteFont_->draw(
            graphicsDevice_,
            *spriteBatch_,
            footerString_,
            Vector2{static_cast<f32>(clientBounds.width) - 8.0f, 8.0f},
            SpriteFontDrawParameters{
                .color = Color::createWhite(),
                .outlineColor = Color{34, 31, 29, 255},
                .fontSmoothing = fontSDFParameters.fontSmoothing,
                .fontWeight = fontSDFParameters.fontWeight,
                .outlineWeight = fontSDFParameters.outlineWeight,
                .originPivot = Vector2{1.0f, 0.0f},
                .scale = Vector2{0.625f, 0.625f},
            });
    }
    else {
        for (const auto& button : buttons_) {
            drawButton(button);
        }
    }
    primitiveBatch_->flush(commandList_, primitivePipeline_);
    primitiveBatch_->submit(graphicsDevice_);
    spriteBatch_->flush(commandList_, spritePipeline_);
    spriteBatch_->submit(graphicsDevice_);

    commandList_->endRenderPass();
    commandList_->close();
}

} // namespace feature_showcase
