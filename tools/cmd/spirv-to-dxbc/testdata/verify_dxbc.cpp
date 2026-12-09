// Copyright mogemimi. Distributed under the MIT license.

// verify_dxbc compares the shaders that spirv-to-dxbc converts with the shaders
// that fxc compiles from the same SPIR-V. It runs both on a Direct3D 11 WARP
// device with the same random constant buffers, mipmapped textures, and inputs.
// Vertex shader outputs are captured with stream output. Pixel shaders draw a
// full-screen triangle whose varyings change across the render targets.

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <d3d11.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT imageSize = 32;
constexpr UINT vertexCount = 64;
constexpr UINT textureSize = 16;
constexpr int seedCount = 3;
constexpr double tolerance = 1e-3;

struct Shader {
    std::string name;
    std::vector<uint8_t> bytes;
    ComPtr<ID3D11ShaderReflection> reflection;
};

struct Device {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11InfoQueue> infoQueue;
};

struct Outcome {
    bool failed = false;
    double maxError = 0.0;
    std::string message;
};

std::vector<uint8_t> readFile(const std::string& path)
{
    std::ifstream stream(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(stream), {});
}

bool findChunk(const std::vector<uint8_t>& dxbc, const char* fourCC, const uint8_t*& data, uint32_t& size)
{
    if (dxbc.size() < 32) {
        return false;
    }
    uint32_t count = 0;
    std::memcpy(&count, dxbc.data() + 28, 4);
    for (uint32_t i = 0; i < count && 32 + 4 * i + 4 <= dxbc.size(); ++i) {
        uint32_t offset = 0;
        std::memcpy(&offset, dxbc.data() + 32 + 4 * i, 4);
        if (offset + 8 <= dxbc.size() && std::memcmp(dxbc.data() + offset, fourCC, 4) == 0) {
            std::memcpy(&size, dxbc.data() + offset + 4, 4);
            data = dxbc.data() + offset + 8;
            return offset + 8 + size <= dxbc.size();
        }
    }
    return false;
}

bool sameChunk(const Shader& a, const Shader& b, const char* fourCC)
{
    const uint8_t* da = nullptr;
    const uint8_t* db = nullptr;
    uint32_t sa = 0;
    uint32_t sb = 0;
    return findChunk(a.bytes, fourCC, da, sa) && findChunk(b.bytes, fourCC, db, sb) && sa == sb &&
           std::memcmp(da, db, sa) == 0;
}

// Returns the warnings and errors of the debug layer, and fails the outcome on
// an error, because a draw that the debug layer rejects proves nothing.
std::string drainMessages(Device& d, Outcome& outcome)
{
    std::string text;
    if (d.infoQueue == nullptr) {
        return text;
    }
    UINT64 count = d.infoQueue->GetNumStoredMessages();
    for (UINT64 i = 0; i < count; ++i) {
        SIZE_T size = 0;
        d.infoQueue->GetMessage(i, nullptr, &size);
        std::vector<uint8_t> storage(size);
        auto message = reinterpret_cast<D3D11_MESSAGE*>(storage.data());
        d.infoQueue->GetMessage(i, message, &size);
        if (message->Severity <= D3D11_MESSAGE_SEVERITY_ERROR) {
            outcome.failed = true;
        }
        if (message->Severity <= D3D11_MESSAGE_SEVERITY_WARNING) {
            // DescriptionByteLength counts the terminating null character.
            text += "    debug layer: ";
            text.append(message->pDescription, strnlen(message->pDescription, message->DescriptionByteLength));
            text += "\n";
        }
    }
    d.infoQueue->ClearStoredMessages();
    return text;
}

