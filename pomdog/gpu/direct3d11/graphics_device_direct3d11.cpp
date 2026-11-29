// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/gpu/direct3d11/graphics_device_direct3d11.h"
#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/gpu/backends/buffer_helper.h"
#include "pomdog/gpu/backends/command_list_immediate.h"
#include "pomdog/gpu/backends/shader_compile_options.h"
#include "pomdog/gpu/backends/texture_helper.h"
#include "pomdog/gpu/buffer_bind_flags.h"
#include "pomdog/gpu/buffer_desc.h"
#include "pomdog/gpu/buffer_usage.h"
#include "pomdog/gpu/constant_buffer.h"
#include "pomdog/gpu/direct3d11/buffer_direct3d11.h"
#include "pomdog/gpu/direct3d11/depth_stencil_buffer_direct3d11.h"
#include "pomdog/gpu/direct3d11/pipeline_state_direct3d11.h"
#include "pomdog/gpu/direct3d11/render_target2d_direct3d11.h"
#include "pomdog/gpu/direct3d11/sampler_state_direct3d11.h"
#include "pomdog/gpu/direct3d11/shader_direct3d11.h"
#include "pomdog/gpu/direct3d11/texture2d_direct3d11.h"
#include "pomdog/gpu/graphics_backend.h"
#include "pomdog/gpu/index_buffer.h"
#include "pomdog/gpu/pipeline_desc.h"
#include "pomdog/gpu/pixel_format.h"
#include "pomdog/gpu/texture_desc.h"
#include "pomdog/gpu/vertex_buffer.h"
#include "pomdog/memory/unsafe_ptr.h"
#include "pomdog/utility/assert.h"
#include "pomdog/utility/string_format.h"
#include "pomdog/utility/string_helper.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <array>
#include <cwchar>
#include <iterator>
#include <string_view>
#include <tuple>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::gpu::detail::direct3d11 {
namespace {

using Microsoft::WRL::ComPtr;

[[nodiscard]] std::tuple<ComPtr<ID3D11InfoQueue>, std::unique_ptr<Error>>
buildInfoQueue(unsafe_ptr<ID3D11Device> nativeDevice) noexcept
{
    POMDOG_ASSERT(nativeDevice != nullptr);

    ComPtr<ID3D11InfoQueue> infoQueue = nullptr;
    if (auto hr = nativeDevice->QueryInterface(IID_PPV_ARGS(&infoQueue)); FAILED(hr)) {
        if (hr == E_NOINTERFACE) {
            return std::make_tuple(nullptr, nullptr);
        }
        return std::make_tuple(nullptr, errors::make("failed to get ID3D11InfoQueue"));
    }

    if (infoQueue == nullptr) {
        return std::make_tuple(nullptr, nullptr);
    }

    infoQueue->ClearRetrievalFilter();
    infoQueue->ClearStorageFilter();

    D3D11_INFO_QUEUE_FILTER filter;
    ZeroMemory(&filter, sizeof(filter));

    std::array<D3D11_MESSAGE_SEVERITY, 4> severityList = {
        D3D11_MESSAGE_SEVERITY_CORRUPTION,
        D3D11_MESSAGE_SEVERITY_ERROR,
        D3D11_MESSAGE_SEVERITY_WARNING,
        D3D11_MESSAGE_SEVERITY_INFO,
    };

    filter.DenyList.pSeverityList = severityList.data();
    filter.DenyList.NumSeverities = static_cast<UINT>(severityList.size());

    if (auto hr = infoQueue->AddStorageFilterEntries(&filter); FAILED(hr)) {
        return std::make_tuple(nullptr, errors::make("AddStorageFilterEntries() failed"));
    }
    if (auto hr = infoQueue->AddRetrievalFilterEntries(&filter); FAILED(hr)) {
        return std::make_tuple(nullptr, errors::make("AddRetrievalFilterEntries() failed"));
    }

    return std::make_tuple(std::move(infoQueue), nullptr);
}

#if defined(POMDOG_DEBUG_BUILD)
[[nodiscard]] std::unique_ptr<Error>
checkError(ID3D11InfoQueue* infoQueue) noexcept
{
#if defined(POMDOG_DEBUG_BUILD)
    POMDOG_ASSERT(infoQueue != nullptr);
#endif
    if (infoQueue == nullptr) {
        return nullptr;
    }

    const auto storedMessageCount = infoQueue->GetNumStoredMessages();

    std::string message;
    for (UINT64 i = 0; i < storedMessageCount; ++i) {
        SIZE_T messageByteLength = 0;
        infoQueue->GetMessage(i, nullptr, &messageByteLength);

        if (messageByteLength <= 0) {
            continue;
        }

        std::vector<D3D11_MESSAGE> messageBuffer(messageByteLength);
        infoQueue->GetMessage(i, messageBuffer.data(), &messageByteLength);
        message += messageBuffer.data()->pDescription;
        message += "\n";
    }

    if (!message.empty()) {
        return errors::make(std::move(message));
    }

    return nullptr;
}
#endif

[[nodiscard]] MemoryUsage
toMemoryUsage(BufferUsage bufferUsage) noexcept
{
    return (bufferUsage == BufferUsage::Immutable) ? MemoryUsage::GpuOnly : MemoryUsage::CpuToGpu;
}

[[nodiscard]] std::unique_ptr<Error>
buildDevice(
    AdapterManager& adapters,
    Microsoft::WRL::ComPtr<ID3D11Device3>& device,
    D3D_DRIVER_TYPE& driverType,
    D3D_FEATURE_LEVEL& featureLevel) noexcept
{
    POMDOG_ASSERT(!device);

    UINT createDeviceFlags = 0;
#if defined(POMDOG_DEBUG_BUILD)
    createDeviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    // NOTE: supported Direct2D1
    //createDeviceFlags |= D3D11_CREATE_DEVICE_BGRA_SUPPORT;

    constexpr std::array<D3D_DRIVER_TYPE, 3> driverTypes = {{
        D3D_DRIVER_TYPE_HARDWARE,
        D3D_DRIVER_TYPE_WARP,
        D3D_DRIVER_TYPE_REFERENCE,
    }};

    constexpr std::array<D3D_FEATURE_LEVEL, 7> featureLevels = {{
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,
        D3D_FEATURE_LEVEL_9_3,
        D3D_FEATURE_LEVEL_9_2,
        D3D_FEATURE_LEVEL_9_1,
    }};

    HRESULT hr = S_OK;

    ComPtr<ID3D11Device> d3d11Device;

    auto adapter = adapters.getActiveAdapter();
    for (auto& type : driverTypes) {
        driverType = type;
        hr = D3D11CreateDevice(
            adapter,
            (nullptr != adapter ? D3D_DRIVER_TYPE_UNKNOWN : driverType),
            nullptr,
            createDeviceFlags,
            featureLevels.data(),
            static_cast<UINT>(featureLevels.size()),
            D3D11_SDK_VERSION,
            &d3d11Device,
            &featureLevel,
            nullptr);

        if (SUCCEEDED(hr)) {
            break;
        }
    }

    if (FAILED(hr)) {
        return errors::make("failed to create ID3D11Device");
    }

    // NOTE: Create ID3D11Device3 from ID3D11Device.
    if (hr = d3d11Device->QueryInterface(__uuidof(ID3D11Device3), &device); FAILED(hr)) {
        return errors::make("failed to create ID3D11Device3 from ID3D11Device");
    }
    d3d11Device.Reset();

    return nullptr;
}

[[nodiscard]] std::tuple<GraphicsDeviceInfo, std::unique_ptr<Error>>
makeDeviceInfo(IDXGIAdapter1* adapter, D3D_FEATURE_LEVEL featureLevel) noexcept
{
    POMDOG_ASSERT(adapter != nullptr);

    DXGI_ADAPTER_DESC1 adapterDesc = {};
    if (auto hr = adapter->GetDesc1(&adapterDesc); FAILED(hr)) {
        return std::make_tuple(GraphicsDeviceInfo{}, errors::make("IDXGIAdapter1::GetDesc1() failed"));
    }

    GraphicsDeviceInfo info = {};

    const auto description = std::wstring_view{
        adapterDesc.Description,
        ::wcsnlen(adapterDesc.Description, std::size(adapterDesc.Description))};

    if (!description.empty()) {
        const auto descriptionSize = static_cast<int>(description.size());
        const auto bytes = ::WideCharToMultiByte(CP_UTF8, 0, description.data(), descriptionSize, nullptr, 0, nullptr, nullptr);
        if (bytes <= 0) {
            return std::make_tuple(GraphicsDeviceInfo{}, errors::make("failed to convert the adapter description to UTF-8"));
        }
        info.deviceName.resize(static_cast<std::size_t>(bytes));
        ::WideCharToMultiByte(CP_UTF8, 0, description.data(), descriptionSize, info.deviceName.data(), bytes, nullptr, nullptr);
    }

    // NOTE: D3D_FEATURE_LEVEL holds the major version in bits 12-15 and the minor version in bits 8-11.
    const auto level = static_cast<u32>(featureLevel);
    info.apiVersion = pomdog::format("{}_{}", (level >> 12) & 0xf, (level >> 8) & 0xf);

    return std::make_tuple(std::move(info), nullptr);
}

} // namespace

