// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/gpu/gl4/graphics_context_gl4.h"
#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/basic/platform.h"
#include "pomdog/basic/types.h"
#include "pomdog/basic/unreachable.h"
#include "pomdog/gpu/backends/back_buffer.h"
#include "pomdog/gpu/backends/buffer_helper.h"
#include "pomdog/gpu/backends/command_list_immediate.h"
#include "pomdog/gpu/backends/graphics_capabilities.h"
#include "pomdog/gpu/backends/render_pass_helper.h"
#include "pomdog/gpu/backends/surface_format_helper.h"
#include "pomdog/gpu/gl4/buffer_gl4.h"
#include "pomdog/gpu/gl4/depth_stencil_buffer_gl4.h"
#include "pomdog/gpu/gl4/error_checker.h"
#include "pomdog/gpu/gl4/input_layout_gl4.h"
#include "pomdog/gpu/gl4/opengl_context.h"
#include "pomdog/gpu/gl4/pipeline_state_gl4.h"
#include "pomdog/gpu/gl4/render_target2d_gl4.h"
#include "pomdog/gpu/gl4/sampler_state_gl4.h"
#include "pomdog/gpu/gl4/typesafe_helper_gl4.h"
#include "pomdog/gpu/graphics_device.h"
#include "pomdog/gpu/index_buffer.h"
#include "pomdog/gpu/presentation_parameters.h"
#include "pomdog/gpu/render_pass.h"
#include "pomdog/gpu/render_target2d.h"
#include "pomdog/gpu/texture.h"
#include "pomdog/gpu/texture2d.h"
#include "pomdog/gpu/texture_usage.h"
#include "pomdog/gpu/vertex_buffer.h"
#include "pomdog/gpu/viewport.h"
#include "pomdog/math/rect2d.h"
#include "pomdog/math/vector4.h"
#include "pomdog/utility/assert.h"
#include "pomdog/utility/scope_guard.h"
#include "pomdog/utility/static_down_cast.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <utility>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

using pomdog::detail::static_down_cast;

namespace pomdog::gpu::detail::gl4 {
namespace {

[[nodiscard]] GLenum toIndexElementType(IndexFormat indexElementSize) noexcept
{
    static_assert(sizeof(GLushort) == 2, "GLushort is not SixteenBits.");
    static_assert(sizeof(GLuint) == 4, "GLuint is not ThirtyTwoBits.");

    switch (indexElementSize) {
    case IndexFormat::UInt16:
        return GL_UNSIGNED_SHORT;
    case IndexFormat::UInt32:
        return GL_UNSIGNED_INT;
    }
    POMDOG_UNREACHABLE("Unsupported index element size");
}

template <typename T>
GLenum toTextureUnitIndexGL4(T index) noexcept
{
    static_assert(std::is_integral<T>::value, "T is an integral type.");
    static_assert(GL_TEXTURE0 == (GL_TEXTURE0 + 0), "");
    static_assert(GL_TEXTURE1 == (GL_TEXTURE0 + 1), "");
    static_assert(GL_TEXTURE2 == (GL_TEXTURE0 + 2), "");
    static_assert(GL_TEXTURE3 == (GL_TEXTURE0 + 3), "");
    static_assert(GL_TEXTURE4 == (GL_TEXTURE0 + 4), "");
    static_assert(GL_TEXTURE5 == (GL_TEXTURE0 + 5), "");
    static_assert(GL_TEXTURE6 == (GL_TEXTURE0 + 6), "");
    static_assert(GL_TEXTURE7 == (GL_TEXTURE0 + 7), "");

    POMDOG_ASSERT(index >= 0);
    POMDOG_ASSERT(index < 128);

    return static_cast<GLenum>(GL_TEXTURE0 + index);
}

template <typename T>
GLenum toColorAttachment(T index) noexcept
{
    static_assert(std::is_integral<T>::value, "T is an integral type.");
    static_assert(GL_COLOR_ATTACHMENT0 == (GL_COLOR_ATTACHMENT0 + 0), "");
    static_assert(GL_COLOR_ATTACHMENT1 == (GL_COLOR_ATTACHMENT0 + 1), "");
    static_assert(GL_COLOR_ATTACHMENT2 == (GL_COLOR_ATTACHMENT0 + 2), "");
    static_assert(GL_COLOR_ATTACHMENT3 == (GL_COLOR_ATTACHMENT0 + 3), "");
    static_assert(GL_COLOR_ATTACHMENT4 == (GL_COLOR_ATTACHMENT0 + 4), "");
    static_assert(GL_COLOR_ATTACHMENT5 == (GL_COLOR_ATTACHMENT0 + 5), "");
    static_assert(GL_COLOR_ATTACHMENT6 == (GL_COLOR_ATTACHMENT0 + 6), "");
    static_assert(GL_COLOR_ATTACHMENT7 == (GL_COLOR_ATTACHMENT0 + 7), "");

    POMDOG_ASSERT(index >= 0);
    POMDOG_ASSERT(index < 16);
    return static_cast<GLenum>(GL_COLOR_ATTACHMENT0 + index);
}

std::optional<FrameBufferGL4> createFrameBuffer()
{
    auto const prevFrameBuffer = TypesafeHelperGL4::Get<FrameBufferGL4>();
    ScopeGuard scope([&prevFrameBuffer] {
        glBindFramebuffer(GL_FRAMEBUFFER, prevFrameBuffer.value);
    });

    FrameBufferGL4 frameBuffer;
    glGenFramebuffers(1, frameBuffer.Data());

    glBindFramebuffer(GL_FRAMEBUFFER, frameBuffer.value);

    // Check framebuffer
    auto const status = glCheckFramebufferStatus(GL_FRAMEBUFFER);

    if (GL_FRAMEBUFFER_UNSUPPORTED == status) {
        return std::nullopt;
    }

#if defined(__GNUC__) && !defined(__clang__)
    return frameBuffer;
#else
    return std::move(frameBuffer);
#endif
}

void applyTexture2D(int index, const Texture2DObjectGL4& textureObject)
{
#if defined(POMDOG_DEBUG_BUILD)
    {
        static const auto MaxCombinedTextureImageUnits = ([] {
            GLint units = 0;
            glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &units);
            return units;
        })();
        POMDOG_ASSERT(index < MaxCombinedTextureImageUnits);
    }
#endif

