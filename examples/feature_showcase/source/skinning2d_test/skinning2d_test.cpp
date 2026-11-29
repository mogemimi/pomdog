#include "skinning2d_test.h"
#include "pomdog/experimental/skeletal2d/animation_clip.h"
#include "pomdog/experimental/skeletal2d/animation_clip_data.h"
#include "pomdog/experimental/skeletal2d/animation_loader.h"
#include "pomdog/experimental/skeletal2d/skeleton_data.h"
#include "pomdog/experimental/skeletal2d/skeleton_helper.h"
#include "pomdog/experimental/skeletal2d/skeleton_loader.h"
#include "pomdog/experimental/skeletal2d/skin_data.h"
#include "pomdog/experimental/skeletal2d/skin_loader.h"
#include "pomdog/experimental/skeletal2d/skinned_mesh_loader.h"
#include "pomdog/experimental/texture_atlas/texture_atlas.h"
#include "pomdog/graphics/basic_effect.h"
#include "pomdog/utility/string_hash64.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <random>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace feature_showcase {

Skinning2DTest::Skinning2DTest(const std::shared_ptr<GameHost>& gameHostIn, const std::shared_ptr<vfs::FileSystemContext>& fs)
    : gameHost_(gameHostIn)
    , fs_(fs)
    , graphicsDevice_(gameHostIn->getGraphicsDevice())
    , commandQueue_(gameHostIn->getCommandQueue())
{
}

std::unique_ptr<Error>
Skinning2DTest::initialize(const std::shared_ptr<GameHost>& /*gameHost*/)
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
        computeStringHash64("skeletal2d/maidgun/maidgun.tileset"),
        computeStringHash64("skeletal2d/maidgun/maidgun.png"));
    if (textureAtlasErr != nullptr) {
        return errors::wrap(std::move(textureAtlasErr), "failed to load texture atlas");
    }
    texture_ = textureAtlas->getTexture();

    // NOTE: Load skeletal animation data
    auto [skeletonData, skeletonDataErr] = skeletal2d::loadSkeletonData(fs_, "/assets/skeletal2d/maidgun/maidgun.skeleton_skel2d");
    if (skeletonDataErr != nullptr) {
        return errors::wrap(std::move(skeletonDataErr), "failed to load skeleton file");
    }
    auto [skinData, skinDataErr] = skeletal2d::loadSkinData(fs_, "/assets/skeletal2d/maidgun/maidgun.skin_skel2d");
    if (skinDataErr != nullptr) {
        return errors::wrap(std::move(skinDataErr), "failed to load skin file");
    }
    auto [clipData, clipDataErr] = skeletal2d::loadAnimationClipData(fs_, "/assets/skeletal2d/maidgun/maidgun.clip_skel2d");
    if (clipDataErr != nullptr) {
        return errors::wrap(std::move(clipDataErr), "failed to load clip file");
    }

    {
        skeleton_ = std::make_shared<skeletal2d::Skeleton>(skeletal2d::createSkeleton(*skeletonData));

        // NOTE: Create bind pose
        skeletonPose_ = std::make_shared<skeletal2d::SkeletonPose>(skeletal2d::SkeletonPose::createBindPose(*skeleton_));

        // NOTE: Create animation clip and animation state
        auto [animationClip, clipErr] = skeletal2d::createAnimationClip(*clipData, textureAtlas, "Run");
        if (clipErr != nullptr) {
            return errors::wrap(std::move(clipErr), "failed to create animation clip");
        }
        animationState_ = std::make_shared<skeletal2d::AnimationState>(animationClip, 1.0f, true);

        // NOTE: Initialize global pose
        globalPose_ = skeletal2d::SkeletonHelper::toGlobalPose(*skeleton_, *skeletonPose_);

#if 1
        // FIXME: Isn't a bind pose required?
        for (auto& m : globalPose_) {
            m = Matrix3x2::createIdentity();
        }
#endif

        // NOTE: Create skinned mesh
        auto textureSize = Vector2{static_cast<float>(texture_->getWidth()), static_cast<float>(texture_->getHeight())};
        auto [skinnedMeshData, skinnedMeshErr] = skeletal2d::createSkinnedMesh(
            globalPose_,
            *skinData,
            *textureAtlas,
            textureSize,
            "default");
        if (skinnedMeshErr != nullptr) {
            return errors::wrap(std::move(skinnedMeshErr), "failed to create skinned mesh data");
        }
        skinnedMesh_ = std::move(skinnedMeshData);

        // NOTE: Add new skeleton animation to animation system
        animationSystem_.add(animationState_, skeleton_, skeletonPose_, nullptr);
    }

    {
        using VertexCombined = BasicEffect::VertexPositionTexture;

        // NOTE: Create vertex buffer
        if (auto [vertexBuffer, err] = graphicsDevice_->createVertexBuffer(
                skinnedMesh_.vertices.data(),
                static_cast<u32>(skinnedMesh_.vertices.size()),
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
        if (auto [indexBuffer, err] = graphicsDevice_->createIndexBuffer(
                gpu::IndexFormat::UInt16,
                skinnedMesh_.indices.data(),
                static_cast<u32>(skinnedMesh_.indices.size()),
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
        if (auto [sampler, err] = graphicsDevice_->createSamplerState(
                gpu::SamplerDesc::createLinearClamp());
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to create sampler state");
        }
        else {
            sampler_ = std::move(sampler);
        }
    }

    return nullptr;
}

void Skinning2DTest::update()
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
    vertices.reserve(skinnedMesh_.vertices.size());

    for (const auto& skinVertex : skinnedMesh_.vertices) {
        using Vertex = BasicEffect::VertexPositionTexture;

        auto skinning = Matrix3x2{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        for (int i = 0; i < 4; i++) {
            const auto jointIndex = skinVertex.joints[i];
            if (jointIndex < 0) {
                break;
            }

            const auto& boneMatrix = globalPose_[jointIndex];
            skinning += boneMatrix * skinVertex.weights[i];
        }

#if 1
        // FIXME: Ignore weighted blending.
        skinning = globalPose_[skinVertex.joints.front()];
#endif

        auto skinPos = Vector2{skinVertex.positionTextureCoord.x, skinVertex.positionTextureCoord.y};
        auto position = math::transform(skinPos, skinning);

        Vertex vertex;
        vertex.position = Vector3{position.x, position.y, 0.0f};
        vertex.textureCoordinate = Vector2{skinVertex.positionTextureCoord.z, skinVertex.positionTextureCoord.w};
        vertices.push_back(vertex);
    }

    vertexBuffer_->setData(vertices.data(), static_cast<u32>(vertices.size()));

    // NOTE: Update wireframe line list from the current skinned positions.
    wireframeEffect_.setTriangleMesh(
        graphicsDevice_,
        Color{0, 220, 80, 200},
        static_cast<u32>(skinnedMesh_.indices.size()),
        [&](u32 index) -> Vector3 {
            return vertices[skinnedMesh_.indices[index]].position;
        });
}

void Skinning2DTest::draw()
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