std::unique_ptr<Error>
AdapterManager::enumAdapters() noexcept
{
    Microsoft::WRL::ComPtr<IDXGIFactory1> dxgiFactory;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&dxgiFactory));

    if (FAILED(hr)) {
        return errors::make("CreateDXGIFactory1() failed");
    }

    UINT i = 0;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> newAdapter;
    while ((hr = dxgiFactory->EnumAdapters1(i, &newAdapter)) != DXGI_ERROR_NOT_FOUND) {
        if (FAILED(hr)) {
            return errors::make("failed to enumerate adapters");
        }

        adapters_.push_back(newAdapter);
        newAdapter.Reset();
        ++i;
    }

    if (adapters_.empty()) {
        return errors::make("List of DXGI adapters is empty");
    }

    POMDOG_ASSERT(!adapters_.empty());
    activeAdapter_ = adapters_.front();
    return nullptr;
}

void AdapterManager::clear()
{
    activeAdapter_.Reset();

    for (auto& adapter : adapters_) {
        adapter.Reset();
    }
    adapters_.clear();
}

IDXGIAdapter1*
AdapterManager::getActiveAdapter() const
{
    POMDOG_ASSERT(activeAdapter_);
    return activeAdapter_.Get();
}

std::tuple<Microsoft::WRL::ComPtr<IDXGIFactory2>, std::unique_ptr<Error>>
AdapterManager::getFactory() noexcept
{
    POMDOG_ASSERT(activeAdapter_ != nullptr);

    ComPtr<IDXGIFactory2> dxgiFactory;
    if (auto hr = activeAdapter_->GetParent(IID_PPV_ARGS(&dxgiFactory)); FAILED(hr)) {
        return std::make_tuple(nullptr, errors::make("failed to get IDXGIFactory2"));
    }

    return std::make_tuple(std::move(dxgiFactory), nullptr);
}

