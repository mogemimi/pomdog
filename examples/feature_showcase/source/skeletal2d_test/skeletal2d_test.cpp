#include "skeletal2d_test.h"
#include "pomdog/experimental/skeletal2d/animation_clip.h"
#include "pomdog/experimental/skeletal2d/animation_clip_data.h"
#include "pomdog/experimental/skeletal2d/animation_loader.h"
#include "pomdog/experimental/skeletal2d/skeleton_data.h"
#include "pomdog/experimental/skeletal2d/skeleton_helper.h"
#include "pomdog/experimental/skeletal2d/skeleton_loader.h"
#include "pomdog/experimental/skeletal2d/skin_data.h"
#include "pomdog/experimental/skeletal2d/skin_loader.h"
#include "pomdog/experimental/texture_atlas/texture_atlas.h"
#include "pomdog/graphics/basic_effect.h"
#include "pomdog/utility/string_hash64.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <random>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace feature_showcase {

Skeletal2DTest::Skeletal2DTest(const std::shared_ptr<GameHost>& gameHostIn, const std::shared_ptr<vfs::FileSystemContext>& fs)
    : gameHost_(gameHostIn)
    , fs_(fs)
    , graphicsDevice_(gameHostIn->getGraphicsDevice())
    , commandQueue_(gameHostIn->getCommandQueue())
{
}