DXGI_FORMAT formatOf(D3D_REGISTER_COMPONENT_TYPE type, int count)
{
    static const DXGI_FORMAT floats[] = {DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32G32_FLOAT, DXGI_FORMAT_R32G32B32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT};
    static const DXGI_FORMAT uints[] = {DXGI_FORMAT_R32_UINT, DXGI_FORMAT_R32G32_UINT, DXGI_FORMAT_R32G32B32_UINT, DXGI_FORMAT_R32G32B32A32_UINT};
    static const DXGI_FORMAT sints[] = {DXGI_FORMAT_R32_SINT, DXGI_FORMAT_R32G32_SINT, DXGI_FORMAT_R32G32B32_SINT, DXGI_FORMAT_R32G32B32A32_SINT};
    switch (type) {
    case D3D_REGISTER_COMPONENT_UINT32:
        return uints[count - 1];
    case D3D_REGISTER_COMPONENT_SINT32:
        return sints[count - 1];
    default:
        return floats[count - 1];
    }
}

// Bindings holds the constant buffers, textures, and samplers of one seed.
struct Bindings {
    std::vector<std::pair<UINT, ComPtr<ID3D11Buffer>>> buffers;
    std::vector<std::pair<UINT, ComPtr<ID3D11ShaderResourceView>>> textures;
    std::vector<std::pair<UINT, ComPtr<ID3D11SamplerState>>> samplers;
};

Bindings makeBindings(Device& d, ID3D11ShaderReflection* reflection, std::mt19937& random)
{
    Bindings b;
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    std::uniform_int_distribution<int> smallInt(0, 4);
    D3D11_SHADER_DESC desc = {};
    reflection->GetDesc(&desc);
    for (UINT i = 0; i < desc.BoundResources; ++i) {
        D3D11_SHADER_INPUT_BIND_DESC bind = {};
        reflection->GetResourceBindingDesc(i, &bind);
        if (bind.Type == D3D_SIT_CBUFFER) {
            auto cb = reflection->GetConstantBufferByName(bind.Name);
            D3D11_SHADER_BUFFER_DESC bufferDesc = {};
            cb->GetDesc(&bufferDesc);
            std::vector<float> data((bufferDesc.Size + 15) / 16 * 4);
            for (auto& f : data) {
                f = unit(random);
            }
            for (UINT v = 0; v < bufferDesc.Variables; ++v) {
                auto variable = cb->GetVariableByIndex(v);
                D3D11_SHADER_VARIABLE_DESC variableDesc = {};
                variable->GetDesc(&variableDesc);
                D3D11_SHADER_TYPE_DESC typeDesc = {};
                variable->GetType()->GetDesc(&typeDesc);
                if (typeDesc.Type == D3D_SVT_INT || typeDesc.Type == D3D_SVT_UINT || typeDesc.Type == D3D_SVT_BOOL) {
                    for (UINT offset = variableDesc.StartOffset; offset < variableDesc.StartOffset + variableDesc.Size; offset += 4) {
                        int value = typeDesc.Type == D3D_SVT_BOOL ? (smallInt(random) & 1) : smallInt(random);
                        std::memcpy(&data[offset / 4], &value, 4);
                    }
                }
            }
            D3D11_BUFFER_DESC bd = {};
            bd.ByteWidth = static_cast<UINT>(data.size() * 4);
            bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            D3D11_SUBRESOURCE_DATA init = {data.data(), 0, 0};
            ComPtr<ID3D11Buffer> buffer;
            d.device->CreateBuffer(&bd, &init, &buffer);
            b.buffers.emplace_back(bind.BindPoint, buffer);
        }
        else if (bind.Type == D3D_SIT_TEXTURE) {
            D3D11_TEXTURE2D_DESC td = {};
            td.Width = textureSize;
            td.Height = textureSize;
            td.MipLevels = std::bit_width(textureSize);
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            td.SampleDesc.Count = 1;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            // Each level holds its own random texels, so the LOD that a
            // sample computes, including its bias, changes the result.
            std::vector<std::vector<float>> levels(td.MipLevels);
            std::vector<D3D11_SUBRESOURCE_DATA> init(td.MipLevels);
            for (UINT level = 0; level < td.MipLevels; ++level) {
                UINT size = textureSize >> level;
                levels[level].resize(size * size * 4);
                for (auto& f : levels[level]) {
                    f = unit(random);
                }
                init[level] = {levels[level].data(), size * 16, 0};
            }
            ComPtr<ID3D11Texture2D> texture;
            ComPtr<ID3D11ShaderResourceView> view;
            d.device->CreateTexture2D(&td, init.data(), &texture);
            d.device->CreateShaderResourceView(texture.Get(), nullptr, &view);
            b.textures.emplace_back(bind.BindPoint, view);
        }
        else if (bind.Type == D3D_SIT_SAMPLER) {
            D3D11_SAMPLER_DESC sd = {};
            sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            sd.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
            sd.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
            sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
            sd.MaxLOD = D3D11_FLOAT32_MAX;
            ComPtr<ID3D11SamplerState> sampler;
            d.device->CreateSamplerState(&sd, &sampler);
            b.samplers.emplace_back(bind.BindPoint, sampler);
        }
    }
    return b;
}