std::unique_ptr<Error>
GraphicsDeviceDirect3D11::initialize(const PresentationParameters& presentationParametersIn) noexcept
{
    driverType_ = D3D_DRIVER_TYPE_NULL;
    featureLevel_ = D3D_FEATURE_LEVEL_11_1;
    presentationParameters_ = presentationParametersIn;
    backBufferAttachments_.configure(presentationParameters_);

    if (auto err = adapters_.enumAdapters(); err != nullptr) {
        return errors::wrap(std::move(err), "failed to enumerate adapters");
    }

    if (auto err = buildDevice(adapters_, device_, driverType_, featureLevel_); err != nullptr) {
        return errors::wrap(std::move(err), "buildDevice() failed");
    }

    if (auto [info, infoErr] = makeDeviceInfo(adapters_.getActiveAdapter(), featureLevel_); infoErr != nullptr) {
        return errors::wrap(std::move(infoErr), "failed to get the device info");
    }
    else {
        deviceInfo_ = std::move(info);
    }

    std::unique_ptr<Error> err;
    std::tie(infoQueue_, err) = buildInfoQueue(device_.Get());
    if (err != nullptr) {
        return errors::wrap(std::move(err), "buildInfoQueue() failed");
    }

    return nullptr;
}

GraphicsDeviceDirect3D11::~GraphicsDeviceDirect3D11() = default;