    glActiveTexture(toTextureUnitIndexGL4(index));

    glBindTexture(GL_TEXTURE_2D, textureObject.value);
}

void setViewportImpl(
    const Viewport& viewport,
    const std::weak_ptr<GraphicsDevice>& graphicsDevice,
    bool useBackBuffer)
{
    POMDOG_ASSERT(viewport.width > 0);
    POMDOG_ASSERT(viewport.height > 0);

    GLint viewportY = viewport.topLeftY;

    if (useBackBuffer) {
        if (auto device = graphicsDevice.lock(); device != nullptr) {
            const auto presentationParameters = device->getPresentationParameters();
            viewportY = presentationParameters.backBufferHeight - (viewport.topLeftY + viewport.height);
        }
    }

    glViewport(viewport.topLeftX, viewportY, viewport.width, viewport.height);

    static_assert(std::is_same<GLfloat, decltype(viewport.minDepth)>::value && std::is_same<GLfloat, decltype(viewport.maxDepth)>::value,
        "NOTE: You can use glDepthRange instead of glDepthRangef");

    POMDOG_ASSERT(!std::isinf(viewport.minDepth));
    POMDOG_ASSERT(!std::isinf(viewport.maxDepth));
    POMDOG_ASSERT(!std::isnan(viewport.minDepth));
    POMDOG_ASSERT(!std::isnan(viewport.maxDepth));

    // NOTE: The MinDepth and MaxDepth must be between 0.0 and 1.0, respectively.
    // Please see https://www.khronos.org/registry/OpenGL-Refpages/gl4/html/glDepthRange.xhtml
    POMDOG_ASSERT((0.0f <= viewport.minDepth) && (viewport.minDepth <= 1.0f));
    POMDOG_ASSERT((0.0f <= viewport.maxDepth) && (viewport.maxDepth <= 1.0f));

    glDepthRangef(viewport.minDepth, viewport.maxDepth);
}

void setScissorRectangle(
    const Rect2D& rectangle,
    const std::weak_ptr<GraphicsDevice>& graphicsDevice,
    bool useBackBuffer)
{
    POMDOG_ASSERT(rectangle.width >= 0);
    POMDOG_ASSERT(rectangle.height >= 0);

    GLint lowerLeftCornerY = rectangle.y;

    if (useBackBuffer) {
        // FIXME: Use glClipControl(GL_UPPER_LEFT) instead when OpenGL version is >= 4.5
        if (auto device = graphicsDevice.lock(); device != nullptr) {
            const auto presentationParameters = device->getPresentationParameters();
            lowerLeftCornerY = presentationParameters.backBufferHeight - (rectangle.y + rectangle.height);
        }
    }

    // NOTE: To enable the scissor test, set `RasterizerStateGL4::scissorTestEnable` to true.
    glScissor(rectangle.x, lowerLeftCornerY, rectangle.width, rectangle.height);
}

void unbindDepthStencilBufferFromFrameBuffer(const FrameBufferGL4& frameBuffer) noexcept
{
#if defined(POMDOG_PLATFORM_WIN32)
    // NOTE: OpenGL >= 4.5
    glNamedFramebufferRenderbuffer(
        frameBuffer.value,
        GL_DEPTH_ATTACHMENT,
        GL_RENDERBUFFER,
        0);

    glNamedFramebufferRenderbuffer(
        frameBuffer.value,
        GL_STENCIL_ATTACHMENT,
        GL_RENDERBUFFER,
        0);
#else
    GLint oldFrameBuffer = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &oldFrameBuffer);

    glBindFramebuffer(GL_FRAMEBUFFER, frameBuffer.value);

    glFramebufferRenderbuffer(
        GL_FRAMEBUFFER,
        GL_DEPTH_ATTACHMENT,
        GL_RENDERBUFFER,
        0);

    glFramebufferRenderbuffer(
        GL_FRAMEBUFFER,
        GL_STENCIL_ATTACHMENT,
        GL_RENDERBUFFER,
        0);

    glBindFramebuffer(GL_FRAMEBUFFER, oldFrameBuffer);
#endif
}

void unbindRenderTargetsFromFrameBuffer(
    FrameBufferGL4 frameBuffer,
    std::array<std::shared_ptr<RenderTarget2DGL4>, 8>& renderTargets)
{
    // NOTE: Unbind render targets
    int index = 0;
    for (auto& renderTarget : renderTargets) {
        if (renderTarget != nullptr) {
            renderTarget->unbindFromFramebuffer(frameBuffer.value, toColorAttachment(index));
        }
        renderTarget = nullptr;
        ++index;
    }
}