void bind(Device& d, const Bindings& b, bool vertex)
{
    for (auto& [slot, buffer] : b.buffers) {
        ID3D11Buffer* p = buffer.Get();
        vertex ? d.context->VSSetConstantBuffers(slot, 1, &p) : d.context->PSSetConstantBuffers(slot, 1, &p);
    }
    for (auto& [slot, view] : b.textures) {
        ID3D11ShaderResourceView* p = view.Get();
        vertex ? d.context->VSSetShaderResources(slot, 1, &p) : d.context->PSSetShaderResources(slot, 1, &p);
    }
    for (auto& [slot, sampler] : b.samplers) {
        ID3D11SamplerState* p = sampler.Get();
        vertex ? d.context->VSSetSamplers(slot, 1, &p) : d.context->PSSetSamplers(slot, 1, &p);
    }
}

std::vector<uint32_t> readBack(Device& d, ID3D11Resource* resource, bool texture)
{
    ComPtr<ID3D11Resource> staging;
    UINT bytes = 0;
    if (texture) {
        D3D11_TEXTURE2D_DESC td = {};
        static_cast<ID3D11Texture2D*>(resource)->GetDesc(&td);
        td.BindFlags = 0;
        td.Usage = D3D11_USAGE_STAGING;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> t;
        d.device->CreateTexture2D(&td, nullptr, &t);
        staging = t;
        bytes = td.Width * td.Height * 16;
    }
    else {
        D3D11_BUFFER_DESC bd = {};
        static_cast<ID3D11Buffer*>(resource)->GetDesc(&bd);
        bd.BindFlags = 0;
        bd.Usage = D3D11_USAGE_STAGING;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Buffer> buffer;
        d.device->CreateBuffer(&bd, nullptr, &buffer);
        staging = buffer;
        bytes = bd.ByteWidth;
    }
    d.context->CopyResource(staging.Get(), resource);
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    d.context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    std::vector<uint32_t> words(bytes / 4);
    if (texture) {
        for (UINT y = 0; y < imageSize; ++y) {
            std::memcpy(&words[y * imageSize * 4], static_cast<uint8_t*>(mapped.pData) + y * mapped.RowPitch, imageSize * 16);
        }
    }
    else {
        std::memcpy(words.data(), mapped.pData, bytes);
    }
    d.context->Unmap(staging.Get(), 0);
    return words;
}

void compare(const std::vector<uint32_t>& expected, const std::vector<uint32_t>& actual, const std::vector<bool>& isFloat, Outcome& outcome)
{
    for (size_t i = 0; i < expected.size(); ++i) {
        double error = 0.0;
        if (isFloat.empty() || isFloat[i % isFloat.size()]) {
            float a = std::bit_cast<float>(expected[i]);
            float b = std::bit_cast<float>(actual[i]);
            if (std::isnan(a) && std::isnan(b)) {
                continue;
            }
            error = std::isnan(a) != std::isnan(b) ? INFINITY : std::abs(double(a) - double(b)) / std::max(1.0, std::abs(double(a)));
        }
        else if (expected[i] != actual[i]) {
            error = INFINITY;
        }
        outcome.maxError = std::max(outcome.maxError, error);
    }
}