GraphicsBackend
GraphicsDeviceDirect3D11::getBackendKind() const noexcept
{
    return GraphicsBackend::Direct3D11;
}

GraphicsDeviceInfo
GraphicsDeviceDirect3D11::getDeviceInfo() const noexcept
{
    return deviceInfo_;
}

PresentationParameters
GraphicsDeviceDirect3D11::getPresentationParameters() const noexcept
{
    return presentationParameters_;
}

std::shared_ptr<RenderTarget2D>
GraphicsDeviceDirect3D11::getBackBuffer() const noexcept
{
    return backBufferAttachments_.getRenderTarget();
}

std::shared_ptr<DepthStencilBuffer>
GraphicsDeviceDirect3D11::getBackBufferDepthStencil() const noexcept
{
    return backBufferAttachments_.getDepthStencil();
}

std::tuple<std::shared_ptr<CommandList>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createCommandList() noexcept
{
    auto commandList = std::make_shared<CommandListImmediate>();
    return std::make_tuple(std::move(commandList), nullptr);
}

std::tuple<std::shared_ptr<Buffer>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createBuffer(const BufferDesc& desc) noexcept
{
    return createBuffer(desc, std::span<const u8>{});
}

std::tuple<std::shared_ptr<Buffer>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createBuffer(const BufferDesc& desc, std::span<const u8> initialData) noexcept
{
    POMDOG_ASSERT(device_ != nullptr);
    POMDOG_ASSERT(desc.sizeInBytes > 0);

    auto nativeBuffer = std::make_shared<BufferDirect3D11>();
    POMDOG_ASSERT(nativeBuffer != nullptr);

    if (auto err = nativeBuffer->initialize(device_.Get(), desc, initialData); err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to initialize BufferDirect3D11"));
    }

#if defined(POMDOG_DEBUG_BUILD)
    if (auto err = checkError(infoQueue_.Get()); err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "CheckError() failed"));
    }
#endif

    return std::make_tuple(std::move(nativeBuffer), nullptr);
}

std::tuple<std::shared_ptr<VertexBuffer>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createVertexBuffer(
    const void* vertices,
    u32 vertexCount,
    u32 strideBytes,
    BufferUsage bufferUsage) noexcept
{
    POMDOG_ASSERT(vertices != nullptr);
    POMDOG_ASSERT(vertexCount > 0);
    POMDOG_ASSERT(strideBytes > 0);

    const auto sizeInBytes = vertexCount * strideBytes;

    BufferDesc desc;
    desc.sizeInBytes = sizeInBytes;
    desc.memoryUsage = toMemoryUsage(bufferUsage);
    desc.bindFlags = BufferBindFlags::VertexBuffer;

    auto [buffer, err] = createBuffer(
        desc, std::span<const u8>(static_cast<const u8*>(vertices), sizeInBytes));
    if (err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to create vertex buffer"));
    }

    auto vertexBuffer = std::make_shared<VertexBuffer>(
        std::move(buffer), vertexCount, strideBytes, bufferUsage);
    return std::make_tuple(std::move(vertexBuffer), nullptr);
}

