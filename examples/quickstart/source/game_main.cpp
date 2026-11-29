#include "game_main.h"
#include "pomdog/console/console.h"
#include "pomdog/utility/string_format.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <cmath>
#include <utility>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace quickstart {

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

    // NOTE: Write a message to the console
    pomdog::console::write_line("Hello, quickstart.");

    // NOTE: Set window name
    window_->requestTitle("quickstart");

    // NOTE: Create graphics command list
    if (auto [commandList, err] = graphicsDevice_->createCommandList(); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create graphics command list");
    }
    else {
        commandList_ = std::move(commandList);
    }

    // NOTE: Load a PNG image as texture
    if (auto [texture, err] = loadTexture2D(fs_, graphicsDevice_, "/assets/pomdog.png"); err != nullptr) {
        return errors::wrap(std::move(err), "failed to load texture");
    }
    else {
        texture_ = std::move(texture);
    }

    // NOTE: Create sampler state
    if (auto [sampler, err] = graphicsDevice_->createSamplerState(gpu::SamplerDesc::createLinearClamp()); err != nullptr) {
        return errors::wrap(std::move(err), "failed to create sampler state");
    }
    else {
        sampler_ = std::move(sampler);
    }

    {
        // NOTE: Create vertex buffer
        struct VertexCombined final {
            Vector3 Position;
            Vector2 TextureCoord;
        };

        std::array<VertexCombined, 4> verticesCombo = {{
            VertexCombined{Vector3{-1.0f, -1.0f, 0.0f}, Vector2{0.0f, 1.0f}},
            VertexCombined{Vector3{-1.0f, 1.0f, 0.0f}, Vector2{0.0f, 0.0f}},
            VertexCombined{Vector3{1.0f, 1.0f, 0.0f}, Vector2{1.0f, 0.0f}},
            VertexCombined{Vector3{1.0f, -1.0f, 0.0f}, Vector2{1.0f, 1.0f}},
        }};

        if (auto [vertexBuffer, err] = graphicsDevice_->createVertexBuffer(
                verticesCombo.data(),
                static_cast<u32>(verticesCombo.size()),
                sizeof(VertexCombined),
                gpu::BufferUsage::Immutable);
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to create vertex buffer");
        }
        else {
            vertexBuffer_ = std::move(vertexBuffer);
        }
    }
    {
        // NOTE: Create index buffer
        std::array<u16, 6> indices = {{0, 1, 2, 2, 3, 0}};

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
        if (auto [constantBuffer, err] = graphicsDevice_->createConstantBuffer(
                sizeof(MyShaderConstants),
                gpu::BufferUsage::Dynamic);
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to create constant buffer");
        }
        else {
            constantBuffer_ = std::move(constantBuffer);
        }
    }
    {
        // NOTE: For details, see 'struct VertexCombined' members
        const gpu::InputLayoutDesc inputLayout = {
            .vertexBuffers = {
                gpu::InputLayoutBuilder::createVertexBufferLayout(
                    0, gpu::InputClassification::PerVertex, 20,
                    {
                        gpu::InputElementFormat::Float32x3,
                        gpu::InputElementFormat::Float32x2,
                    }),
            },
        };

        std::shared_ptr<gpu::Shader> vertexShader;
        std::shared_ptr<gpu::Shader> pixelShader;

        if (auto [shader, err] = loadShaderAutomagically(
                fs_,
                graphicsDevice_,
                gpu::ShaderPipelineStage::VertexShader,
                "/assets/shaders",
                "simple_effect_vs");
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to load vertex shader");
        }
        else {
            vertexShader = std::move(shader);
        }

        if (auto [shader, err] = loadShaderAutomagically(
                fs_,
                graphicsDevice_,
                gpu::ShaderPipelineStage::PixelShader,
                "/assets/shaders",
                "simple_effect_ps");
            err != nullptr) {
            return errors::wrap(std::move(err), "failed to load pixel shader");
        }
        else {
            pixelShader = std::move(shader);
        }

        auto presentationParameters = graphicsDevice_->getPresentationParameters();

        const gpu::PipelineDesc pipelineDesc = {
            .vertexShader = std::move(vertexShader),
            .pixelShader = std::move(pixelShader),
            .inputLayout = inputLayout,
            .primitiveTopology = gpu::PrimitiveTopology::TriangleList,
            .blendState = gpu::BlendDesc::createOpaque(),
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
    {
        // NOTE: This sample draws the texture at its native pixel size (see
        // `update()`), so the orthographic projection uses the back buffer
        // size in physical pixels. That maps one texel to one device pixel and
        // keeps the image crisp on Retina / HiDPI displays.
        auto updateShaderConstants = [this](const DisplayMetrics& m) {
            const auto viewMatrix = Matrix4x4::createIdentity();
            const auto projectionMatrix = Matrix4x4::createOrthographicLH(
                static_cast<f32>(m.backBufferWidth),
                static_cast<f32>(m.backBufferHeight),
                0.0f,
                100.0f);
            myShaderConstants_.ViewProjection = viewMatrix * projectionMatrix;
        };

        // NOTE: Initialize shader resources from the current display metrics.
        updateShaderConstants(window_->getDisplayMetrics());

        // NOTE: Connect to the unified display-metrics signal (fires on
        // resize, monitor moves between different DPIs, etc.).
        connect_(window_->displayMetricsChanged, updateShaderConstants);
    }
    {
        // NOTE: Create timer
        timer_ = std::make_unique<Timer>(clock_);
        timer_->setInterval(std::chrono::milliseconds(500));

        // NOTE: Connect to timer event notification
        connect_(timer_->elapsed, [this] {
            // String formatting using pomdog::StringFormat
            auto title = pomdog::format(
                "quickstart {:3.0f} fps, {} frames",
                std::round(clock_->getFrameRate()),
                clock_->getFrameNumber());

            // NOTE: Set window title
            window_->requestTitle(title);
        });
    }

    return nullptr;
}

void GameMain::update()
{
    auto totalTime = static_cast<f32>(clock_->getTotalGameTime().count());

    auto rotate = Matrix4x4::createRotationZ(Radian32{std::cos(totalTime)});
    auto scale = Matrix4x4::createScale(Vector3{
        static_cast<f32>(texture_->getWidth()),
        static_cast<f32>(texture_->getHeight()),
        1.0f});

    myShaderConstants_.Model = scale * rotate;
}

void GameMain::draw()
{
    const auto presentationParameters = graphicsDevice_->getPresentationParameters();

    gpu::Viewport viewport = {0, 0, presentationParameters.backBufferWidth, presentationParameters.backBufferHeight};

    // Reset graphics command list
    commandList_->reset();

    // Update constant buffer
    constantBuffer_->setData(0, gpu::makeByteSpan(myShaderConstants_));

    // Create graphics commands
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
    commandList_->setPipelineState(pipelineState_);
    commandList_->setConstantBuffer(0, constantBuffer_);
    commandList_->setSamplerState(0, sampler_);
    commandList_->setTexture(0, texture_);
    commandList_->setVertexBuffer(0, vertexBuffer_);
    commandList_->setIndexBuffer(indexBuffer_);
    commandList_->drawIndexed(indexBuffer_->getIndexCount(), 0);
    commandList_->endRenderPass();
    commandList_->close();

    // Submit graphics command list for execution
    commandQueue_->reset();
    commandQueue_->pushBackCommandList(commandList_);
    commandQueue_->executeCommandLists();
    commandQueue_->present();
}

} // namespace quickstart