void validateFrameBuffer(FrameBufferGL4 frameBuffer, GLenum* colorAttachments, GLsizei colorAttachmentCount)
{
    POMDOG_ASSERT(colorAttachments != nullptr);
    POMDOG_ASSERT(colorAttachmentCount > 0);

#if defined(POMDOG_DEBUG_BUILD)
    {
        GLint oldFrameBuffer = 0;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &oldFrameBuffer);

        glBindFramebuffer(GL_FRAMEBUFFER, frameBuffer.value);

        // NOTE: Check framebuffer status
        POMDOG_ASSERT(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);

        glBindFramebuffer(GL_FRAMEBUFFER, oldFrameBuffer);
    }
#endif

    {
#if 0 && defined(POMDOG_PLATFORM_WIN32)
        // NOTE: OpenGL >= 4.5
        // NOTE: Specifies a list of color buffers to be drawn into.
        glNamedFramebufferDrawBuffers(frameBuffer.value, colorAttachmentCount, colorAttachments);
#else
        GLint oldFrameBuffer = 0;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &oldFrameBuffer);

        // NOTE: Bind framebuffer
        glBindFramebuffer(GL_FRAMEBUFFER, frameBuffer.value);

        // NOTE: Specifies a list of color buffers to be drawn into.
        glDrawBuffers(colorAttachmentCount, colorAttachments);

        glBindFramebuffer(GL_FRAMEBUFFER, oldFrameBuffer);
#endif
    }
}

void setDepthStencilBuffer(
    FrameBufferGL4 frameBuffer,
    const std::shared_ptr<Texture>& depthStencilBufferIn)
{
    // NOTE: Attach depth stencil buffer
    if (depthStencilBufferIn == nullptr) {
        return;
    }

    const auto depthStencilBuffer = static_down_cast<DepthStencilBufferGL4>(depthStencilBufferIn.get());
    POMDOG_ASSERT(depthStencilBuffer != nullptr);
    depthStencilBuffer->bindToFramebuffer(frameBuffer.value);
}

void invalidateAttachments([[maybe_unused]] std::span<const GLenum> attachments)
{
#if defined(POMDOG_PLATFORM_EMSCRIPTEN) || defined(POMDOG_PLATFORM_APPLE_IOS)
    if (!attachments.empty()) {
        glInvalidateFramebuffer(GL_FRAMEBUFFER, static_cast<GLsizei>(attachments.size()), attachments.data());
    }
#elif defined(POMDOG_PLATFORM_WIN32) || defined(POMDOG_PLATFORM_LINUX)
    if (!attachments.empty() && (glInvalidateFramebuffer != nullptr)) {
        glInvalidateFramebuffer(GL_FRAMEBUFFER, static_cast<GLsizei>(attachments.size()), attachments.data());
    }
#endif
}

#if defined(POMDOG_DEBUG_BUILD)
void checkRenderTargetFeedbackLoop(
    const PipelineStateGL4* pipelineState,
    const std::array<std::shared_ptr<RenderTarget2DGL4>, 8>& renderTargets,
    const std::vector<std::weak_ptr<Texture>>& textures)
{
    POMDOG_ASSERT(pipelineState != nullptr);

    // NOTE: Sampling a texture that the framebuffer also writes forms a feedback loop.
    // OpenGL leaves the result undefined, and WebGL rejects the draw. Only the slots
    // that the program samples matter, so a stale binding in another slot is fine.
    for (const auto& binding : pipelineState->getTextureBindings()) {
        if (binding.slotIndex >= textures.size()) {
            continue;
        }
        const auto texture = textures[binding.slotIndex].lock();
        if (texture == nullptr) {
            continue;
        }
        for (const auto& renderTarget : renderTargets) {
            POMDOG_ASSERT(renderTarget != texture);
        }
    }
}

void checkPipelineAttachmentFormats(
    const PipelineStateGL4* pipelineState,
    const AttachmentFormats& renderPassFormats)
{
    POMDOG_ASSERT(pipelineState != nullptr);

    // NOTE: Metal and Vulkan reject a pipeline whose attachment formats differ from
    // the render pass. OpenGL accepts it, so check here to keep code portable.
    POMDOG_ASSERT(pipelineState->getAttachmentFormats() == renderPassFormats);
}
#endif

const GLvoid* computeStartIndexLocationPointer(
    IndexFormat indexElementSize,
    std::size_t startIndexLocation) noexcept
{
    auto offsetBytes = startIndexLocation * detail::BufferHelper::toIndexElementOffsetBytes(indexElementSize);
    return reinterpret_cast<const GLvoid*>(offsetBytes);
}

} // namespace

template <>
struct TypesafeHelperGL4::Traits<FrameBufferGL4> {
    constexpr static GLenum BufferBinding = GL_FRAMEBUFFER_BINDING;
};