std::tuple<std::shared_ptr<VertexBuffer>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createVertexBuffer(
    u32 vertexCount,
    u32 strideBytes,
    BufferUsage bufferUsage) noexcept
{
    POMDOG_ASSERT(bufferUsage != BufferUsage::Immutable);
    POMDOG_ASSERT(vertexCount > 0);
    POMDOG_ASSERT(strideBytes > 0);

    const auto sizeInBytes = vertexCount * strideBytes;

    BufferDesc desc;
    desc.sizeInBytes = sizeInBytes;
    desc.memoryUsage = toMemoryUsage(bufferUsage);
    desc.bindFlags = BufferBindFlags::VertexBuffer;

    auto [buffer, err] = createBuffer(desc);
    if (err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to create vertex buffer"));
    }

    auto vertexBuffer = std::make_shared<VertexBuffer>(
        std::move(buffer), vertexCount, strideBytes, bufferUsage);
    return std::make_tuple(std::move(vertexBuffer), nullptr);
}

std::tuple<std::shared_ptr<IndexBuffer>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createIndexBuffer(
    IndexFormat elementSize,
    const void* indices,
    u32 indexCount,
    BufferUsage bufferUsage) noexcept
{
    POMDOG_ASSERT(indexCount > 0);

    const auto sizeInBytes = indexCount * detail::BufferHelper::toIndexElementOffsetBytes(elementSize);

    BufferDesc desc;
    desc.sizeInBytes = sizeInBytes;
    desc.memoryUsage = toMemoryUsage(bufferUsage);
    desc.bindFlags = BufferBindFlags::IndexBuffer;

    auto [buffer, err] = createBuffer(
        desc, std::span<const u8>(static_cast<const u8*>(indices), sizeInBytes));
    if (err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to create index buffer"));
    }

    auto indexBuffer = std::make_shared<IndexBuffer>(
        std::move(buffer), elementSize, indexCount, bufferUsage);
    return std::make_tuple(std::move(indexBuffer), nullptr);
}

std::tuple<std::shared_ptr<IndexBuffer>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createIndexBuffer(
    IndexFormat elementSize,
    u32 indexCount,
    BufferUsage bufferUsage) noexcept
{
    POMDOG_ASSERT(bufferUsage != BufferUsage::Immutable);
    POMDOG_ASSERT(indexCount > 0);

    const auto sizeInBytes = indexCount * detail::BufferHelper::toIndexElementOffsetBytes(elementSize);

    BufferDesc desc;
    desc.sizeInBytes = sizeInBytes;
    desc.memoryUsage = toMemoryUsage(bufferUsage);
    desc.bindFlags = BufferBindFlags::IndexBuffer;

    auto [buffer, err] = createBuffer(desc);
    if (err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to create index buffer"));
    }

    auto indexBuffer = std::make_shared<IndexBuffer>(
        std::move(buffer), elementSize, indexCount, bufferUsage);
    return std::make_tuple(std::move(indexBuffer), nullptr);
}

std::tuple<std::shared_ptr<ConstantBuffer>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createConstantBuffer(
    const void* sourceData,
    u32 sizeInBytes,
    BufferUsage bufferUsage) noexcept
{
    POMDOG_ASSERT(sizeInBytes > 0);

    BufferDesc desc;
    desc.sizeInBytes = sizeInBytes;
    desc.memoryUsage = toMemoryUsage(bufferUsage);
    desc.bindFlags = BufferBindFlags::ConstantBuffer;

    auto [buffer, err] = createBuffer(
        desc, std::span<const u8>(static_cast<const u8*>(sourceData), sizeInBytes));
    if (err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to create constant buffer"));
    }

    auto constantBuffer = std::make_shared<ConstantBuffer>(
        std::move(buffer), sizeInBytes, bufferUsage);
    return std::make_tuple(std::move(constantBuffer), nullptr);
}

std::tuple<std::shared_ptr<ConstantBuffer>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createConstantBuffer(
    u32 sizeInBytes,
    BufferUsage bufferUsage) noexcept
{
    POMDOG_ASSERT(bufferUsage != BufferUsage::Immutable);
    POMDOG_ASSERT(sizeInBytes > 0);

    BufferDesc desc;
    desc.sizeInBytes = sizeInBytes;
    desc.memoryUsage = toMemoryUsage(bufferUsage);
    desc.bindFlags = BufferBindFlags::ConstantBuffer;

    auto [buffer, err] = createBuffer(desc);
    if (err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to create constant buffer"));
    }

    auto constantBuffer = std::make_shared<ConstantBuffer>(
        std::move(buffer), sizeInBytes, bufferUsage);
    return std::make_tuple(std::move(constantBuffer), nullptr);
}

