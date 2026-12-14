// Copyright mogemimi. Distributed under the MIT license.

// verify_metallib compares the Metal libraries that spirv-to-metallib converts
// with the libraries that the Metal toolchain builds from the MSL of
// spirv-cross. It reads the varyings and color outputs of each shader from
// that MSL, and runs both libraries with the same random buffers, mipmapped
// textures, and inputs. A vertex function draws random triangles, and a generated
// fragment function writes its position and outputs to float render targets.
// A fragment function draws a full-screen triangle whose varyings, from a
// generated vertex function, change across the render targets.

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr int imageSize = 64;
constexpr int pixelCount = imageSize * imageSize;
constexpr int triangleCount = 256;
constexpr int textureSize = 16;
constexpr int seedCount = 3;
constexpr int maxPorts = 32;
constexpr int maxTargets = 8;
constexpr int maxBuffers = 31;
constexpr int maxTextures = 16;
constexpr int vertexBufferIndex = 30;
constexpr double tolerance = 1e-3;

// mismatchLimit is the fraction of the pixels that may differ when a vertex
// function draws triangles, because a position that differs in its last bits
// can move an edge across the center of a pixel.
constexpr double mismatchLimit = 1e-3;

struct Random {
    uint64_t state = 0;
};

// nextRandom returns the next value of a SplitMix64 sequence.
uint64_t nextRandom(Random& r)
{
    uint64_t z = (r.state += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

float unitRandom(Random& r)
{
    return static_cast<float>(nextRandom(r) >> 40) / static_cast<float>(1 << 24);
}

float signedRandom(Random& r)
{
    return unitRandom(r) * 2.0f - 1.0f;
}

uint32_t smallRandom(Random& r)
{
    return static_cast<uint32_t>(nextRandom(r) % 5);
}

enum class Scalar {
    Float,
    Int,
    UInt,
};

// Port is a varying or a color output of an entry point.
struct Port {
    std::string type;     // the MSL type, such as float2
    std::string semantic; // user(locnN) or color(N)
    Scalar scalar = Scalar::Float;
    int components = 0;
};

struct Interface {
    bool vertex = false;
    std::vector<Port> varyings; // vertex outputs or fragment inputs, without the position
    std::vector<Port> colors;
};

struct Outcome {
    bool failed = false;
    double maxError = 0.0;
    int mismatched = 0;
    int covered = 0;
    std::string message;
};

[[gnu::format(printf, 2, 3)]] void note(Outcome& outcome, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    va_list copy;
    va_copy(copy, args);
    const int length = std::vsnprintf(nullptr, 0, format, copy);
    va_end(copy);
    if (length > 0) {
        std::string text(static_cast<size_t>(length), '\0');
        std::vsnprintf(text.data(), text.size() + 1, format, args);
        outcome.message += text;
    }
    va_end(args);
}

bool parseType(const std::string& type, Port& port)
{
    constexpr std::pair<std::string_view, Scalar> scalars[] = {
        {"float", Scalar::Float},
        {"uint", Scalar::UInt},
        {"int", Scalar::Int},
    };
    for (const auto& [name, scalar] : scalars) {
        if (!type.starts_with(name)) {
            continue;
        }
        const std::string_view rest = std::string_view(type).substr(name.size());
        if (rest.empty()) {
            port.components = 1;
        }
        else if (rest.size() == 1 && rest[0] >= '2' && rest[0] <= '4') {
            port.components = rest[0] - '0';
        }
        else {
            continue;
        }
        port.scalar = scalar;
        port.type = type;
        return true;
    }
    return false;
}

// parseInterface reads the stage, the varyings, and the color outputs of the
// entry point from the MSL that spirv-cross writes. spirv-cross declares each
// member of the input and output structures on its own line, such as
// "float2 TextureCoord [[user(locn1)]];".
bool parseInterface(const std::string& path, Interface& interface, Outcome& outcome)
{
    interface = Interface{};
    std::ifstream file(path);
    if (!file) {
        note(outcome, "    cannot read %s\n", path.c_str());
        return false;
    }
    bool staged = false;
    std::string line;
    while (std::getline(file, line)) {
        const std::string s = line.substr(std::min(line.find_first_not_of(" \t"), line.size()));
        if (s.starts_with("vertex ") || s.starts_with("fragment ")) {
            interface.vertex = s[0] == 'v';
            staged = true;
            continue;
        }
        const size_t open = s.find("[[");
        const size_t close = open != std::string::npos ? s.find("]];", open) : std::string::npos;
        if (close == std::string::npos) {
            continue;
        }
        const std::string type = s.substr(0, s.find_first_of(" \t"));
        std::string attributes = s.substr(open + 2, close - open - 2);
        const bool user = attributes.starts_with("user(");
        const bool color = attributes.starts_with("color(");
        if (!user && !color) {
            continue;
        }
        Port port;
        if (!parseType(type, port)) {
            note(outcome, "    %s: unsupported interface type %s\n", path.c_str(), type.c_str());
            return false;
        }
        attributes = attributes.substr(0, attributes.find(','));
        port.semantic = attributes;
        if (user && interface.varyings.size() < maxPorts) {
            interface.varyings.push_back(port);
        }
        else if (color && interface.colors.size() < maxTargets && std::atoi(attributes.c_str() + 6) < maxTargets) {
            interface.colors.push_back(port);
        }
        else {
            note(outcome, "    %s: too many varyings or color outputs\n", path.c_str());
            return false;
        }
    }
    if (!staged) {
        note(outcome, "    %s: no vertex or fragment function\n", path.c_str());
        return false;
    }
    return true;
}

id<MTLFunction> loadFunction(id<MTLDevice> device, const std::string& path, Outcome& outcome)
{
    NSError* error = nil;
    NSData* bytes = [NSData dataWithContentsOfFile:@(path.c_str()) options:0 error:&error];
    if (bytes == nil) {
        note(outcome, "    %s: %s\n", path.c_str(), error.localizedDescription.UTF8String);
        return nil;
    }
    dispatch_data_t data = dispatch_data_create(bytes.bytes, bytes.length, nullptr, DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    id<MTLLibrary> library = [device newLibraryWithData:data error:&error];
    if (library == nil) {
        note(outcome, "    %s: %s\n", path.c_str(), error.localizedDescription.UTF8String);
        return nil;
    }
    if (library.functionNames.count != 1) {
        note(outcome, "    %s: expected one function\n", path.c_str());
        return nil;
    }
    return [library newFunctionWithName:library.functionNames.firstObject];
}

id<MTLFunction> compileFunction(id<MTLDevice> device, NSString* source, NSString* name, Outcome& outcome)
{
    MTLCompileOptions* options = [MTLCompileOptions new];
    options.languageVersion = MTLLanguageVersion2_1;
    NSError* error = nil;
    id<MTLLibrary> library = [device newLibraryWithSource:source options:options error:&error];
    if (library == nil) {
        note(outcome, "    cannot compile the generated MSL: %s\n%s", error.localizedDescription.UTF8String, source.UTF8String);
        return nil;
    }
    return [library newFunctionWithName:name];
}

// generateVertexSource returns a vertex function that draws a full-screen
// triangle with the varyings that a fragment function reads. Each float
// varying changes linearly across the render targets.
NSString* generateVertexSource(const Interface& fragment, Random& r)
{
    NSMutableString* s = [NSMutableString stringWithString:@"#include <metal_stdlib>\nusing namespace metal;\n\n"
                                                           @"struct Out {\n    float4 position [[position]];\n"];
    for (size_t k = 0; k < fragment.varyings.size(); ++k) {
        const Port& p = fragment.varyings[k];
        [s appendFormat:@"    %s m%zu [[%s]];\n", p.type.c_str(), k, p.semantic.c_str()];
    }
    [s appendString:@"};\n\nvertex Out generated_vs(uint vid [[vertex_id]])\n{\n"
                    @"    float2 uv = float2(float((vid << 1) & 2), float(vid & 2));\n    Out out;\n"
                    @"    out.position = float4(uv * float2(2, -2) + float2(-1, 1), 0.5, 1);\n"];
    for (size_t k = 0; k < fragment.varyings.size(); ++k) {
        const Port& p = fragment.varyings[k];
        [s appendFormat:@"    out.m%zu = %s(", k, p.type.c_str()];
        for (int c = 0; c < p.components; ++c) {
            if (p.scalar == Scalar::Float) {
                [s appendFormat:@"%suv.x * %.6f + uv.y * %.6f + %.6f",
                                c > 0 ? ", " : "",
                                signedRandom(r),
                                signedRandom(r),
                                unitRandom(r)];
            }
            else {
                [s appendFormat:@"%s%u", c > 0 ? ", " : "", smallRandom(r)];
            }
        }
        [s appendString:@");\n"];
    }
    [s appendString:@"    return out;\n}\n"];
    return s;
}

// generateCaptureSource returns a fragment function that writes the position
// and the varyings of a vertex function to float render targets, four
// components each. It returns nil if the components need more targets than
// Metal has.
NSString* generateCaptureSource(const Interface& vertex, int& targetCount)
{
    NSMutableString* s = [NSMutableString stringWithString:@"#include <metal_stdlib>\nusing namespace metal;\n\n"
                                                           @"struct In {\n    float4 position [[position]];\n"];
    NSMutableArray<NSString*>* components =
        [NSMutableArray arrayWithObjects:@"in.position.x", @"in.position.y", @"in.position.z", @"in.position.w", nil];
    for (size_t k = 0; k < vertex.varyings.size(); ++k) {
        const Port& p = vertex.varyings[k];
        [s appendFormat:@"    %s m%zu [[%s%s]];\n", p.type.c_str(), k, p.semantic.c_str(), p.scalar == Scalar::Float ? "" : ", flat"];
        for (int c = 0; c < p.components; ++c) {
            if (p.components == 1) {
                [components addObject:[NSString stringWithFormat:@"float(in.m%zu)", k]];
            }
            else {
                [components addObject:[NSString stringWithFormat:@"float(in.m%zu.%c)", k, "xyzw"[c]]];
            }
        }
    }
    targetCount = static_cast<int>(components.count + 3) / 4;
    if (targetCount > maxTargets) {
        return nil;
    }
    while (components.count < static_cast<NSUInteger>(targetCount) * 4) {
        [components addObject:@"0"];
    }
    [s appendString:@"};\n\nstruct Out {\n"];
    for (int t = 0; t < targetCount; ++t) {
        [s appendFormat:@"    float4 c%d [[color(%d)]];\n", t, t];
    }
    [s appendString:@"};\n\nfragment Out generated_ps(In in [[stage_in]])\n{\n    Out out;\n"];
    for (int t = 0; t < targetCount; ++t) {
        [s appendFormat:@"    out.c%d = float4(%@, %@, %@, %@);\n",
                        t,
                        components[4 * t],
                        components[4 * t + 1],
                        components[4 * t + 2],
                        components[4 * t + 3]];
    }
    [s appendString:@"    return out;\n}\n"];
    return s;
}

// Target is the format of one color attachment.
struct Target {
    MTLPixelFormat format = MTLPixelFormatInvalid;
    int bytesPerPixel = 0;
    bool isFloat = false;
};

Target targetFor(const Port& port)
{
    constexpr MTLPixelFormat formats[3][3] = {
        {MTLPixelFormatR32Float, MTLPixelFormatRG32Float, MTLPixelFormatRGBA32Float},
        {MTLPixelFormatR32Sint, MTLPixelFormatRG32Sint, MTLPixelFormatRGBA32Sint},
        {MTLPixelFormatR32Uint, MTLPixelFormatRG32Uint, MTLPixelFormatRGBA32Uint},
    };
    // Metal has no three-component color formats.
    const int size = port.components == 3 ? 4 : port.components;
    return Target{
        formats[static_cast<int>(port.scalar)][size == 4 ? 2 : size - 1],
        4 * size,
        port.scalar == Scalar::Float,
    };
}

// Bindings holds the buffers, textures, and samplers of one seed, for the
// vertex and the fragment stage.
struct Bindings {
    std::array<std::array<id<MTLBuffer>, maxBuffers>, 2> buffers = {};
    std::array<std::array<id<MTLTexture>, maxTextures>, 2> textures = {};
    std::array<std::array<id<MTLSamplerState>, maxTextures>, 2> samplers = {};
};

void patchArray(MTLArrayType* array, uint8_t* data, NSUInteger size, NSUInteger base, Random& r);

void writeIntegers(MTLDataType type, uint8_t* data, NSUInteger size, NSUInteger offset, Random& r)
{
    NSUInteger count = 0;
    if (type >= MTLDataTypeInt && type <= MTLDataTypeInt4) {
        count = type - MTLDataTypeInt + 1;
    }
    else if (type >= MTLDataTypeUInt && type <= MTLDataTypeUInt4) {
        count = type - MTLDataTypeUInt + 1;
    }
    for (NSUInteger c = 0; c < count && offset + 4 * c + 4 <= size; ++c) {
        const uint32_t value = smallRandom(r);
        std::memcpy(data + offset + 4 * c, &value, 4);
    }
}

// patchIntegers replaces the random floats of the integer members of a
// uniform block with small integers.
void patchIntegers(MTLStructType* type, uint8_t* data, NSUInteger size, NSUInteger base, Random& r)
{
    for (MTLStructMember* member in type.members) {
        const NSUInteger offset = base + member.offset;
        if (member.dataType == MTLDataTypeStruct) {
            patchIntegers([member structType], data, size, offset, r);
        }
        else if (member.dataType == MTLDataTypeArray) {
            patchArray([member arrayType], data, size, offset, r);
        }
        else {
            writeIntegers(member.dataType, data, size, offset, r);
        }
    }
}

void patchArray(MTLArrayType* array, uint8_t* data, NSUInteger size, NSUInteger base, Random& r)
{
    for (NSUInteger i = 0; i < array.arrayLength; ++i) {
        const NSUInteger offset = base + i * array.stride;
        if (array.elementType == MTLDataTypeStruct) {
            patchIntegers([array elementStructType], data, size, offset, r);
        }
        else if (array.elementType == MTLDataTypeArray) {
            patchArray([array elementArrayType], data, size, offset, r);
        }
        else {
            writeIntegers(array.elementType, data, size, offset, r);
        }
    }
}

// addBindings creates random resources for the bindings that the reference
// function uses. The converted function gets the same resources at the same
// indices.
bool addBindings(id<MTLDevice> device, NSArray<id<MTLBinding>>* list, int stage, Bindings& b, Random& r, Outcome& outcome)
{
    for (id<MTLBinding> binding in list) {
        const NSUInteger index = binding.index;
        if (!binding.used || (stage == 0 && binding.type == MTLBindingTypeBuffer && index == vertexBufferIndex)) {
            continue;
        }
        switch (binding.type) {
        case MTLBindingTypeBuffer: {
            if (index >= maxBuffers) {
                note(outcome, "    buffer index %lu is out of range\n", static_cast<unsigned long>(index));
                return false;
            }
            id<MTLBufferBinding> buffer = (id<MTLBufferBinding>)binding;
            const NSUInteger size = (std::max<NSUInteger>(buffer.bufferDataSize, 16) + 3) & ~NSUInteger{3};
            std::vector<float> data(size / 4);
            // Vertex functions get signed values. Products of positive
            // matrices map all vertices near one point, so triangles would
            // lose their area and cover no pixel.
            for (float& value : data) {
                value = stage == 0 ? signedRandom(r) : unitRandom(r);
            }
            if (buffer.bufferStructType != nil) {
                patchIntegers(buffer.bufferStructType, reinterpret_cast<uint8_t*>(data.data()), size, 0, r);
            }
            b.buffers[stage][index] = [device newBufferWithBytes:data.data() length:size options:MTLResourceStorageModeShared];
            break;
        }
        case MTLBindingTypeTexture: {
            if (index >= maxTextures) {
                note(outcome, "    texture index %lu is out of range\n", static_cast<unsigned long>(index));
                return false;
            }
            MTLTextureDescriptor* descriptor = [MTLTextureDescriptor
                texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                             width:textureSize
                                            height:textureSize
                                         mipmapped:YES];
            descriptor.usage = MTLTextureUsageShaderRead;
            id<MTLTexture> texture = [device newTextureWithDescriptor:descriptor];
            // Each level holds its own random texels, so the LOD that a
            // sample computes, including its bias, changes the result.
            std::array<uint8_t, textureSize * textureSize * 4> texels = {};
            for (NSUInteger level = 0; level < texture.mipmapLevelCount; ++level) {
                const NSUInteger size = textureSize >> level;
                for (NSUInteger i = 0; i < size * size * 4; ++i) {
                    texels[i] = static_cast<uint8_t>(nextRandom(r));
                }
                [texture replaceRegion:MTLRegionMake2D(0, 0, size, size)
                           mipmapLevel:level
                             withBytes:texels.data()
                           bytesPerRow:size * 4];
            }
            b.textures[stage][index] = texture;
            break;
        }
        case MTLBindingTypeSampler: {
            if (index >= maxTextures) {
                note(outcome, "    sampler index %lu is out of range\n", static_cast<unsigned long>(index));
                return false;
            }
            MTLSamplerDescriptor* descriptor = [MTLSamplerDescriptor new];
            descriptor.minFilter = MTLSamplerMinMagFilterLinear;
            descriptor.magFilter = MTLSamplerMinMagFilterLinear;
            descriptor.mipFilter = MTLSamplerMipFilterLinear;
            descriptor.sAddressMode = MTLSamplerAddressModeRepeat;
            descriptor.tAddressMode = MTLSamplerAddressModeRepeat;
            b.samplers[stage][index] = [device newSamplerStateWithDescriptor:descriptor];
            break;
        }
        default:
            note(outcome, "    unsupported binding %s\n", binding.name.UTF8String);
            return false;
        }
    }
    return true;
}

id<MTLRenderPipelineState>
makePipeline(
    id<MTLDevice> device,
    id<MTLFunction> vertex,
    id<MTLFunction> fragment,
    MTLVertexDescriptor* vertexDescriptor,
    const std::vector<Target>& targets,
    MTLAutoreleasedRenderPipelineReflection* reflection,
    const char* label,
    Outcome& outcome)
{
    MTLRenderPipelineDescriptor* descriptor = [MTLRenderPipelineDescriptor new];
    descriptor.vertexFunction = vertex;
    descriptor.fragmentFunction = fragment;
    descriptor.vertexDescriptor = vertexDescriptor;
    for (size_t t = 0; t < targets.size(); ++t) {
        descriptor.colorAttachments[t].pixelFormat = targets[t].format;
    }
    NSError* error = nil;
    id<MTLRenderPipelineState> state = nil;
    if (reflection != nullptr) {
        state = [device newRenderPipelineStateWithDescriptor:descriptor
                                                     options:MTLPipelineOptionBindingInfo | MTLPipelineOptionBufferTypeInfo
                                                  reflection:reflection
                                                       error:&error];
    }
    else {
        state = [device newRenderPipelineStateWithDescriptor:descriptor error:&error];
    }
    if (state == nil) {
        note(outcome, "    %s pipeline: %s\n", label, error.localizedDescription.UTF8String);
    }
    return state;
}

// render draws vertexCount vertices and returns the pixels of every render
// target, one target after another.
NSData*
render(
    id<MTLCommandQueue> queue,
    id<MTLRenderPipelineState> state,
    const std::vector<Target>& targets,
    const Bindings& b,
    id<MTLBuffer> vertices,
    NSUInteger vertexCount,
    Outcome& outcome)
{
    id<MTLDevice> device = queue.device;
    MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
    std::array<id<MTLTexture>, maxTargets> textures = {};
    NSUInteger total = 0;
    for (size_t t = 0; t < targets.size(); ++t) {
        if (targets[t].format == MTLPixelFormatInvalid) {
            continue;
        }
        MTLTextureDescriptor* descriptor = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:targets[t].format
                                         width:imageSize
                                        height:imageSize
                                     mipmapped:NO];
        descriptor.usage = MTLTextureUsageRenderTarget;
        descriptor.storageMode = MTLStorageModePrivate;
        textures[t] = [device newTextureWithDescriptor:descriptor];
        pass.colorAttachments[t].texture = textures[t];
        pass.colorAttachments[t].loadAction = MTLLoadActionClear;
        pass.colorAttachments[t].clearColor = MTLClearColorMake(0.25, 0.5, 0.75, 1);
        pass.colorAttachments[t].storeAction = MTLStoreActionStore;
        total += pixelCount * targets[t].bytesPerPixel;
    }
    id<MTLBuffer> readback = [device newBufferWithLength:total options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> commands = [queue commandBuffer];
    id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
    [encoder setRenderPipelineState:state];
    // Keep triangles whose depth falls outside the clip volume, so that more
    // pixels compare the outputs of a vertex function.
    [encoder setDepthClipMode:MTLDepthClipModeClamp];
    if (vertices != nil) {
        [encoder setVertexBuffer:vertices offset:0 atIndex:vertexBufferIndex];
    }
    for (NSUInteger i = 0; i < maxBuffers; ++i) {
        if (b.buffers[0][i] != nil) {
            [encoder setVertexBuffer:b.buffers[0][i] offset:0 atIndex:i];
        }
        if (b.buffers[1][i] != nil) {
            [encoder setFragmentBuffer:b.buffers[1][i] offset:0 atIndex:i];
        }
    }
    for (NSUInteger i = 0; i < maxTextures; ++i) {
        if (b.textures[0][i] != nil) {
            [encoder setVertexTexture:b.textures[0][i] atIndex:i];
        }
        if (b.textures[1][i] != nil) {
            [encoder setFragmentTexture:b.textures[1][i] atIndex:i];
        }
        if (b.samplers[0][i] != nil) {
            [encoder setVertexSamplerState:b.samplers[0][i] atIndex:i];
        }
        if (b.samplers[1][i] != nil) {
            [encoder setFragmentSamplerState:b.samplers[1][i] atIndex:i];
        }
    }
    [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:vertexCount];
    [encoder endEncoding];
    id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
    NSUInteger offset = 0;
    for (size_t t = 0; t < targets.size(); ++t) {
        if (textures[t] == nil) {
            continue;
        }
        const NSUInteger row = imageSize * targets[t].bytesPerPixel;
        [blit copyFromTexture:textures[t]
                         sourceSlice:0
                         sourceLevel:0
                        sourceOrigin:MTLOriginMake(0, 0, 0)
                          sourceSize:MTLSizeMake(imageSize, imageSize, 1)
                            toBuffer:readback
                   destinationOffset:offset
              destinationBytesPerRow:row
            destinationBytesPerImage:row * imageSize];
        offset += row * imageSize;
    }
    [blit endEncoding];
    [commands commit];
    [commands waitUntilCompleted];
    if (commands.status != MTLCommandBufferStatusCompleted) {
        note(outcome, "    draw: %s\n", commands.error.localizedDescription.UTF8String);
        return nil;
    }
    return [NSData dataWithBytes:readback.contents length:total];
}

// compare records the largest relative error of the pixels within the
// tolerance, counts the other pixels, and describes the first of them.
void compare(NSData* expected, NSData* actual, const std::vector<Target>& targets, Outcome& outcome)
{
    std::vector<double> errors(pixelCount, 0.0);
    const auto* e = static_cast<const uint8_t*>(expected.bytes);
    const auto* a = static_cast<const uint8_t*>(actual.bytes);
    NSUInteger base = 0;
    for (const Target& target : targets) {
        if (target.format == MTLPixelFormatInvalid) {
            continue;
        }
        const int words = target.bytesPerPixel / 4;
        for (int p = 0; p < pixelCount; ++p) {
            for (int w = 0; w < words; ++w) {
                const NSUInteger at = base + static_cast<NSUInteger>(p * words + w) * 4;
                uint32_t x = 0;
                uint32_t y = 0;
                std::memcpy(&x, e + at, 4);
                std::memcpy(&y, a + at, 4);
                double error = 0.0;
                if (target.isFloat) {
                    float fx = 0.0f;
                    float fy = 0.0f;
                    std::memcpy(&fx, &x, 4);
                    std::memcpy(&fy, &y, 4);
                    if (std::isnan(fx) && std::isnan(fy)) {
                        continue;
                    }
                    if (std::isnan(fx) != std::isnan(fy)) {
                        error = std::numeric_limits<double>::infinity();
                    }
                    else {
                        const double dx = static_cast<double>(fx);
                        error = std::abs(dx - static_cast<double>(fy)) / std::max(1.0, std::abs(dx));
                    }
                }
                else if (x != y) {
                    error = std::numeric_limits<double>::infinity();
                }
                errors[p] = std::max(errors[p], error);
            }
        }
        base += pixelCount * target.bytesPerPixel;
    }
    int first = -1;
    for (int p = 0; p < pixelCount; ++p) {
        if (errors[p] > tolerance) {
            outcome.mismatched++;
            first = first < 0 ? p : first;
        }
        else {
            outcome.maxError = std::max(outcome.maxError, errors[p]);
        }
    }
    if (first < 0 || outcome.message.find("pixel (") != std::string::npos) {
        return;
    }
    base = 0;
    for (size_t t = 0; t < targets.size(); ++t) {
        if (targets[t].format == MTLPixelFormatInvalid) {
            continue;
        }
        const int words = targets[t].bytesPerPixel / 4;
        note(outcome, "    pixel (%d, %d) target %zu:", first % imageSize, first / imageSize, t);
        for (int w = 0; w < words; ++w) {
            const NSUInteger at = base + static_cast<NSUInteger>(first * words + w) * 4;
            if (targets[t].isFloat) {
                float fx = 0.0f;
                float fy = 0.0f;
                std::memcpy(&fx, e + at, 4);
                std::memcpy(&fy, a + at, 4);
                note(outcome, " %.9g/%.9g", static_cast<double>(fx), static_cast<double>(fy));
            }
            else {
                uint32_t x = 0;
                uint32_t y = 0;
                std::memcpy(&x, e + at, 4);
                std::memcpy(&y, a + at, 4);
                note(outcome, " %u/%u", x, y);
            }
        }
        note(outcome, " (expected/actual)\n");
        base += pixelCount * targets[t].bytesPerPixel;
    }
}

bool vertexFormat(MTLDataType type, MTLVertexFormat& format, int& size)
{
    struct Entry {
        MTLDataType type;
        MTLVertexFormat format;
        int size;
    };
    constexpr Entry formats[] = {
        {MTLDataTypeFloat, MTLVertexFormatFloat, 4},
        {MTLDataTypeFloat2, MTLVertexFormatFloat2, 8},
        {MTLDataTypeFloat3, MTLVertexFormatFloat3, 12},
        {MTLDataTypeFloat4, MTLVertexFormatFloat4, 16},
        {MTLDataTypeInt, MTLVertexFormatInt, 4},
        {MTLDataTypeInt2, MTLVertexFormatInt2, 8},
        {MTLDataTypeInt3, MTLVertexFormatInt3, 12},
        {MTLDataTypeInt4, MTLVertexFormatInt4, 16},
        {MTLDataTypeUInt, MTLVertexFormatUInt, 4},
        {MTLDataTypeUInt2, MTLVertexFormatUInt2, 8},
        {MTLDataTypeUInt3, MTLVertexFormatUInt3, 12},
        {MTLDataTypeUInt4, MTLVertexFormatUInt4, 16},
    };
    for (const Entry& entry : formats) {
        if (entry.type == type) {
            format = entry.format;
            size = entry.size;
            return true;
        }
    }
    return false;
}

// verifyVertex draws random triangles with both vertex functions and a
// generated fragment function that writes their outputs.
void verifyVertex(
    id<MTLCommandQueue> queue,
    id<MTLFunction> reference,
    id<MTLFunction> candidate,
    const Interface& interface,
    Outcome& outcome)
{
    id<MTLDevice> device = queue.device;
    int targetCount = 0;
    NSString* source = generateCaptureSource(interface, targetCount);
    if (source == nil) {
        note(outcome, "    the outputs need more than %d render targets\n", maxTargets);
        outcome.failed = true;
        return;
    }
    id<MTLFunction> capture = compileFunction(device, source, @"generated_ps", outcome);
    if (capture == nil) {
        outcome.failed = true;
        return;
    }
    const std::vector<Target> targets(static_cast<size_t>(targetCount), Target{MTLPixelFormatRGBA32Float, 16, true});

    // Place the attributes of both functions in one buffer. An attribute that
    // one function declares and the other does not still gets data.
    std::array<MTLDataType, maxBuffers> types;
    types.fill(MTLDataTypeNone);
    for (id<MTLFunction> function in @[ reference, candidate ]) {
        for (MTLVertexAttribute* attribute in function.vertexAttributes) {
            const NSUInteger i = attribute.attributeIndex;
            if (i >= maxBuffers || (types[i] != MTLDataTypeNone && types[i] != attribute.attributeType)) {
                note(outcome, "    attribute %lu has a different type or is out of range\n", static_cast<unsigned long>(i));
                outcome.failed = true;
                return;
            }
            types[i] = attribute.attributeType;
        }
    }
    MTLVertexDescriptor* descriptor = [MTLVertexDescriptor vertexDescriptor];
    NSUInteger stride = 0;
    for (NSUInteger i = 0; i < maxBuffers; ++i) {
        MTLVertexFormat format = MTLVertexFormatInvalid;
        int size = 0;
        if (types[i] == MTLDataTypeNone) {
            continue;
        }
        if (!vertexFormat(types[i], format, size)) {
            note(outcome, "    attribute %lu has an unsupported type\n", static_cast<unsigned long>(i));
            outcome.failed = true;
            return;
        }
        descriptor.attributes[i].format = format;
        descriptor.attributes[i].offset = stride;
        descriptor.attributes[i].bufferIndex = vertexBufferIndex;
        stride += static_cast<NSUInteger>(size);
    }
    if (stride > 0) {
        descriptor.layouts[vertexBufferIndex].stride = stride;
    }

    MTLRenderPipelineReflection* reflection = nil;
    id<MTLRenderPipelineState> expectedState =
        makePipeline(device, reference, capture, descriptor, targets, &reflection, "reference", outcome);
    id<MTLRenderPipelineState> actualState =
        makePipeline(device, candidate, capture, descriptor, targets, nullptr, "converted", outcome);
    if (expectedState == nil || actualState == nil) {
        outcome.failed = true;
        return;
    }
    constexpr NSUInteger vertexCount = 3 * triangleCount;
    for (int seed = 0; seed < seedCount && !outcome.failed; ++seed) {
        Random r{static_cast<uint64_t>(seed) * 7919 + 1};
        NSMutableData* data = [NSMutableData dataWithLength:std::max<NSUInteger>(stride * vertexCount, 16)];
        auto* bytes = static_cast<uint8_t*>(data.mutableBytes);
        for (NSUInteger v = 0; v < vertexCount; ++v) {
            NSUInteger offset = v * stride;
            for (NSUInteger i = 0; i < maxBuffers; ++i) {
                MTLVertexFormat format = MTLVertexFormatInvalid;
                int size = 0;
                if (types[i] == MTLDataTypeNone || !vertexFormat(types[i], format, size)) {
                    continue;
                }
                const bool isFloat = types[i] >= MTLDataTypeFloat && types[i] <= MTLDataTypeFloat4;
                for (int c = 0; c < size / 4; ++c) {
                    const float f = signedRandom(r);
                    const uint32_t word = smallRandom(r);
                    if (isFloat) {
                        std::memcpy(bytes + offset, &f, 4);
                    }
                    else {
                        std::memcpy(bytes + offset, &word, 4);
                    }
                    offset += 4;
                }
            }
        }
        id<MTLBuffer> vertices = [device newBufferWithBytes:data.bytes length:data.length options:MTLResourceStorageModeShared];
        Bindings b;
        if (!addBindings(device, reflection.vertexBindings, 0, b, r, outcome) ||
            !addBindings(device, reflection.fragmentBindings, 1, b, r, outcome)) {
            outcome.failed = true;
            return;
        }
        NSData* expected = render(queue, expectedState, targets, b, vertices, vertexCount, outcome);
        NSData* actual = render(queue, actualState, targets, b, vertices, vertexCount, outcome);
        if (expected == nil || actual == nil) {
            outcome.failed = true;
            return;
        }
        // The first target holds the position, which a covered pixel never
        // leaves at the clear value.
        const auto* position = static_cast<const float*>(expected.bytes);
        for (int p = 0; p < pixelCount; ++p) {
            outcome.covered += position[4 * p] != 0.25f ? 1 : 0;
        }
        compare(expected, actual, targets, outcome);
    }
    if (outcome.covered == 0) {
        note(outcome, "    no triangle covered a pixel\n");
        outcome.failed = true;
    }
    if (outcome.mismatched > mismatchLimit * pixelCount * seedCount) {
        outcome.failed = true;
    }
}

// verifyFragment draws a full-screen triangle with both fragment functions
// and a generated vertex function.
void verifyFragment(
    id<MTLCommandQueue> queue,
    id<MTLFunction> reference,
    id<MTLFunction> candidate,
    const Interface& interface,
    Outcome& outcome)
{
    id<MTLDevice> device = queue.device;
    std::vector<Target> targets(maxTargets);
    size_t targetCount = 0;
    for (const Port& p : interface.colors) {
        const int index = std::atoi(p.semantic.c_str() + 6);
        targets[static_cast<size_t>(index)] = targetFor(p);
        targetCount = std::max(targetCount, static_cast<size_t>(index) + 1);
    }
    targets.resize(targetCount);
    for (int seed = 0; seed < seedCount && !outcome.failed; ++seed) {
        Random r{static_cast<uint64_t>(seed) * 7919 + 1};
        id<MTLFunction> vertex = compileFunction(device, generateVertexSource(interface, r), @"generated_vs", outcome);
        if (vertex == nil) {
            outcome.failed = true;
            return;
        }
        MTLRenderPipelineReflection* reflection = nil;
        id<MTLRenderPipelineState> expectedState =
            makePipeline(device, vertex, reference, nil, targets, &reflection, "reference", outcome);
        id<MTLRenderPipelineState> actualState =
            makePipeline(device, vertex, candidate, nil, targets, nullptr, "converted", outcome);
        if (expectedState == nil || actualState == nil) {
            outcome.failed = true;
            return;
        }
        Bindings b;
        if (!addBindings(device, reflection.vertexBindings, 0, b, r, outcome) ||
            !addBindings(device, reflection.fragmentBindings, 1, b, r, outcome)) {
            outcome.failed = true;
            return;
        }
        NSData* expected = render(queue, expectedState, targets, b, nil, 3, outcome);
        NSData* actual = render(queue, actualState, targets, b, nil, 3, outcome);
        if (expected == nil || actual == nil) {
            outcome.failed = true;
            return;
        }
        compare(expected, actual, targets, outcome);
    }
    if (outcome.mismatched > 0) {
        outcome.failed = true;
    }
}

} // namespace

int main(int argc, const char* argv[])
{
    @autoreleasepool {
        if (argc < 5) {
            std::fprintf(stderr, "usage: verify_metallib <reference-dir> <converted-dir> <msl-dir> <shader-name>...\n");
            return 2;
        }
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (device == nil) {
            std::fprintf(stderr, "no Metal device available\n");
            return 1;
        }
        std::printf("%s\n", device.name.UTF8String);
        id<MTLCommandQueue> queue = [device newCommandQueue];
        const std::string referenceDir = argv[1];
        const std::string convertedDir = argv[2];
        const std::string mslDir = argv[3];
        int failures = 0;
        for (int i = 4; i < argc; ++i) {
            const std::string name = argv[i];
            Outcome outcome;
            Interface interface;
            const bool ok = parseInterface(mslDir + "/" + name + ".metal", interface, outcome);
            id<MTLFunction> reference = ok ? loadFunction(device, referenceDir + "/" + name + ".metallib", outcome) : nil;
            id<MTLFunction> candidate = ok ? loadFunction(device, convertedDir + "/" + name + ".metallib", outcome) : nil;
            const MTLFunctionType stage = interface.vertex ? MTLFunctionTypeVertex : MTLFunctionTypeFragment;
            if (reference == nil || candidate == nil) {
                outcome.failed = true;
            }
            else if (reference.functionType != stage || candidate.functionType != stage) {
                note(outcome, "    the functions do not run in the stage of the MSL\n");
                outcome.failed = true;
            }
            else if (interface.vertex) {
                verifyVertex(queue, reference, candidate, interface, outcome);
            }
            else {
                verifyFragment(queue, reference, candidate, interface, outcome);
            }
            std::printf("%s %-44s max relative error %.3g", outcome.failed ? "FAIL" : "ok  ", name.c_str(), outcome.maxError);
            if (interface.vertex && outcome.covered > 0) {
                std::printf(", %d of %d pixels covered", outcome.covered, pixelCount * seedCount);
            }
            if (outcome.mismatched > 0) {
                std::printf(", %d pixels differ", outcome.mismatched);
            }
            std::printf("\n%s", outcome.message.c_str());
            failures += outcome.failed ? 1 : 0;
        }
        std::printf("%d of %d shaders failed\n", failures, argc - 4);
        return failures == 0 ? 0 : 1;
    }
}
