// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/basic/types.h"
#include "pomdog/gpu/backends/back_buffer.h"
#include "pomdog/gpu/gl4/error_checker.h"
#include "pomdog/gpu/graphics_device.h"
#include "pomdog/gpu/graphics_device_info.h"
#include "pomdog/gpu/presentation_parameters.h"
#include "pomdog/utility/errors.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <memory>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::detail {
class DiagnosticQueue;
} // namespace pomdog::detail

namespace pomdog::gpu::detail::gl4 {

/// GraphicsDeviceGL4 is the OpenGL 4 / WebGL 2 implementation of GraphicsDevice.
class GraphicsDeviceGL4 final : public GraphicsDevice {
private:
    PresentationParameters presentationParameters_ = {};
    BackBufferAttachments backBufferAttachments_ = {};
    GraphicsDeviceInfo deviceInfo_;
    ErrorReporterGL4 errorReporter_;

public:
    /// Stores the presentation parameters used during device initialization.
    ///
    /// Before creating a resource, the device reports OpenGL errors left by
    /// earlier calls to `diagnostics`, which must not be null, so that they
    /// are not mistaken for a failure of the new resource.
    [[nodiscard]] std::unique_ptr<Error>
    initialize(
        const PresentationParameters& presentationParameters,
        std::shared_ptr<pomdog::detail::DiagnosticQueue> diagnostics) noexcept;

    /// Gets the type of graphics backend.
    [[nodiscard]] GraphicsBackend
    getBackendKind() const noexcept override;

    /// Gets GL_RENDERER and GL_VERSION, read while the device initializes.
    [[nodiscard]] GraphicsDeviceInfo
    getDeviceInfo() const noexcept override;

    /// Returns true because OpenGL stores framebuffer data bottom-to-top.
    [[nodiscard]] bool
    isRenderTargetTextureFlipped() const noexcept override;

    /// Gets the presentation parameters.
    [[nodiscard]] PresentationParameters
    getPresentationParameters() const noexcept override;

    /// Returns the render target that stands for the back buffer in render passes.
    [[nodiscard]] std::shared_ptr<RenderTarget2D>
    getBackBuffer() const noexcept override;

    /// Returns the depth-stencil buffer that goes with the back buffer, or null.
    [[nodiscard]] std::shared_ptr<DepthStencilBuffer>
    getBackBufferDepthStencil() const noexcept override;

    /// Creates a graphics command list.
    [[nodiscard]] std::tuple<std::shared_ptr<CommandList>, std::unique_ptr<Error>>
    createCommandList() noexcept override;

    /// Creates a buffer resource without initial data.
    [[nodiscard]] std::tuple<std::shared_ptr<Buffer>, std::unique_ptr<Error>>
    createBuffer(const BufferDesc& desc) noexcept override;

    /// Creates a buffer resource with the given initial data.
    [[nodiscard]] std::tuple<std::shared_ptr<Buffer>, std::unique_ptr<Error>>
    createBuffer(const BufferDesc& desc, std::span<const u8> initialData) noexcept override;

    /// Creates a vertex buffer.
    [[nodiscard]] std::tuple<std::shared_ptr<VertexBuffer>, std::unique_ptr<Error>>
    createVertexBuffer(
        const void* vertices,
        u32 vertexCount,
        u32 strideBytes,
        BufferUsage bufferUsage) noexcept override;

    /// Creates a vertex buffer.
    [[nodiscard]] std::tuple<std::shared_ptr<VertexBuffer>, std::unique_ptr<Error>>
    createVertexBuffer(
        u32 vertexCount,
        u32 strideBytes,
        BufferUsage bufferUsage) noexcept override;

    /// Creates an index buffer.
    [[nodiscard]] std::tuple<std::shared_ptr<IndexBuffer>, std::unique_ptr<Error>>
    createIndexBuffer(
        IndexFormat elementSize,
        const void* indices,
        u32 indexCount,
        BufferUsage bufferUsage) noexcept override;

    /// Creates an index buffer.
    [[nodiscard]] std::tuple<std::shared_ptr<IndexBuffer>, std::unique_ptr<Error>>
    createIndexBuffer(
        IndexFormat elementSize,
        u32 indexCount,
        BufferUsage bufferUsage) noexcept override;

    /// Creates a constant buffer.
    [[nodiscard]] std::tuple<std::shared_ptr<ConstantBuffer>, std::unique_ptr<Error>>
    createConstantBuffer(
        const void* sourceData,
        u32 sizeInBytes,
        BufferUsage bufferUsage) noexcept override;

    /// Creates a constant buffer.
    [[nodiscard]] std::tuple<std::shared_ptr<ConstantBuffer>, std::unique_ptr<Error>>
    createConstantBuffer(
        u32 sizeInBytes,
        BufferUsage bufferUsage) noexcept override;

    /// Creates a pipeline state object.
    [[nodiscard]] std::tuple<std::shared_ptr<PipelineState>, std::unique_ptr<Error>>
    createPipelineState(const PipelineDesc& descriptor) noexcept override;

    /// Creates a shader object.
    [[nodiscard]] std::tuple<std::unique_ptr<Shader>, std::unique_ptr<Error>>
    createShader(
        std::span<const u8> shaderBytecode,
        const detail::ShaderCompileOptions& compileOptions) noexcept override;

    /// Creates a 2D render target.
    [[nodiscard]] std::tuple<std::shared_ptr<RenderTarget2D>, std::unique_ptr<Error>>
    createRenderTarget2D(
        i32 width,
        i32 height) noexcept override;

    /// Creates a 2D render target.
    [[nodiscard]] std::tuple<std::shared_ptr<RenderTarget2D>, std::unique_ptr<Error>>
    createRenderTarget2D(
        i32 width,
        i32 height,
        bool generateMipmap,
        PixelFormat format) noexcept override;

    /// Creates a depth stencil buffer.
    [[nodiscard]] std::tuple<std::shared_ptr<DepthStencilBuffer>, std::unique_ptr<Error>>
    createDepthStencilBuffer(
        i32 width,
        i32 height,
        PixelFormat depthStencilFormat) noexcept override;

    /// Creates a sampler state object.
    [[nodiscard]] std::tuple<std::shared_ptr<SamplerState>, std::unique_ptr<Error>>
    createSamplerState(const SamplerDesc& descriptor) noexcept override;

    /// Creates a 2D texture.
    [[nodiscard]] std::tuple<std::shared_ptr<gpu::Texture2D>, std::unique_ptr<Error>>
    createTexture2D(
        i32 width,
        i32 height) noexcept override;

    /// Creates a 2D texture.
    [[nodiscard]] std::tuple<std::shared_ptr<gpu::Texture2D>, std::unique_ptr<Error>>
    createTexture2D(
        i32 width,
        i32 height,
        bool mipMap,
        PixelFormat format) noexcept override;

    /// Creates a texture resource from a descriptor.
    [[nodiscard]] std::tuple<std::shared_ptr<gpu::Texture>, std::unique_ptr<Error>>
    createTexture(const TextureDesc& desc) noexcept override;

    /// Notifies the device that the window's client area has been resized.
    void clientSizeChanged(i32 width, i32 height);
};

} // namespace pomdog::gpu::detail::gl4