std::tuple<std::shared_ptr<PipelineState>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createPipelineState(const PipelineDesc& descriptor) noexcept
{
    POMDOG_ASSERT(device_ != nullptr);
    auto pipelineState = std::make_shared<PipelineStateDirect3D11>();

    if (auto err = pipelineState->initialize(device_.Get(), descriptor); err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to initialize PipelineStateDirect3D11"));
    }

    return std::make_tuple(std::move(pipelineState), nullptr);
}

std::tuple<std::unique_ptr<Shader>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createShader(
    std::span<const u8> shaderBytecode,
    const detail::ShaderCompileOptions& compileOptions) noexcept
{
    POMDOG_ASSERT(device_ != nullptr);

    switch (compileOptions.profile.pipelineStage) {
    case ShaderPipelineStage::VertexShader: {
        auto shader = std::make_unique<VertexShaderDirect3D11>();
        if (auto err = shader->initialize(device_.Get(), shaderBytecode, compileOptions); err != nullptr) {
            return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to initialize VertexShaderDirect3D11"));
        }
        return std::make_tuple(std::move(shader), nullptr);
    }
    case ShaderPipelineStage::PixelShader: {
        auto shader = std::make_unique<PixelShaderDirect3D11>();
        if (auto err = shader->initialize(device_.Get(), shaderBytecode, compileOptions); err != nullptr) {
            return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to initialize PixelShaderDirect3D11"));
        }
        return std::make_tuple(std::move(shader), nullptr);
    }
    }
    return std::make_tuple(nullptr, errors::make("unsupported shader stage"));
}

std::tuple<std::shared_ptr<RenderTarget2D>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createRenderTarget2D(
    i32 width,
    i32 height) noexcept
{
    return createRenderTarget2D(
        width,
        height,
        false,
        PixelFormat::R8G8B8A8_UNorm);
}

std::tuple<std::shared_ptr<RenderTarget2D>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createRenderTarget2D(
    i32 width,
    i32 height,
    bool generateMipmap,
    PixelFormat format) noexcept
{
    POMDOG_ASSERT(device_ != nullptr);
    POMDOG_ASSERT(width > 0);
    POMDOG_ASSERT(height > 0);

    const auto levelCount = generateMipmap
                                ? detail::TextureHelper::computeMipmapLevelCount(width, height)
                                : 1;

    // TODO: MSAA is not implemented yet.
    constexpr int multiSampleCount = 1;

    auto renderTarget = std::make_shared<RenderTarget2DDirect3D11>();

    if (auto err = renderTarget->initialize(
            device_.Get(),
            width,
            height,
            levelCount,
            format,
            multiSampleCount);
        err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to initialize RenderTarget2DDirect3D11"));
    }

    return std::make_tuple(std::move(renderTarget), nullptr);
}

std::tuple<std::shared_ptr<DepthStencilBuffer>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createDepthStencilBuffer(
    i32 width,
    i32 height,
    PixelFormat depthStencilFormat) noexcept
{
    POMDOG_ASSERT(device_ != nullptr);
    POMDOG_ASSERT(width > 0);
    POMDOG_ASSERT(height > 0);

    // TODO: MSAA is not implemented yet.
    constexpr int multiSampleCount = 1;

    auto depthStencilBuffer = std::make_shared<DepthStencilBufferDirect3D11>();

    if (auto err = depthStencilBuffer->initialize(
            device_.Get(),
            width,
            height,
            depthStencilFormat,
            multiSampleCount);
        err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to initialize DepthStencilBufferDirect3D11"));
    }

    return std::make_tuple(std::move(depthStencilBuffer), nullptr);
}

std::tuple<std::shared_ptr<SamplerState>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createSamplerState(const SamplerDesc& descriptor) noexcept
{
    POMDOG_ASSERT(device_ != nullptr);
    auto samplerState = std::make_shared<SamplerStateDirect3D11>();

    if (auto err = samplerState->initialize(device_.Get(), descriptor); err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to initialize SamplerStateDirect3D11"));
    }

    return std::make_tuple(std::move(samplerState), nullptr);
}