// runVertex draws points with random attributes and captures the outputs.
std::vector<uint32_t> runVertex(Device& d, const Shader& shader, const Shader& reference, const std::vector<uint8_t>& vertices, const Bindings& b, std::string& error)
{
    D3D11_SHADER_DESC desc = {};
    reference.reflection->GetDesc(&desc);
    std::vector<D3D11_INPUT_ELEMENT_DESC> elements;
    for (UINT i = 0; i < desc.InputParameters; ++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p = {};
        reference.reflection->GetInputParameterDesc(i, &p);
        if (p.SystemValueType == D3D_NAME_UNDEFINED) {
            elements.push_back({p.SemanticName, p.SemanticIndex, formatOf(p.ComponentType, std::popcount(p.Mask)), 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0});
        }
    }
    std::vector<D3D11_SO_DECLARATION_ENTRY> entries;
    UINT stride = 0;
    for (UINT i = 0; i < desc.OutputParameters; ++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p = {};
        reference.reflection->GetOutputParameterDesc(i, &p);
        BYTE count = static_cast<BYTE>(std::popcount(p.Mask));
        entries.push_back({0, p.SemanticName, p.SemanticIndex, 0, count, 0});
        stride += 4 * count;
    }
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11GeometryShader> gs;
    ComPtr<ID3D11InputLayout> layout;
    if (FAILED(d.device->CreateVertexShader(shader.bytes.data(), shader.bytes.size(), nullptr, &vs))) {
        error = "CreateVertexShader failed";
        return {};
    }
    if (FAILED(d.device->CreateGeometryShaderWithStreamOutput(shader.bytes.data(), shader.bytes.size(), entries.data(), static_cast<UINT>(entries.size()), &stride, 1, D3D11_SO_NO_RASTERIZED_STREAM, nullptr, &gs))) {
        error = "CreateGeometryShaderWithStreamOutput failed";
        return {};
    }
    if (!elements.empty() && FAILED(d.device->CreateInputLayout(elements.data(), static_cast<UINT>(elements.size()), shader.bytes.data(), shader.bytes.size(), &layout))) {
        error = "CreateInputLayout failed";
        return {};
    }
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = static_cast<UINT>(vertices.size());
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA init = {vertices.data(), 0, 0};
    ComPtr<ID3D11Buffer> vertexBuffer;
    d.device->CreateBuffer(&bd, &init, &vertexBuffer);
    bd.ByteWidth = stride * vertexCount;
    bd.BindFlags = D3D11_BIND_STREAM_OUTPUT;
    ComPtr<ID3D11Buffer> output;
    d.device->CreateBuffer(&bd, nullptr, &output);

    d.context->ClearState();
    UINT vertexStride = static_cast<UINT>(vertices.size() / vertexCount);
    UINT offset = 0;
    ID3D11Buffer* vb = vertexBuffer.Get();
    d.context->IASetInputLayout(layout.Get());
    d.context->IASetVertexBuffers(0, 1, &vb, &vertexStride, &offset);
    d.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
    d.context->VSSetShader(vs.Get(), nullptr, 0);
    d.context->GSSetShader(gs.Get(), nullptr, 0);
    ID3D11Buffer* so = output.Get();
    d.context->SOSetTargets(1, &so, &offset);
    bind(d, b, true);
    d.context->Draw(vertexCount, 0);
    d.context->SOSetTargets(0, nullptr, nullptr);
    return readBack(d, output.Get(), false);
}

// Returns the HLSL interpolation modifier that the dcl_input_ps instruction of
// a pixel shader declares for each input register, or null for a register
// without the instruction.
std::vector<const char*> inputInterpolations(const Shader& shader)
{
    std::vector<const char*> modifiers(32, nullptr);
    const uint8_t* data = nullptr;
    uint32_t size = 0;
    if (!findChunk(shader.bytes, "SHDR", data, size)) {
        return modifiers;
    }
    std::vector<uint32_t> tokens(size / 4);
    std::memcpy(tokens.data(), data, tokens.size() * 4);
    // NOTE: An opcode token holds the opcode in bits 0 to 10 and the length of
    // the instruction in bits 24 to 30, except customdata (35), whose length is
    // the next token. dcl_input_ps (98) holds the interpolation mode in bits 11
    // to 14, and its register index follows the operand token and any extended
    // operand token.
    static const char* const names[] = {
        "", "nointerpolation ", "", "centroid ", "noperspective ", "noperspective centroid ", "sample ", "noperspective sample "};
    for (size_t i = 2; i + 1 < tokens.size();) {
        uint32_t opcode = tokens[i] & 0x7ff;
        uint32_t length = opcode == 35 ? tokens[i + 1] : (tokens[i] >> 24) & 0x7f;
        if (length == 0) {
            break;
        }
        size_t index = i + ((tokens[i + 1] >> 31) != 0 ? 3 : 2);
        if (opcode == 98 && index < i + length && index < tokens.size()) {
            uint32_t mode = (tokens[i] >> 11) & 0xf;
            if (tokens[index] < modifiers.size() && mode < std::size(names)) {
                modifiers[tokens[index]] = names[mode];
            }
        }
        i += length;
    }
    return modifiers;
}

