#include "basic_effect_test.h"
#include "pomdog/graphics/basic_effect.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <cmath>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace feature_showcase {

BasicEffectTest::BasicEffectTest(const std::shared_ptr<GameHost>& gameHostIn, const std::shared_ptr<vfs::FileSystemContext>& fs)
    : gameHost_(gameHostIn)
    , fs_(fs)
    , graphicsDevice_(gameHostIn->getGraphicsDevice())
    , commandQueue_(gameHostIn->getCommandQueue())
{
}

std::unique_ptr<Error>
BasicEffectTest::initialize(const std::shared_ptr<GameHost>& /*gameHost*/)
{
    auto clock = gameHost_->getClock();

    // NOTE: Create graphics command list
    if (auto [commandList, err] = graphicsDevice_->createCommandList(); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create graphics command list");
    }
    else {
        commandList_ = std::move(commandList);
    }

    // NOTE: Load texture from image file
    if (auto [texture, err] = loadTexture2D(fs_, graphicsDevice_, "/assets/textures/pomdog.png"); err != nullptr) {
        return errors::wrap(std::move(err), "failed to load texture");
    }
    else {
        texture_ = std::move(texture);
    }

    {
        using VertexCombined = BasicEffect::VertexPositionNormalTexture;

        // NOTE: Create vertex buffer
        std::array<VertexCombined, 20> verticesCombo = {{
            // top
            {Vector3{0.0f, 1.0f, 0.0f}, Vector3{0.0f, 1.0f, 0.0f}, Vector2{0.0f, 1.0f}},
            {Vector3{1.0f, 1.0f, 0.0f}, Vector3{0.0f, 1.0f, 0.0f}, Vector2{1.0f, 1.0f}},
            {Vector3{1.0f, 1.0f, 1.0f}, Vector3{0.0f, 1.0f, 0.0f}, Vector2{1.0f, 0.0f}},
            {Vector3{0.0f, 1.0f, 1.0f}, Vector3{0.0f, 1.0f, 0.0f}, Vector2{0.0f, 0.0f}},

            // left
            {Vector3{0.0f, 0.0f, 1.0f}, Vector3{-1.0f, 0.0f, 0.0f}, Vector2{0.0f, 1.0f}},
            {Vector3{0.0f, 0.0f, 0.0f}, Vector3{-1.0f, 0.0f, 0.0f}, Vector2{1.0f, 1.0f}},
            {Vector3{0.0f, 1.0f, 0.0f}, Vector3{-1.0f, 0.0f, 0.0f}, Vector2{1.0f, 0.0f}},
            {Vector3{0.0f, 1.0f, 1.0f}, Vector3{-1.0f, 0.0f, 0.0f}, Vector2{0.0f, 0.0f}},

            // right
            {Vector3{1.0f, 0.0f, 1.0f}, Vector3{1.0f, 0.0f, 0.0f}, Vector2{0.0f, 0.0f}},
            {Vector3{1.0f, 0.0f, 0.0f}, Vector3{1.0f, 0.0f, 0.0f}, Vector2{1.0f, 0.0f}},
            {Vector3{1.0f, 1.0f, 0.0f}, Vector3{1.0f, 0.0f, 0.0f}, Vector2{1.0f, 1.0f}},
            {Vector3{1.0f, 1.0f, 1.0f}, Vector3{1.0f, 0.0f, 0.0f}, Vector2{0.0f, 1.0f}},

            // front
            {Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, -1.0f}, Vector2{0.0f, 0.0f}},
            {Vector3{1.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, -1.0f}, Vector2{1.0f, 0.0f}},
            {Vector3{1.0f, 1.0f, 0.0f}, Vector3{0.0f, 0.0f, -1.0f}, Vector2{1.0f, 1.0f}},
            {Vector3{0.0f, 1.0f, 0.0f}, Vector3{0.0f, 0.0f, -1.0f}, Vector2{0.0f, 1.0f}},

            // back
            {Vector3{0.0f, 0.0f, 1.0f}, Vector3{0.0f, 0.0f, 1.0f}, Vector2{0.0f, 0.0f}},
            {Vector3{1.0f, 0.0f, 1.0f}, Vector3{0.0f, 0.0f, 1.0f}, Vector2{1.0f, 0.0f}},
            {Vector3{1.0f, 1.0f, 1.0f}, Vector3{0.0f, 0.0f, 1.0f}, Vector2{1.0f, 1.0f}},
            {Vector3{0.0f, 1.0f, 1.0f}, Vector3{0.0f, 0.0f, 1.0f}, Vector2{0.0f, 1.0f}},
        }};

        if (auto [vertexBuffer1, err] = graphicsDevice_->createVertexBuffer(
                verticesCombo.data(),
                static_cast<u32>(verticesCombo.size()),
                sizeof(VertexCombined),
                gpu::BufferUsage::Immutable);
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to create vertex buffer");
        }
        else {
            vertexBuffer1_ = std::move(vertexBuffer1);
        }
    }
    {
        using VertexCombined = BasicEffect::VertexPositionColor;

        // NOTE: Create vertex buffer
        std::array<VertexCombined, 20> verticesCombo = {{
            // top
            {Vector3{0.0f, 1.0f, 0.0f}, Color::createWhite().toVector4()},
            {Vector3{1.0f, 1.0f, 0.0f}, Color::createWhite().toVector4()},
            {Vector3{1.0f, 1.0f, 1.0f}, Color::createWhite().toVector4()},
            {Vector3{0.0f, 1.0f, 1.0f}, Color::createWhite().toVector4()},

            // left
            {Vector3{0.0f, 0.0f, 1.0f}, Color::createYellow().toVector4()},
            {Vector3{0.0f, 0.0f, 0.0f}, Color::createYellow().toVector4()},
            {Vector3{0.0f, 1.0f, 0.0f}, Color::createYellow().toVector4()},
            {Vector3{0.0f, 1.0f, 1.0f}, Color::createYellow().toVector4()},

            // right
            {Vector3{1.0f, 0.0f, 1.0f}, Color::createRed().toVector4()},
            {Vector3{1.0f, 0.0f, 0.0f}, Color::createRed().toVector4()},
            {Vector3{1.0f, 1.0f, 0.0f}, Color::createRed().toVector4()},
            {Vector3{1.0f, 1.0f, 1.0f}, Color::createRed().toVector4()},

            // front
            {Vector3{0.0f, 0.0f, 0.0f}, Color::createBlue().toVector4()},
            {Vector3{1.0f, 0.0f, 0.0f}, Color::createBlue().toVector4()},
            {Vector3{1.0f, 1.0f, 0.0f}, Color::createBlue().toVector4()},
            {Vector3{0.0f, 1.0f, 0.0f}, Color::createBlue().toVector4()},

            // back
            {Vector3{0.0f, 0.0f, 1.0f}, Color::createRed().toVector4()},
            {Vector3{1.0f, 0.0f, 1.0f}, Color::createYellow().toVector4()},
            {Vector3{1.0f, 1.0f, 1.0f}, Color::createBlue().toVector4()},
            {Vector3{0.0f, 1.0f, 1.0f}, Color::createWhite().toVector4()},
        }};

        if (auto [vertexBuffer2, err] = graphicsDevice_->createVertexBuffer(
                verticesCombo.data(),
                static_cast<u32>(verticesCombo.size()),
                sizeof(VertexCombined),
                gpu::BufferUsage::Immutable);
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to create vertex buffer");
        }
        else {
            vertexBuffer2_ = std::move(vertexBuffer2);
        }
    }
    {
        // NOTE: Create index buffer
        std::array<std::uint16_t, 30> indices = {{// NOTE: index data for a cube
            // top
            3, 1, 0,
            2, 1, 3,

            // left
            7, 5, 4,
            6, 5, 7,

            // right
            10, 8, 9,
            11, 8, 10,

            // front
            15, 13, 12,
            14, 13, 15,

            // back
            18, 16, 17,
            19, 16, 18}};

        if (auto [indexBuffer, err] = graphicsDevice_->createIndexBuffer(
                gpu::IndexFormat::UInt16,
                indices.data(),
                static_cast<u32>(indices.size()),
                gpu::BufferUsage::Immutable);
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to create index buffer");
        }
        else {
            indexBuffer_ = std::move(indexBuffer);
        }
    }
    {
        // NOTE: Create constant buffer
        if (auto [modelConstantBuffer, err] = graphicsDevice_->createConstantBuffer(
                sizeof(BasicEffect::ModelConstantBuffer),
                gpu::BufferUsage::Dynamic);
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to create constant buffer");
        }
        else {
            modelConstantBuffer_ = std::move(modelConstantBuffer);
        }

        if (auto [worldConstantBuffer, err] = graphicsDevice_->createConstantBuffer(
                sizeof(BasicEffect::WorldConstantBuffer),
                gpu::BufferUsage::Dynamic);
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to create constant buffer");
        }
        else {
            worldConstantBuffer_ = std::move(worldConstantBuffer);
        }
    }
    {
        // NOTE: Create sampler state
        if (auto [sampler, err] = graphicsDevice_->createSamplerState(
                gpu::SamplerDesc::createLinearClamp());
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to create sampler state");
        }
        else {
            sampler_ = std::move(sampler);
        }
    }
    {
        auto presentationParameters = graphicsDevice_->getPresentationParameters();

        BasicEffect::BasicEffectVariant variant = BasicEffect::BasicEffectVariant::PositionNormalTexture;

        auto [effectDesc, basicEffectErr] = BasicEffect::createBasicEffect(fs_, graphicsDevice_, variant);
        if (basicEffectErr != nullptr) {
            return errors::wrap(std::move(basicEffectErr), "failed to create basic effect");
        }
        const gpu::PipelineDesc pipelineDesc = {
            .vertexShader = std::move(effectDesc.vertexShader),
            .pixelShader = std::move(effectDesc.pixelShader),
            .inputLayout = std::move(effectDesc.inputLayout),
            .primitiveTopology = gpu::PrimitiveTopology::TriangleList,
            .blendState = gpu::BlendDesc::createNonPremultiplied(),
            .rasterizerState = gpu::RasterizerDesc::createCullCounterClockwise(),
            .depthStencilState = gpu::DepthStencilDesc::createReadWriteDepth(),
            .renderTargetViewFormats = {presentationParameters.backBufferFormat},
            .depthStencilViewFormat = presentationParameters.depthStencilFormat,
        };

        // NOTE: Create pipeline state
        if (auto [pipelineState1, err] = graphicsDevice_->createPipelineState(pipelineDesc); err != nullptr) {
            return errors::wrap(std::move(err), "failed to create pipeline state");
        }
        else {
            pipelineState1_ = std::move(pipelineState1);
        }
    }
    {
        auto presentationParameters = graphicsDevice_->getPresentationParameters();

        BasicEffect::BasicEffectVariant variant = BasicEffect::BasicEffectVariant::PositionColor;

        auto [effectDesc, basicEffectErr] = BasicEffect::createBasicEffect(fs_, graphicsDevice_, variant);
        if (basicEffectErr != nullptr) {
            return errors::wrap(std::move(basicEffectErr), "failed to create basic effect");
        }
        const gpu::PipelineDesc pipelineDesc = {
            .vertexShader = std::move(effectDesc.vertexShader),
            .pixelShader = std::move(effectDesc.pixelShader),
            .inputLayout = std::move(effectDesc.inputLayout),
            .primitiveTopology = gpu::PrimitiveTopology::TriangleList,
            .blendState = gpu::BlendDesc::createNonPremultiplied(),
            .rasterizerState = gpu::RasterizerDesc::createCullCounterClockwise(),
            .depthStencilState = gpu::DepthStencilDesc::createReadWriteDepth(),
            .renderTargetViewFormats = {presentationParameters.backBufferFormat},
            .depthStencilViewFormat = presentationParameters.depthStencilFormat,
        };

        // NOTE: Create pipeline state
        if (auto [pipelineState2, err] = graphicsDevice_->createPipelineState(pipelineDesc); err != nullptr) {
            return errors::wrap(std::move(err), "failed to create pipeline state");
        }
        else {
            pipelineState2_ = std::move(pipelineState2);
        }
    }

    return nullptr;
}

