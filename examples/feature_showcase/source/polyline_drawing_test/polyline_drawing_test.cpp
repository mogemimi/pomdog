#include "polyline_drawing_test.h"

namespace feature_showcase {

PolylineDrawingTest::PolylineDrawingTest(const std::shared_ptr<GameHost>& gameHostIn, const std::shared_ptr<vfs::FileSystemContext>& fs)
    : gameHost_(gameHostIn)
    , fs_(fs)
    , graphicsDevice_(gameHostIn->getGraphicsDevice())
    , commandQueue_(gameHostIn->getCommandQueue())
{
}

std::unique_ptr<Error>
PolylineDrawingTest::initialize(const std::shared_ptr<GameHost>& /*gameHost*/)
{
    auto clock = gameHost_->getClock();

    // NOTE: Create graphics command list
    if (auto [commandList, err] = graphicsDevice_->createCommandList(); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create graphics command list");
    }
    else {
        commandList_ = std::move(commandList);
    }

    if (auto [p, err] = createPolylinePipeline(fs_, graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create PolylinePipeline");
    }
    else {
        linePipeline_ = std::move(p);
    }
    if (auto [p, err] = createPolylineBatch(graphicsDevice_); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create PolylineBatch");
    }
    else {
        lineBatch_ = std::move(p);
    }

    return nullptr;
}

void PolylineDrawingTest::update()
{
    const auto mouse = gameHost_->getMouse();
    const auto gesture = getPrimaryGestureState(*mouse, gameHost_->getTouchscreen().get());
    const auto clientBounds = gameHost_->getWindow()->getClientBounds();

    const auto width = clientBounds.width;
    const auto height = clientBounds.height;
    const auto pointerPos = gesture.position;
    const auto pos = math::toVector2(Point2D{pointerPos.x - (width / 2), (height / 2) - pointerPos.y});

    polylineClosed_ = !gesture.pressed;

    // NOTE: The right button (mouse only) clears the polyline.
    if (mouse->isButtonDown(MouseButtons::Right)) {
        path_.clear();
    }

    lineWidth_ = std::clamp(lineWidth_ + static_cast<f32>(mouse->getScrollDeltaY() * 2.5), 0.5f, 40.0f);

    if (gesture.pressed) {
        if (path_.empty()) {
            path_.push_back(pos);
            path_.push_back(pos);
        }
        else if (math::distanceSquared(pos, path_[path_.size() - 2]) > 10.0f) {
            path_.back() = pos;
            path_.push_back(pos);
        }
    }

    if (!path_.empty()) {
        path_.back() = pos;
    }
}

void PolylineDrawingTest::draw()
{
    auto presentationParameters = graphicsDevice_->getPresentationParameters();
    const auto clientBounds = gameHost_->getWindow()->getClientBounds();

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

    auto projectionMatrix = Matrix4x4::createOrthographicLH(
        static_cast<f32>(clientBounds.width),
        static_cast<f32>(clientBounds.height),
        0.0f,
        100.0f);

    float thickness = lineWidth_ / static_cast<f32>(clientBounds.width);

    lineBatch_->reset();
    lineBatch_->setTransform(projectionMatrix);
    lineBatch_->drawPath(path_, polylineClosed_, Color{255, 255, 255, 200}, thickness, Color{225, 255, 155, 40});
    lineBatch_->flush(commandList_, linePipeline_);
    lineBatch_->submit(graphicsDevice_);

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