std::string generateVertexShader(const Shader& shader, std::mt19937& random)
{
    std::uniform_real_distribution<float> range(-1.0f, 1.0f);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    ID3D11ShaderReflection* ps = shader.reflection.Get();
    // NOTE: fxc packs varyings of different interpolation modes into different
    // registers, so the outputs take the modes of the inputs to match them.
    std::vector<const char*> interpolations = inputInterpolations(shader);
    D3D11_SHADER_DESC desc = {};
    ps->GetDesc(&desc);
    std::vector<D3D11_SIGNATURE_PARAMETER_DESC> varyings;
    bool position = false;
    for (UINT i = 0; i < desc.InputParameters; ++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p = {};
        ps->GetInputParameterDesc(i, &p);
        if (p.SystemValueType == D3D_NAME_POSITION) {
            position = true;
        }
        else if (p.SystemValueType == D3D_NAME_UNDEFINED) {
            varyings.push_back(p);
        }
    }
    // Declare varyings in location order, as spirv-cross does, so that fxc
    // packs them as it packed the pixel shader inputs.
    std::sort(varyings.begin(), varyings.end(), [](auto& a, auto& b) { return a.SemanticIndex < b.SemanticIndex; });
    std::string decl = "struct VSOut {\n";
    std::string body = "VSOut main(uint id : SV_VertexID) {\n    float2 uv = float2((id << 1) & 2, id & 2);\n    VSOut o;\n";
    for (size_t k = 0; k < varyings.size(); ++k) {
        auto& p = varyings[k];
        int count = std::popcount(p.Mask);
        std::string scalar = "int";
        if (p.ComponentType == D3D_REGISTER_COMPONENT_FLOAT32) {
            scalar = "float";
        }
        else if (p.ComponentType == D3D_REGISTER_COMPONENT_UINT32) {
            scalar = "uint";
        }
        std::string type = scalar + (count > 1 ? std::to_string(count) : "");
        std::string modifier = scalar == "float" ? "" : "nointerpolation ";
        if (p.Register < interpolations.size() && interpolations[p.Register] != nullptr) {
            modifier = interpolations[p.Register];
        }
        decl += "    " + modifier + type + " m" + std::to_string(k) + " : " + p.SemanticName + std::to_string(p.SemanticIndex) + ";\n";
        body += "    o.m" + std::to_string(k) + " = " + type + "(";
        for (int c = 0; c < count; ++c) {
            char term[128];
            std::snprintf(term, sizeof(term), "%suv.x * %.6f + uv.y * %.6f + %.6f", c > 0 ? ", " : "", range(random), range(random), unit(random));
            body += term;
        }
        body += ");\n";
    }
    decl += "    float4 pos : SV_Position;\n};\n";
    body += "    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0.5, 1);\n    return o;\n}\n";
    (void)position;
    return decl + body;
}