void BasicEffectTest::update()
{
    auto presentationParameters = graphicsDevice_->getPresentationParameters();

    constexpr f32 rotateSpeed = 0.5f;

    auto projectionMatrix = Matrix4x4::createPerspectiveFieldOfViewLH(
        math::toRadian(45.0f),
        static_cast<f32>(presentationParameters.backBufferWidth) / static_cast<f32>(presentationParameters.backBufferHeight),
        0.01f,
        1000.0f);

    auto cameraPosition = Vector3{0.0f, 6.0f, 0.0f};
    auto cameraDirection = Vector3{0.0f, -1.0f, 1.0f};
    auto viewMatrix = Matrix4x4::createLookAtLH(cameraPosition, cameraPosition + cameraDirection, Vector3::createUnitY());

    auto lightDirection = math::normalize(Vector3{-0.5f, -1.0f, 0.5f});

    // NOTE: Update constant buffer for world
    BasicEffect::WorldConstantBuffer worldConstants;
    worldConstants.viewProjection = viewMatrix * projectionMatrix;
    worldConstants.view = viewMatrix;
    worldConstants.projection = projectionMatrix;
    worldConstants.inverseView = math::invert(viewMatrix);
    worldConstants.lightDirection = Vector4{lightDirection, 0.0f};
    worldConstantBuffer_->setData(0, gpu::makeByteSpan(worldConstants));

    auto time = static_cast<f32>(gameHost_->getClock()->getTotalGameTime().count());
    auto rotateY = Turn32{rotateSpeed * time};

    const auto mouse = gameHost_->getMouse();
    const auto gesture = getPrimaryGestureState(*mouse, gameHost_->getTouchscreen().get());
    if (gesture.pressed) {
        // NOTE: Normalize the pointer position by the logical client width so
        // the rotation tracks the mouse or touch regardless of DPI.
        const auto clientBounds = gameHost_->getWindow()->getClientBounds();
        rotateY = -Turn32{static_cast<f32>(gesture.position.x) / static_cast<f32>(clientBounds.width)};
    }

    auto modelMatrix =
        Matrix4x4::createTranslation(Vector3{-0.5f, -0.5f, -0.5f}) *
        Matrix4x4::createScale(1.0f + std::cos(time * 5.0f) * 0.1f) *
        Matrix4x4::createRotationY(rotateY) *
        Matrix4x4::createTranslation(Vector3{0.0f, 0.0f, 6.0f});

    constexpr float metalness = 0.1f;

    // NOTE: Update constant buffer for model
    BasicEffect::ModelConstantBuffer modelConstants;
    modelConstants.model = modelMatrix;
    modelConstants.material = Vector4{metalness, 0.0f, 0.0f, 0.0f};
    modelConstants.color = Vector4{1.0f, 1.0f, 1.0f, 1.0f};
    modelConstantBuffer_->setData(0, gpu::makeByteSpan(modelConstants));
}

void BasicEffectTest::draw()
{
    auto presentationParameters = graphicsDevice_->getPresentationParameters();

    gpu::Viewport viewport = {0, 0, presentationParameters.backBufferWidth, presentationParameters.backBufferHeight};

    const auto mouse = gameHost_->getMouse();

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
    commandList_->setConstantBuffer(0, modelConstantBuffer_);
    commandList_->setConstantBuffer(1, worldConstantBuffer_);
    commandList_->setSamplerState(0, sampler_);
    commandList_->setTexture(0, texture_);
    if (mouse->isButtonDown(MouseButtons::Right)) {
        commandList_->setVertexBuffer(0, vertexBuffer2_);
        commandList_->setPipelineState(pipelineState2_);
    }
    else {
        commandList_->setVertexBuffer(0, vertexBuffer1_);
        commandList_->setPipelineState(pipelineState1_);
    }
    commandList_->setIndexBuffer(indexBuffer_);
    commandList_->drawIndexed(indexBuffer_->getIndexCount(), 0);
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