std::unique_ptr<Error>
Skeletal2DTest::initialize(const std::shared_ptr<GameHost>& /*gameHost*/)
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

    // NOTE: Load texture atlas file for skeletal animation model
    auto [textureAtlas, textureAtlasErr] = createTextureAtlas(
        fs_,
        graphicsDevice_,
        computeStringHash64("/assets"),
        computeStringHash64("skeletal2d/maidchan/skeleton.tileset"),
        computeStringHash64("skeletal2d/maidchan/skeleton.png"));
    if (textureAtlasErr != nullptr) {
        return errors::wrap(std::move(textureAtlasErr), "failed to load texture atlas");
    }
    texture_ = textureAtlas->getTexture();

    // NOTE: Load skeletal animation data
    auto [skeletonData, skeletonDataErr] = skeletal2d::loadSkeletonData(fs_, "/assets/skeletal2d/maidchan/skeleton.skeleton_skel2d");
    if (skeletonDataErr != nullptr) {
        return errors::wrap(std::move(skeletonDataErr), "failed to load skeleton file");
    }
    auto [skinData, skinDataErr] = skeletal2d::loadSkinData(fs_, "/assets/skeletal2d/maidchan/skeleton.skin_skel2d");
    if (skinDataErr != nullptr) {
        return errors::wrap(std::move(skinDataErr), "failed to load skin file");
    }
    auto [clipData, clipDataErr] = skeletal2d::loadAnimationClipData(fs_, "/assets/skeletal2d/maidchan/skeleton.clip_skel2d");
    if (clipDataErr != nullptr) {
        return errors::wrap(std::move(clipDataErr), "failed to load clip file");
    }

    {
        skeleton_ = std::make_shared<skeletal2d::Skeleton>(skeletal2d::createSkeleton(*skeletonData));

        // NOTE: Create bind pose
        skeletonPose_ = std::make_shared<skeletal2d::SkeletonPose>(skeletal2d::SkeletonPose::createBindPose(*skeleton_));

        // NOTE: Create animation clip and animation state
        auto [animationClip, clipErr] = skeletal2d::createAnimationClip(*clipData, textureAtlas, "Walk");
        if (clipErr != nullptr) {
            return errors::wrap(std::move(clipErr), "failed to create animation clip");
        }
        animationState_ = std::make_shared<skeletal2d::AnimationState>(animationClip, 1.0f, true);

        // NOTE: Initialize global pose
        globalPose_ = skeletal2d::SkeletonHelper::toGlobalPose(*skeleton_, *skeletonPose_);

        // NOTE: Create skin
        auto [skin, skinErr] = skeletal2d::createSkin(*skinData, *textureAtlas, "default");
        if (skinErr != nullptr) {
            return errors::wrap(std::move(skinErr), "failed to create skin");
        }
        skin_ = std::move(skin);

        // NOTE: Add new skeleton animation to animation system
        animationSystem_.add(animationState_, skeleton_, skeletonPose_, skin_);
    }

    {
        using VertexCombined = BasicEffect::VertexPositionTexture;

        // NOTE: Create vertex buffer
        if (auto [vertexBuffer, err] = graphicsDevice_->createVertexBuffer(
                static_cast<u32>(4 * skin_->getSlots().size()),
                sizeof(VertexCombined),
                gpu::BufferUsage::Dynamic);
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to create vertex buffer");
        }
        else {
            vertexBuffer_ = std::move(vertexBuffer);
        }
    }
    {
        // NOTE: Create index buffer
        std::array<std::uint16_t, 6> quadIndices = {{0, 1, 2, 2, 3, 0}};

        std::vector<std::uint16_t> indices;
        indices.reserve(6 * skin_->getSlots().size());

        for (std::size_t k = 0; k < skin_->getSlots().size(); k++) {
            for (auto i : quadIndices) {
                indices.push_back(i + static_cast<std::uint16_t>(k * 4));
            }
        }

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
        wireframeIndices_ = std::move(indices);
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
        auto presentationParameters = graphicsDevice_->getPresentationParameters();

        BasicEffect::BasicEffectVariant variant = BasicEffect::BasicEffectVariant::PositionTexture;
        {
            auto [effectDesc, basicEffectErr] = BasicEffect::createBasicEffect(fs_, graphicsDevice_, variant);
            if (basicEffectErr != nullptr) {
                return errors::wrap(std::move(basicEffectErr), "failed to create basic effect");
            }
            const gpu::PipelineDesc pipelineDesc = {
                .vertexShader = std::move(effectDesc.vertexShader),
                .pixelShader = std::move(effectDesc.pixelShader),
                .inputLayout = std::move(effectDesc.inputLayout),
                .primitiveTopology = gpu::PrimitiveTopology::TriangleList,
                .blendState = gpu::BlendDesc::createAlphaBlend(),
                .rasterizerState = gpu::RasterizerDesc::createCullCounterClockwise(),
                .depthStencilState = gpu::DepthStencilDesc::createReadWriteDepth(),
                .renderTargetViewFormats = {presentationParameters.backBufferFormat},
                .depthStencilViewFormat = presentationParameters.depthStencilFormat,
            };

            // NOTE: Create pipeline state
            if (auto [pipelineState, err] = graphicsDevice_->createPipelineState(pipelineDesc); err != nullptr) {
                return errors::wrap(std::move(err), "failed to create pipeline state");
            }
            else {
                pipelineState_ = std::move(pipelineState);
            }
        }
        if (auto err = wireframeEffect_.initialize(fs_, graphicsDevice_); err != nullptr) {
            return errors::wrap(std::move(err), "failed to initialize wireframe effect");
        }
    }
    {
        // NOTE: Create sampler state
        if (auto [sampler, err] = graphicsDevice_->createSamplerState(
                gpu::SamplerDesc::createLinearClamp());
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to create pipeline state");
        }
        else {
            sampler_ = std::move(sampler);
        }
    }

    return nullptr;
}