std::tuple<std::shared_ptr<gpu::Texture2D>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createTexture2D(
    i32 width,
    i32 height) noexcept
{
    return createTexture2D(
        width,
        height,
        false,
        PixelFormat::R8G8B8A8_UNorm);
}

std::tuple<std::shared_ptr<gpu::Texture2D>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createTexture2D(
    std::int32_t width,
    std::int32_t height,
    bool mipMap,
    PixelFormat format) noexcept
{
    POMDOG_ASSERT(device_ != nullptr);
    POMDOG_ASSERT(width > 0);
    POMDOG_ASSERT(height > 0);

    const auto levelCount = mipMap
                                ? detail::TextureHelper::computeMipmapLevelCount(width, height)
                                : 1;

    auto texture = std::make_shared<Texture2DDirect3D11>();

    if (auto err = texture->initialize(
            device_.Get(),
            width,
            height,
            levelCount,
            format);
        err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to initialize Texture2DDirect3D11"));
    }

    return std::make_tuple(std::move(texture), nullptr);
}

std::tuple<std::shared_ptr<gpu::Texture>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::createTexture(const TextureDesc& desc) noexcept
{
    POMDOG_ASSERT(device_ != nullptr);
    POMDOG_ASSERT(desc.width > 0);
    POMDOG_ASSERT(desc.height > 0);

    const auto hasRenderTarget = (static_cast<u8>(desc.usage) & static_cast<u8>(TextureUsage::RenderTarget)) != 0;
    const auto hasDepthStencil = (static_cast<u8>(desc.usage) & static_cast<u8>(TextureUsage::DepthStencil)) != 0;

    if (hasDepthStencil) {
        // TODO: MSAA is not implemented yet.
        constexpr int multiSampleCount = 1;

        auto depthStencil = std::make_shared<DepthStencilBufferDirect3D11>();
        if (auto err = depthStencil->initialize(
                device_.Get(),
                desc.width,
                desc.height,
                desc.format,
                multiSampleCount);
            err != nullptr) {
            return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to initialize DepthStencilBufferDirect3D11"));
        }
        return std::make_tuple(std::move(depthStencil), nullptr);
    }

    if (hasRenderTarget) {
        // TODO: MSAA is not implemented yet.
        constexpr int multiSampleCount = 1;

        auto renderTarget = std::make_shared<RenderTarget2DDirect3D11>();
        if (auto err = renderTarget->initialize(
                device_.Get(),
                desc.width,
                desc.height,
                desc.mipLevels,
                desc.format,
                multiSampleCount);
            err != nullptr) {
            return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to initialize RenderTarget2DDirect3D11"));
        }
        return std::make_tuple(std::move(renderTarget), nullptr);
    }

    auto texture = std::make_shared<Texture2DDirect3D11>();
    if (auto err = texture->initialize(
            device_.Get(),
            desc.width,
            desc.height,
            desc.mipLevels,
            desc.format);
        err != nullptr) {
        return std::make_tuple(nullptr, errors::wrap(std::move(err), "failed to initialize Texture2DDirect3D11"));
    }
    return std::make_tuple(std::move(texture), nullptr);
}

Microsoft::WRL::ComPtr<ID3D11Device3>
GraphicsDeviceDirect3D11::getDevice() const noexcept
{
    return device_;
}

std::tuple<Microsoft::WRL::ComPtr<IDXGIFactory2>, std::unique_ptr<Error>>
GraphicsDeviceDirect3D11::getDXGIFactory() noexcept
{
    return adapters_.getFactory();
}

void GraphicsDeviceDirect3D11::clientSizeChanged(i32 width, i32 height)
{
    presentationParameters_.backBufferWidth = width;
    presentationParameters_.backBufferHeight = height;
    backBufferAttachments_.configure(presentationParameters_);
}

} // namespace pomdog::gpu::detail::direct3d11