std::unique_ptr<Error>
GraphicsContextGL4::initialize(
    const std::shared_ptr<OpenGLContext>& openGLContextIn,
    std::weak_ptr<GraphicsDevice>&& graphicsDeviceIn,
    [[maybe_unused]] std::shared_ptr<pomdog::detail::DiagnosticQueue> diagnostics) noexcept
{
    POMDOG_ASSERT(diagnostics != nullptr);
#if defined(POMDOG_DEBUG_BUILD)
    errorReporter_ = ErrorReporterGL4{std::move(diagnostics)};
#endif
    nativeContext_ = openGLContextIn;
    graphicsDevice_ = std::move(graphicsDeviceIn);
    needToApplyInputLayout_ = true;
    needToApplyPipelineState_ = true;

    auto capabilities = getCapabilities();
    if (capabilities.SamplerSlotCount > 0) {
        textures_.resize(capabilities.SamplerSlotCount);
    }

    glFrontFace(GL_CW);
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "glFrontFace");

    frameBuffer_ = createFrameBuffer();
    primitiveTopology_ = GL_TRIANGLES;

    if (nativeContext_->usesOffscreenBackBuffer()) {
        backBufferColorAttachment_ = GL_COLOR_ATTACHMENT0;
        backBufferDepthAttachment_ = GL_DEPTH_ATTACHMENT;
        backBufferStencilAttachment_ = GL_STENCIL_ATTACHMENT;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    GLint depthType = GL_NONE;
    GLint stencilType = GL_NONE;
    glGetFramebufferAttachmentParameteriv(
        GL_FRAMEBUFFER, backBufferDepthAttachment_, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &depthType);
    glGetFramebufferAttachmentParameteriv(
        GL_FRAMEBUFFER, backBufferStencilAttachment_, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &stencilType);
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "glGetFramebufferAttachmentParameteriv");
    backBufferHasDepth_ = (depthType != GL_NONE);
    backBufferHasStencil_ = (stencilType != GL_NONE);

    // NOTE: Set default values for graphics context
    setBlendFactor(Vector4{1.0f, 1.0f, 1.0f, 1.0f});

#if defined(POMDOG_DEBUG_BUILD)
    auto graphicsCapbilities = this->getCapabilities();

    POMDOG_ASSERT(graphicsCapbilities.SamplerSlotCount > 0);
    weakTextures_.resize(graphicsCapbilities.SamplerSlotCount);
#endif

    return nullptr;
}

GraphicsContextGL4::~GraphicsContextGL4()
{
    pipelineState_.reset();
    for (auto& v : vertexBuffers_) {
        v.vertexBuffer.reset();
    }
    indexBuffer_.reset();
    textures_.clear();
    for (auto& r : renderTargets_) {
        r.reset();
    }

    if (frameBuffer_) {
        glDeleteFramebuffers(1, frameBuffer_->Data());
        POMDOG_CHECK_ERROR_GL4(errorReporter_, "glDeleteFramebuffers");
        frameBuffer_ = std::nullopt;
    }

    nativeContext_.reset();
    graphicsDevice_.reset();
}

void GraphicsContextGL4::executeCommandLists(
    std::span<std::shared_ptr<CommandListImmediate>> commandLists)
{
    pipelineState_ = nullptr;
    needToApplyInputLayout_ = true;
    needToApplyPipelineState_ = true;

    for (auto& commandList : commandLists) {
        POMDOG_ASSERT(commandList);
        commandList->executeImmediate(*this);
    }
}

void GraphicsContextGL4::present()
{
    nativeContext_->swapBuffers();
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "swapBuffers");
}

void GraphicsContextGL4::applyPipelineState()
{
    POMDOG_ASSERT(pipelineState_);

    if (needToApplyInputLayout_) {
        // Bind input-layout to the input-assembler stage:
        auto inputLayout = pipelineState_->getInputLayout();

        POMDOG_ASSERT(inputLayout != nullptr);
        inputLayout->apply(vertexBuffers_);

        needToApplyInputLayout_ = false;
    }

    if (needToApplyPipelineState_) {
        // Use shader program:
        POMDOG_ASSERT(pipelineState_);
        pipelineState_->applyShaders();
        if (!depthStencilEnabled_) {
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_STENCIL_TEST);
        }

        needToApplyPipelineState_ = false;
    }
}

void GraphicsContextGL4::emulateStartInstanceLocation(u32 startInstanceLocation)
{
    if (startInstanceLocation == 0) {
        // NOTE: nothing to do
        return;
    }

    auto newVertexBuffers = vertexBuffers_;
    for (std::size_t i = 1; i < newVertexBuffers.size(); i++) {
        // NOTE: `i >= 1` is equality to instanced vertex buffer.
        auto& binding = newVertexBuffers[i];
        if (binding.vertexBuffer == nullptr) {
            continue;
        }
        const auto strideBytes = binding.vertexBuffer->getStrideBytes();
        POMDOG_ASSERT(strideBytes > 0);
        binding.vertexOffset += (strideBytes * startInstanceLocation);
    }

    auto inputLayout = pipelineState_->getInputLayout();
    POMDOG_ASSERT(inputLayout != nullptr);
    POMDOG_ASSERT(!newVertexBuffers.empty());

    // NOTE: The following code is a hack.
    inputLayout->apply(newVertexBuffers);
    needToApplyInputLayout_ = true;
}

void GraphicsContextGL4::draw(
    u32 vertexCount,
    u32 startVertexLocation)
{
#if defined(POMDOG_DEBUG_BUILD)
    checkRenderTargetFeedbackLoop(pipelineState_.get(), renderTargets_, weakTextures_);
    checkPipelineAttachmentFormats(pipelineState_.get(), renderPassFormats_);
#endif

    applyPipelineState();

    // Draw
    POMDOG_ASSERT(!vertexBuffers_.empty());
    POMDOG_ASSERT(vertexBuffers_.front().vertexBuffer);
    POMDOG_ASSERT(vertexCount > 0);
    POMDOG_ASSERT(vertexCount <= vertexBuffers_.front().vertexBuffer->getVertexCount());

    glDrawArrays(
        primitiveTopology_.value,
        static_cast<GLint>(startVertexLocation),
        static_cast<GLsizei>(vertexCount));
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "glDrawArrays");
}