std::vector<uint32_t> runPixel(Device& d, const Shader& shader, const Shader& reference, ID3D11VertexShader* vs, const Bindings& b, std::string& error)
{
    ComPtr<ID3D11PixelShader> ps;
    if (FAILED(d.device->CreatePixelShader(shader.bytes.data(), shader.bytes.size(), nullptr, &ps))) {
        error = "CreatePixelShader failed";
        return {};
    }
    D3D11_SHADER_DESC desc = {};
    reference.reflection->GetDesc(&desc);
    std::vector<ComPtr<ID3D11Texture2D>> targets;
    std::vector<ComPtr<ID3D11RenderTargetView>> views;
    std::vector<ID3D11RenderTargetView*> slots(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT);
    UINT slotCount = 0;
    for (UINT i = 0; i < desc.OutputParameters; ++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p = {};
        reference.reflection->GetOutputParameterDesc(i, &p);
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = imageSize;
        td.Height = imageSize;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = formatOf(p.ComponentType, 4);
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11RenderTargetView> view;
        d.device->CreateTexture2D(&td, nullptr, &texture);
        d.device->CreateRenderTargetView(texture.Get(), nullptr, &view);
        const float clear[4] = {0.25f, 0.5f, 0.75f, 1.0f};
        d.context->ClearRenderTargetView(view.Get(), clear);
        slots[p.Register] = view.Get();
        slotCount = std::max(slotCount, p.Register + 1);
        targets.push_back(texture);
        views.push_back(view);
    }
    d.context->ClearState();
    D3D11_VIEWPORT viewport = {0, 0, float(imageSize), float(imageSize), 0, 1};
    d.context->RSSetViewports(1, &viewport);
    d.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    d.context->VSSetShader(vs, nullptr, 0);
    d.context->PSSetShader(ps.Get(), nullptr, 0);
    d.context->OMSetRenderTargets(slotCount, slots.data(), nullptr);
    bind(d, b, false);
    d.context->Draw(3, 0);
    std::vector<uint32_t> words;
    for (auto& texture : targets) {
        auto w = readBack(d, texture.Get(), true);
        words.insert(words.end(), w.begin(), w.end());
    }
    return words;
}

Outcome verify(Device& d, const Shader& reference, const Shader& candidate)
{
    Outcome outcome;
    if (!sameChunk(reference, candidate, "ISGN") || !sameChunk(reference, candidate, "OSGN")) {
        outcome.failed = true;
        outcome.message += "    signature differs from fxc\n";
    }
    D3D11_SHADER_DESC desc = {};
    reference.reflection->GetDesc(&desc);
    bool vertex = D3D11_SHVER_GET_TYPE(desc.Version) == D3D11_SHVER_VERTEX_SHADER;
    for (int seed = 0; seed < seedCount && !outcome.failed; ++seed) {
        std::mt19937 random(static_cast<uint32_t>(seed * 7919 + 1));
        Bindings b = makeBindings(d, reference.reflection.Get(), random);
        std::vector<uint32_t> expected;
        std::vector<uint32_t> actual;
        std::vector<bool> isFloat;
        std::string error;
        if (vertex) {
            std::uniform_real_distribution<float> range(-1.0f, 1.0f);
            std::uniform_int_distribution<int> smallInt(0, 4);
            std::vector<uint8_t> vertices;
            for (UINT v = 0; v < vertexCount; ++v) {
                for (UINT i = 0; i < desc.InputParameters; ++i) {
                    D3D11_SIGNATURE_PARAMETER_DESC p = {};
                    reference.reflection->GetInputParameterDesc(i, &p);
                    if (p.SystemValueType != D3D_NAME_UNDEFINED) {
                        continue;
                    }
                    for (int c = 0; c < std::popcount(p.Mask); ++c) {
                        uint32_t word = p.ComponentType == D3D_REGISTER_COMPONENT_FLOAT32 ? std::bit_cast<uint32_t>(range(random)) : uint32_t(smallInt(random));
                        vertices.insert(vertices.end(), reinterpret_cast<uint8_t*>(&word), reinterpret_cast<uint8_t*>(&word) + 4);
                    }
                }
            }
            for (UINT i = 0; i < desc.OutputParameters; ++i) {
                D3D11_SIGNATURE_PARAMETER_DESC p = {};
                reference.reflection->GetOutputParameterDesc(i, &p);
                for (int c = 0; c < std::popcount(p.Mask); ++c) {
                    isFloat.push_back(p.ComponentType == D3D_REGISTER_COMPONENT_FLOAT32);
                }
            }
            expected = runVertex(d, reference, reference, vertices, b, error);
            if (error.empty()) {
                actual = runVertex(d, candidate, reference, vertices, b, error);
            }
        }
        else {
            std::string source = generateVertexShader(reference, random);
            ComPtr<ID3DBlob> blob;
            ComPtr<ID3DBlob> errors;
            if (FAILED(D3DCompile(source.data(), source.size(), "generated_vs", nullptr, nullptr, "main", "vs_4_0", 0, 0, &blob, &errors))) {
                outcome.failed = true;
                outcome.message += "    cannot compile the generated vertex shader\n" + source;
                break;
            }
            ComPtr<ID3D11VertexShader> vs;
            d.device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &vs);
            // runPixel reads back the render targets in output order, and
            // integer targets must match bit for bit.
            for (UINT i = 0; i < desc.OutputParameters; ++i) {
                D3D11_SIGNATURE_PARAMETER_DESC p = {};
                reference.reflection->GetOutputParameterDesc(i, &p);
                isFloat.insert(isFloat.end(), imageSize * imageSize * 4, p.ComponentType == D3D_REGISTER_COMPONENT_FLOAT32);
            }
            expected = runPixel(d, reference, reference, vs.Get(), b, error);
            if (error.empty()) {
                actual = runPixel(d, candidate, reference, vs.Get(), b, error);
            }
        }
        if (!error.empty() || expected.size() != actual.size()) {
            outcome.failed = true;
            outcome.message += "    " + (error.empty() ? std::string("output size differs") : error) + "\n";
            break;
        }
        if (std::getenv("VERIFY_DXBC_DUMP") != nullptr && seed == 0) {
            for (size_t i = 0; i < std::min<size_t>(expected.size(), 8); ++i) {
                std::printf("    [%zu] expected %.9g actual %.9g\n", i, std::bit_cast<float>(expected[i]), std::bit_cast<float>(actual[i]));
            }
        }
        compare(expected, actual, isFloat, outcome);
    }
    outcome.message += drainMessages(d, outcome);
    if (outcome.maxError > tolerance) {
        outcome.failed = true;
    }
    return outcome;
}