void Skeletal2DTest::update()
{
    auto clock = gameHost_->getClock();
    animationSystem_.update(*clock);

    // NOTE: Global pose generation
    skeletal2d::SkeletonHelper::toGlobalPose(*skeleton_, *skeletonPose_, globalPose_);

    const auto clientBounds = gameHost_->getWindow()->getClientBounds();

    auto projectionMatrix = Matrix4x4::createOrthographicLH(
        static_cast<f32>(clientBounds.width),
        static_cast<f32>(clientBounds.height),
        -1.0f,
        1000.0f);

    auto viewMatrix = Matrix4x4::createIdentity();

    // NOTE: Update constant buffer for world
    BasicEffect::WorldConstantBuffer worldConstants;
    worldConstants.viewProjection = viewMatrix * projectionMatrix;
    worldConstants.inverseView = math::invert(viewMatrix);
    worldConstants.lightDirection = Vector4{Vector3::createUnitZ(), 0.0f};
    worldConstantBuffer_->setData(0, gpu::makeByteSpan(worldConstants));

    constexpr float metalness = 0.1f;

    // NOTE: Update constant buffer for model
    BasicEffect::ModelConstantBuffer modelConstants;
    modelConstants.model = Matrix4x4::createTranslation(Vector3{0.0f, -180.0f, 0.0f});
    modelConstants.material = Vector4{metalness, 0.0f, 0.0f, 0.0f};
    modelConstants.color = Vector4{1.0f, 1.0f, 1.0f, 1.0f};
    modelConstantBuffer_->setData(0, gpu::makeByteSpan(modelConstants));

    std::vector<BasicEffect::VertexPositionTexture> vertices;
    for (const auto& slot : skin_->getSlots()) {
        const auto slotCount = static_cast<int>(skin_->getSlots().size());
        auto layerDepth = static_cast<float>(slotCount - slot.drawOrder) / slotCount;
        auto poseMatrix = globalPose_[*slot.jointIndex];

        using Vertex = BasicEffect::VertexPositionTexture;

        const std::array<Vertex, 4> quadVertices = {{
            {Vector3{0.0f, 0.0f, 0.0f}, Vector2{0.0f, 1.0f}},
            {Vector3{0.0f, 1.0f, 0.0f}, Vector2{0.0f, 0.0f}},
            {Vector3{1.0f, 1.0f, 0.0f}, Vector2{1.0f, 0.0f}},
            {Vector3{1.0f, 0.0f, 0.0f}, Vector2{1.0f, 1.0f}},
        }};

        auto inverseTextureSize = Vector2{1.0f / static_cast<float>(texture_->getWidth()), 1.0f / static_cast<float>(texture_->getHeight())};
        auto subrectPos = Vector2{static_cast<float>(slot.subrect.x), static_cast<float>(slot.subrect.y)};
        auto subrectSize = Vector2{static_cast<float>(slot.subrect.width), static_cast<float>(slot.subrect.height)};
        auto scaling = Matrix3x2::createScale(subrectSize);

        auto translate = Matrix3x2::createTranslation(slot.translate);

        const auto rotate = Matrix3x2::createRotation(slot.rotation);

        auto transformMatrix = scaling * rotate * translate * poseMatrix;

        for (const auto& v : quadVertices) {
            auto pos = Vector2{v.position.x, v.position.y};
            pos = math::transform(pos - slot.origin, transformMatrix);

            auto vertex = v;
            vertex.position = Vector3{pos, layerDepth};
            vertex.textureCoordinate = ((v.textureCoordinate * subrectSize) + subrectPos) * inverseTextureSize;
            vertices.push_back(vertex);
        }
    }

    vertexBuffer_->setData(vertices.data(), static_cast<u32>(vertices.size()));

    // NOTE: Update wireframe line list from the current animated quad positions.
    wireframeEffect_.setTriangleMesh(
        graphicsDevice_,
        Color{0, 220, 80, 200},
        static_cast<u32>(wireframeIndices_.size()),
        [&](u32 index) -> Vector3 {
            return vertices[wireframeIndices_[index]].position;
        });
}

void Skeletal2DTest::draw()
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
    primitiveBatch_->flush(commandList_, primitivePipeline_);
    primitiveBatch_->submit(graphicsDevice_);

    commandList_->setPipelineState(pipelineState_);
    commandList_->setConstantBuffer(0, modelConstantBuffer_);
    commandList_->setConstantBuffer(1, worldConstantBuffer_);
    commandList_->setSamplerState(0, sampler_);
    commandList_->setTexture(0, texture_);
    commandList_->setVertexBuffer(0, vertexBuffer_);
    commandList_->setIndexBuffer(indexBuffer_);
    commandList_->drawIndexed(indexBuffer_->getIndexCount(), 0);

    const auto mouse = gameHost_->getMouse();
    if (mouse->isButtonDown(MouseButtons::Right)) {
        wireframeEffect_.draw(commandList_, modelConstantBuffer_, worldConstantBuffer_);
    }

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