void GraphicsContextGL4::drawIndexed(
    u32 indexCount,
    u32 startIndexLocation)
{
#if defined(POMDOG_DEBUG_BUILD)
    checkRenderTargetFeedbackLoop(pipelineState_.get(), renderTargets_, weakTextures_);
    checkPipelineAttachmentFormats(pipelineState_.get(), renderPassFormats_);
#endif

    applyPipelineState();

    // Bind index buffer
    POMDOG_ASSERT(indexBuffer_);
    const auto indexBufferGL = static_down_cast<BufferGL4>(indexBuffer_->getBuffer());
    POMDOG_ASSERT(indexBufferGL != nullptr);
    indexBufferGL->bindBuffer();

    // Draw
    POMDOG_ASSERT(indexBuffer_);
    POMDOG_ASSERT(indexCount > 0);
    POMDOG_ASSERT(indexCount <= indexBuffer_->getIndexCount());

    const auto indexElementSize = indexBuffer_->getElementSize();

    glDrawElements(
        primitiveTopology_.value,
        static_cast<GLsizei>(indexCount),
        toIndexElementType(indexElementSize),
        computeStartIndexLocationPointer(indexElementSize, startIndexLocation));
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "glDrawElements");
}

void GraphicsContextGL4::drawInstanced(
    u32 vertexCountPerInstance,
    u32 instanceCount,
    u32 startVertexLocation,
    u32 startInstanceLocation)
{
#if defined(POMDOG_DEBUG_BUILD)
    checkRenderTargetFeedbackLoop(pipelineState_.get(), renderTargets_, weakTextures_);
    checkPipelineAttachmentFormats(pipelineState_.get(), renderPassFormats_);
#endif

    applyPipelineState();

    // Draw
    POMDOG_ASSERT(!vertexBuffers_.empty());
    POMDOG_ASSERT(vertexBuffers_.front().vertexBuffer);
    POMDOG_ASSERT(vertexCountPerInstance > 0);
    POMDOG_ASSERT(vertexCountPerInstance <= vertexBuffers_.front().vertexBuffer->getVertexCount());
    POMDOG_ASSERT(instanceCount > 0);
    POMDOG_ASSERT(instanceCount <= static_cast<decltype(instanceCount)>(std::numeric_limits<GLsizei>::max()));

#if defined(POMDOG_PLATFORM_MACOSX) || defined(POMDOG_PLATFORM_EMSCRIPTEN)
    // NOTE:
    // 'glDrawArraysInstancedBaseInstance' is supported in OpenGL 4.2 and later.
    // macOS uses OpenGL 4.1, and WebGL 2.0 (OpenGL ES 3.0) does not support it.
    emulateStartInstanceLocation(startInstanceLocation);
    glDrawArraysInstanced(
        primitiveTopology_.value,
        static_cast<GLint>(startVertexLocation),
        static_cast<GLsizei>(vertexCountPerInstance),
        static_cast<GLsizei>(instanceCount));
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "glDrawArraysInstanced");
#else
    glDrawArraysInstancedBaseInstance(
        primitiveTopology_.value,
        static_cast<GLint>(startVertexLocation),
        static_cast<GLsizei>(vertexCountPerInstance),
        static_cast<GLsizei>(instanceCount),
        static_cast<GLuint>(startInstanceLocation));
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "glDrawArraysInstancedBaseInstance");
#endif
}

void GraphicsContextGL4::drawIndexedInstanced(
    u32 indexCountPerInstance,
    u32 instanceCount,
    u32 startIndexLocation,
    u32 startInstanceLocation)
{
#if defined(POMDOG_DEBUG_BUILD)
    checkRenderTargetFeedbackLoop(pipelineState_.get(), renderTargets_, weakTextures_);
    checkPipelineAttachmentFormats(pipelineState_.get(), renderPassFormats_);
#endif

    applyPipelineState();

    // Bind index buffer
    POMDOG_ASSERT(indexBuffer_ != nullptr);
    const auto indexBufferGL = static_down_cast<BufferGL4>(indexBuffer_->getBuffer());
    POMDOG_ASSERT(indexBufferGL != nullptr);
    indexBufferGL->bindBuffer();

    // Draw
    POMDOG_ASSERT(indexCountPerInstance > 0);
    POMDOG_ASSERT(indexCountPerInstance <= indexBuffer_->getIndexCount());
    POMDOG_ASSERT(instanceCount > 0);
    POMDOG_ASSERT(instanceCount < static_cast<decltype(instanceCount)>(std::numeric_limits<GLsizei>::max()));

    const auto indexElementSize = indexBuffer_->getElementSize();

#if defined(POMDOG_PLATFORM_MACOSX) || defined(POMDOG_PLATFORM_EMSCRIPTEN)
    // NOTE:
    // 'glDrawElementsInstancedBaseInstance' is supported in OpenGL 4.2 and later.
    // macOS uses OpenGL 4.1, and WebGL 2.0 (OpenGL ES 3.0) does not support it.
    emulateStartInstanceLocation(startInstanceLocation);
    glDrawElementsInstanced(
        primitiveTopology_.value,
        static_cast<GLsizei>(indexCountPerInstance),
        toIndexElementType(indexElementSize),
        computeStartIndexLocationPointer(indexElementSize, startIndexLocation),
        static_cast<GLsizei>(instanceCount));
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "glDrawElementsInstanced");
#else
    glDrawElementsInstancedBaseInstance(
        primitiveTopology_.value,
        static_cast<GLsizei>(indexCountPerInstance),
        toIndexElementType(indexElementSize),
        computeStartIndexLocationPointer(indexElementSize, startIndexLocation),
        static_cast<GLsizei>(instanceCount),
        static_cast<GLuint>(startInstanceLocation));
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "glDrawElementsInstancedBaseInstance");
#endif
}