bool load(const std::string& path, const std::string& name, Shader& shader)
{
    shader.name = name;
    shader.bytes = readFile(path);
    if (shader.bytes.empty()) {
        std::fprintf(stderr, "cannot read %s\n", path.c_str());
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 4) {
        std::fprintf(stderr, "usage: verify_dxbc <reference-dir> <candidate-dir> <shader-name>...\n");
        return 2;
    }
    Device d;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    UINT flags = D3D11_CREATE_DEVICE_DEBUG;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, &level, 1, D3D11_SDK_VERSION, &d.device, nullptr, &d.context))) {
        std::printf("note: the debug layer is not available\n");
        flags = 0;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, &level, 1, D3D11_SDK_VERSION, &d.device, nullptr, &d.context))) {
            std::fprintf(stderr, "cannot create a WARP device\n");
            return 1;
        }
    }
    d.device.As(&d.infoQueue);
    int failures = 0;
    for (int i = 3; i < argc; ++i) {
        std::string name = argv[i];
        Shader reference;
        Shader candidate;
        if (!load(std::string(argv[1]) + "/" + name + ".dxbc", name, reference) ||
            !load(std::string(argv[2]) + "/" + name + ".dxbc", name, candidate)) {
            ++failures;
            continue;
        }
        if (FAILED(D3DReflect(reference.bytes.data(), reference.bytes.size(), IID_PPV_ARGS(&reference.reflection)))) {
            std::printf("FAIL %s: cannot reflect the reference shader\n", name.c_str());
            ++failures;
            continue;
        }
        Outcome outcome = verify(d, reference, candidate);
        std::printf("%s %-44s max relative error %.3g\n%s", outcome.failed ? "FAIL" : "ok  ", name.c_str(), outcome.maxError, outcome.message.c_str());
        failures += outcome.failed ? 1 : 0;
    }
    std::printf("%d of %d shaders failed\n", failures, argc - 3);
    return failures == 0 ? 0 : 1;
}