GraphicsCapabilities
GraphicsContextGL4::getCapabilities() const noexcept
{
    GraphicsCapabilities capabilities = {};

    GLint maxTextureUnits = 0;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &maxTextureUnits);
    POMDOG_ASSERT(maxTextureUnits > 0);

    GLint maxVertexUniformBlocks = 0;
    glGetIntegerv(GL_MAX_VERTEX_UNIFORM_BLOCKS, &maxVertexUniformBlocks);
    POMDOG_ASSERT(maxVertexUniformBlocks > 0);

    GLint maxFragmentUniformBlocks = 0;
    glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_BLOCKS, &maxFragmentUniformBlocks);
    POMDOG_ASSERT(maxFragmentUniformBlocks > 0);

    capabilities.SamplerSlotCount = maxTextureUnits;
    capabilities.ConstantBufferSlotCount = std::min(maxVertexUniformBlocks, maxFragmentUniformBlocks);
    return capabilities;
}

void GraphicsContextGL4::setViewport(const Viewport& viewport)
{
    POMDOG_ASSERT(!renderTargets_.empty());
    POMDOG_ASSERT(renderTargets_.size() == 8);

    const bool useBackBuffer = (renderTargets_.front() == nullptr);
    gl4::setViewportImpl(viewport, graphicsDevice_, useBackBuffer);
}

void GraphicsContextGL4::setScissorRect(const Rect2D& scissorRect)
{
    POMDOG_ASSERT(!renderTargets_.empty());
    POMDOG_ASSERT(renderTargets_.size() == 8);

    POMDOG_ASSERT(RenderPassHelper::isScissorRectInsideAttachment(scissorRect, renderPassWidth_, renderPassHeight_));

    const bool useBackBuffer = (renderTargets_.front() == nullptr);
    setScissorRectangle(scissorRect, graphicsDevice_, useBackBuffer);
}

void GraphicsContextGL4::setBlendFactor(const Vector4& blendFactor)
{
    glBlendColor(blendFactor.x, blendFactor.y, blendFactor.z, blendFactor.w);
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "glBlendColor");
}

void GraphicsContextGL4::setVertexBuffer(
    u32 index,
    const std::shared_ptr<VertexBuffer>& vertexBuffer,
    u32 offset)
{
    static_assert(std::is_unsigned_v<decltype(index)>, "index must be >= 0");
    POMDOG_ASSERT(index < static_cast<u32>(vertexBuffers_.size()));
    POMDOG_ASSERT(vertexBuffer != nullptr);
    vertexBuffers_[index].vertexBuffer = vertexBuffer;
    vertexBuffers_[index].vertexOffset = offset;
    needToApplyInputLayout_ = true;
}

void GraphicsContextGL4::setIndexBuffer(const std::shared_ptr<IndexBuffer>& indexBufferIn)
{
    POMDOG_ASSERT(indexBufferIn);
    indexBuffer_ = indexBufferIn;
}

void GraphicsContextGL4::setPipelineState(const std::shared_ptr<PipelineState>& pipelineStateIn)
{
    POMDOG_ASSERT(pipelineStateIn);
    if (pipelineState_ != pipelineStateIn) {
        pipelineState_ = static_down_cast<PipelineStateGL4>(pipelineStateIn);
        POMDOG_ASSERT(pipelineState_ != nullptr);

        primitiveTopology_ = pipelineState_->getPrimitiveTopology();
        needToApplyPipelineState_ = true;
        needToApplyInputLayout_ = true;
    }
}

void GraphicsContextGL4::setConstantBuffer(
    u32 index,
    const std::shared_ptr<Buffer>& constantBufferIn,
    u32 offset,
    u32 sizeInBytes)
{
    POMDOG_ASSERT(constantBufferIn);
    POMDOG_ASSERT(sizeInBytes > 0);
    static_assert(std::is_unsigned_v<decltype(index)>, "index must be >= 0");
    static_assert(std::is_unsigned_v<decltype(offset)>, "offset >= 0");

#if defined(POMDOG_DEBUG_BUILD)
    static const auto capabilities = getCapabilities();
    POMDOG_ASSERT(index < static_cast<u32>(capabilities.ConstantBufferSlotCount));
#endif

    const auto constantBuffer = static_down_cast<BufferGL4>(constantBufferIn.get());
    POMDOG_ASSERT(constantBuffer != nullptr);

    glBindBufferRange(
        GL_UNIFORM_BUFFER,
        index,
        constantBuffer->getBuffer(),
        static_cast<GLintptr>(offset),
        static_cast<GLsizeiptr>(sizeInBytes));
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "glBindBufferRange");
}

void GraphicsContextGL4::setSampler(u32 index, const std::shared_ptr<SamplerState>& sampler)
{
    POMDOG_ASSERT(sampler != nullptr);
    static_assert(std::is_unsigned_v<decltype(index)>, "index must be >= 0");

#if defined(POMDOG_DEBUG_BUILD)
    static const auto capabilities = getCapabilities();
    POMDOG_ASSERT(index < static_cast<u32>(capabilities.SamplerSlotCount));
#endif

    const auto samplerStateGL = static_down_cast<SamplerStateGL4>(sampler);
    POMDOG_ASSERT(samplerStateGL != nullptr);

    samplerStateGL->apply(index);
}

void GraphicsContextGL4::setTexture(u32 index)
{
    POMDOG_ASSERT(!textures_.empty());
    POMDOG_ASSERT(index < static_cast<u32>(textures_.size()));
    static_assert(std::is_unsigned_v<decltype(index)>, "index must be >= 0");

#if defined(POMDOG_DEBUG_BUILD)
    POMDOG_ASSERT(!weakTextures_.empty());
    POMDOG_ASSERT(index < static_cast<u32>(weakTextures_.size()));
    weakTextures_[index].reset();
#endif

    if (textures_[index]) {
        glActiveTexture(toTextureUnitIndexGL4(index));
        POMDOG_CHECK_ERROR_GL4(errorReporter_, "glActiveTexture");

        glBindTexture(*textures_[index], 0);
        POMDOG_CHECK_ERROR_GL4(errorReporter_, "glBindTexture");
    }

    textures_[index] = std::nullopt;
}

void GraphicsContextGL4::setTexture(u32 index, const std::shared_ptr<gpu::Texture>& textureIn)
{
    POMDOG_ASSERT(!textures_.empty());
    POMDOG_ASSERT(index < static_cast<u32>(textures_.size()));
    static_assert(std::is_unsigned_v<decltype(index)>, "index must be >= 0");

#if defined(POMDOG_DEBUG_BUILD)
    POMDOG_ASSERT(!weakTextures_.empty());
    POMDOG_ASSERT(index < static_cast<u32>(weakTextures_.size()));
    weakTextures_[index] = textureIn;
#endif

    constexpr GLenum textureType = GL_TEXTURE_2D;

    if (textures_[index] && *textures_[index] != textureType) {
        // Unbind texture
        setTexture(index);
    }

    textures_[index] = textureType;

    const auto usage = textureIn->getUsage();
    if (hasFlag(usage, TextureUsage::Sampled)) {
        const auto textureGL4 = static_down_cast<Texture2DGL4>(textureIn.get());
        POMDOG_ASSERT(textureGL4 != nullptr);
        applyTexture2D(index, textureGL4->getTextureHandle());
    }
    else if (hasFlag(usage, TextureUsage::RenderTarget)) {
        const auto renderTargetGL4 = static_down_cast<RenderTarget2DGL4>(textureIn.get());
        POMDOG_ASSERT(renderTargetGL4 != nullptr);
        applyTexture2D(index, renderTargetGL4->getTextureHandle());
    }
    else {
        POMDOG_ASSERT(false);
    }
}

void GraphicsContextGL4::beginRenderPass(const RenderPass& renderPass)
{
    POMDOG_ASSERT(renderTargets_.front() == nullptr);

    POMDOG_ASSERT(renderPass.colorAttachments.front().texture != nullptr);
    const bool useBackBuffer = isBackBuffer(renderPass.colorAttachments.front().texture.get());
    const auto& depthStencilAttachment = renderPass.depthStencilAttachment;
    const bool useDepthStencil = depthStencilAttachment.has_value();
    POMDOG_ASSERT(!useDepthStencil || (useBackBuffer == isBackBufferDepthStencil(depthStencilAttachment->texture.get())));

    // NOTE: The default framebuffer keeps its depth and stencil storage, so a pass
    // without a depth-stencil attachment disables the tests instead.
    if (depthStencilEnabled_ != useDepthStencil) {
        depthStencilEnabled_ = useDepthStencil;
        needToApplyPipelineState_ = true;
    }

    std::size_t colorCount = 1;
    bool hasDepth = false;
    bool hasStencil = false;
    Rect2D bounds{0, 0, 1, 1};

#if defined(POMDOG_DEBUG_BUILD)
    renderPassFormats_ = {};
#endif

    if (useBackBuffer) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        hasDepth = useDepthStencil && backBufferHasDepth_;
        hasStencil = useDepthStencil && backBufferHasStencil_;

        if (auto device = graphicsDevice_.lock(); device != nullptr) {
            const auto presentationParameters = device->getPresentationParameters();
            bounds = Rect2D{0, 0, presentationParameters.backBufferWidth, presentationParameters.backBufferHeight};
#if defined(POMDOG_DEBUG_BUILD)
            renderPassFormats_.colors[0] = presentationParameters.backBufferFormat;
            renderPassFormats_.colorCount = 1;
            if (useDepthStencil) {
                renderPassFormats_.depthStencil = presentationParameters.depthStencilFormat;
            }
#endif
        }
    }
    else {
        POMDOG_ASSERT(frameBuffer_ != std::nullopt);
        glBindFramebuffer(GL_FRAMEBUFFER, frameBuffer_->value);

        offscreenDepthAttached_ = useDepthStencil;
        if (offscreenDepthAttached_) {
            const auto& depthStencil = depthStencilAttachment->texture;
            setDepthStencilBuffer(*frameBuffer_, depthStencil);
            hasDepth = true;
            hasStencil = SurfaceFormatHelper::hasStencil(depthStencil->getFormat());
        }

        std::array<GLenum, 8> colorAttachments;
        colorCount = 0;
        for (const auto& attachment : renderPass.colorAttachments) {
            if (attachment.texture == nullptr) {
                break;
            }
            auto renderTarget = static_down_cast<RenderTarget2DGL4>(attachment.texture);
            POMDOG_ASSERT(renderTarget != nullptr);
            const auto attachmentPoint = toColorAttachment(colorCount);
            renderTarget->bindToFramebuffer(frameBuffer_->value, attachmentPoint);
            renderTargets_[colorCount] = std::move(renderTarget);
            colorAttachments[colorCount] = attachmentPoint;
            ++colorCount;
        }
        validateFrameBuffer(*frameBuffer_, colorAttachments.data(), static_cast<GLsizei>(colorCount));
        bounds = renderTargets_.front()->getBounds();

#if defined(POMDOG_DEBUG_BUILD)
        for (std::size_t index = 0; index < colorCount; ++index) {
            const auto& renderTarget = renderTargets_[index];
            POMDOG_ASSERT(renderTarget->getBounds() == bounds);
            renderPassFormats_.colors[index] = renderTarget->getFormat();
        }
        renderPassFormats_.colorCount = static_cast<u32>(colorCount);
        if (offscreenDepthAttached_) {
            const auto& depthStencil = depthStencilAttachment->texture;
            POMDOG_ASSERT(depthStencil->getWidth() == bounds.width);
            POMDOG_ASSERT(depthStencil->getHeight() == bounds.height);
            renderPassFormats_.depthStencil = depthStencil->getFormat();
        }
#endif
    }
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "bind render pass attachments");

    std::array<GLenum, 10> discardAtStart;
    std::size_t discardAtStartCount = 0;
    discardAttachmentCount_ = 0;

    const auto setDiscard = [&](GLenum attachment, AttachmentLoadOp loadOp, AttachmentStoreOp storeOp) {
        if (loadOp == AttachmentLoadOp::Discard) {
            discardAtStart[discardAtStartCount] = attachment;
            ++discardAtStartCount;
        }
        if (storeOp == AttachmentStoreOp::Discard) {
            discardAttachments_[discardAttachmentCount_] = attachment;
            ++discardAttachmentCount_;
        }
    };

    for (std::size_t index = 0; index < colorCount; ++index) {
        const auto& color = renderPass.colorAttachments[index];
        auto attachment = backBufferColorAttachment_;
        if (!useBackBuffer) {
            attachment = toColorAttachment(index);
        }
        setDiscard(attachment, color.loadOp, color.storeOp);
    }

    if (hasDepth) {
        const auto attachment = useBackBuffer ? backBufferDepthAttachment_ : GL_DEPTH_ATTACHMENT;
        setDiscard(attachment, depthStencilAttachment->depthLoadOp, depthStencilAttachment->depthStoreOp);
    }
    if (hasStencil) {
        const auto attachment = useBackBuffer ? backBufferStencilAttachment_ : GL_STENCIL_ATTACHMENT;
        setDiscard(attachment, depthStencilAttachment->stencilLoadOp, depthStencilAttachment->stencilStoreOp);
    }

    if (discardAtStartCount != 0) {
        invalidateAttachments(std::span{discardAtStart}.first(discardAtStartCount));
        POMDOG_CHECK_ERROR_GL4(errorReporter_, "invalidate render pass attachments at start");
    }

    // NOTE: Attachment clears cover the entire target, regardless of the previous draw state.
    bool clearing = false;
    const auto beginClear = [&] {
        if (!clearing) {
            glDisable(GL_SCISSOR_TEST);
            needToApplyPipelineState_ = true;
            clearing = true;
        }
    };

    for (std::size_t index = 0; index < colorCount; ++index) {
        const auto& color = renderPass.colorAttachments[index];
        if (color.loadOp == AttachmentLoadOp::Clear) {
            beginClear();
            glClearBufferfv(GL_COLOR, static_cast<GLint>(index), color.clearValue.data());
        }
    }
    if (hasDepth && (depthStencilAttachment->depthLoadOp == AttachmentLoadOp::Clear)) {
        beginClear();
        glDepthMask(GL_TRUE);
        const auto depth = std::clamp(depthStencilAttachment->depthClearValue, 0.0f, 1.0f);
        glClearBufferfv(GL_DEPTH, 0, &depth);
    }
    if (hasStencil && (depthStencilAttachment->stencilLoadOp == AttachmentLoadOp::Clear)) {
        beginClear();
        glStencilMask(~GLuint{0});
        const auto stencil = static_cast<GLint>(depthStencilAttachment->stencilClearValue);
        glClearBufferiv(GL_STENCIL, 0, &stencil);
    }
    POMDOG_CHECK_ERROR_GL4(errorReporter_, "clear render pass attachments");

#if defined(POMDOG_DEBUG_BUILD)
    renderPassWidth_ = bounds.width;
    renderPassHeight_ = bounds.height;
#endif

    // NOTE: Each pass starts with a viewport and scissor rectangle that cover the
    // entire attachment unless the caller supplies them, as Metal and WebGPU do.
    setViewportImpl(renderPass.viewport.value_or(Viewport{bounds}), graphicsDevice_, useBackBuffer);
    const auto scissorRect = renderPass.scissorRect.value_or(bounds);
    POMDOG_ASSERT(RenderPassHelper::isScissorRectInsideAttachment(scissorRect, renderPassWidth_, renderPassHeight_));
    setScissorRectangle(scissorRect, graphicsDevice_, useBackBuffer);
}

void GraphicsContextGL4::endRenderPass()
{
    if (discardAttachmentCount_ != 0) {
        invalidateAttachments(std::span{discardAttachments_}.first(discardAttachmentCount_));
        POMDOG_CHECK_ERROR_GL4(errorReporter_, "invalidate render pass attachments at end");
        discardAttachmentCount_ = 0;
    }
    if (renderTargets_.front() != nullptr) {
        POMDOG_ASSERT(frameBuffer_ != std::nullopt);
        unbindRenderTargetsFromFrameBuffer(*frameBuffer_, renderTargets_);
        if (offscreenDepthAttached_) {
            unbindDepthStencilBufferFromFrameBuffer(*frameBuffer_);
            offscreenDepthAttached_ = false;
        }
    }
}

} // namespace pomdog::gpu::detail::gl4
