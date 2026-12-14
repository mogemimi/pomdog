// Copyright mogemimi. Distributed under the MIT license.

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace {

constexpr int imageSize = 64;
constexpr int pixelSize = 4;
constexpr size_t imageBytes = imageSize * imageSize * pixelSize;

using Pixels = std::array<uint8_t, imageBytes>;

struct Vertex {
    float position[3];
    float color[4];
};

id<MTLFunction> loadFunction(id<MTLDevice> device, const char* path, MTLFunctionType stage)
{
    NSError* error = nil;
    NSData* bytes = [NSData dataWithContentsOfFile:@(path) options:0 error:&error];
    if (bytes == nil) {
        std::fprintf(stderr, "%s: %s\n", path, error.localizedDescription.UTF8String);
        return nil;
    }
    dispatch_data_t data = dispatch_data_create(
        bytes.bytes, bytes.length, nullptr, DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    id<MTLLibrary> library = [device newLibraryWithData:data error:&error];
    if (library == nil) {
        std::fprintf(stderr, "%s: %s\n", path, error.localizedDescription.UTF8String);
        return nil;
    }
    if (library.functionNames.count != 1) {
        std::fprintf(stderr, "%s: expected one entry point\n", path);
        return nil;
    }
    id<MTLFunction> function = [library newFunctionWithName:library.functionNames.firstObject];
    if (function == nil || function.functionType != stage) {
        std::fprintf(stderr, "%s: unexpected shader stage\n", path);
        return nil;
    }
    return function;
}

bool render(id<MTLDevice> device, id<MTLFunction> vertex, id<MTLFunction> fragment, Pixels& pixels)
{
    MTLRenderPipelineDescriptor* pipeline = [MTLRenderPipelineDescriptor new];
    pipeline.vertexFunction = vertex;
    pipeline.fragmentFunction = fragment;
    pipeline.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
    pipeline.vertexDescriptor = [MTLVertexDescriptor vertexDescriptor];
    pipeline.vertexDescriptor.attributes[0].format = MTLVertexFormatFloat3;
    pipeline.vertexDescriptor.attributes[0].offset = offsetof(Vertex, position);
    pipeline.vertexDescriptor.attributes[1].format = MTLVertexFormatFloat4;
    pipeline.vertexDescriptor.attributes[1].offset = offsetof(Vertex, color);
    pipeline.vertexDescriptor.layouts[0].stride = sizeof(Vertex);

    NSError* error = nil;
    id<MTLRenderPipelineState> state = [device newRenderPipelineStateWithDescriptor:pipeline error:&error];
    if (state == nil) {
        std::fprintf(stderr, "pipeline: %s\n", error.localizedDescription.UTF8String);
        return false;
    }

    MTLTextureDescriptor* color = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                     width:imageSize
                                    height:imageSize
                                 mipmapped:NO];
    color.usage = MTLTextureUsageRenderTarget;
    color.storageMode = MTLStorageModeShared;
    id<MTLTexture> target = [device newTextureWithDescriptor:color];
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLCommandBuffer> commands = [queue commandBuffer];
    if (target == nil || commands == nil) {
        std::fprintf(stderr, "failed to allocate render target or command buffer\n");
        return false;
    }

    MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = target;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;

    const Vertex vertices[] = {
        {{0, 0.5f, 0}, {1, 0, 0, 1}},
        {{0.5f, -0.5f, 0}, {0, 1, 0, 1}},
        {{-0.5f, -0.5f, 0}, {0, 0, 1, 1}},
    };
    id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
    [encoder setRenderPipelineState:state];
    [encoder setVertexBytes:vertices length:sizeof(vertices) atIndex:0];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [encoder endEncoding];
    [commands commit];
    [commands waitUntilCompleted];
    if (commands.status != MTLCommandBufferStatusCompleted) {
        std::fprintf(stderr, "draw: %s\n", commands.error.localizedDescription.UTF8String);
        return false;
    }
    [target getBytes:pixels.data()
         bytesPerRow:imageSize * pixelSize
          fromRegion:MTLRegionMake2D(0, 0, imageSize, imageSize)
         mipmapLevel:0];
    return true;
}

} // namespace

int main(int argc, const char* argv[])
{
    @autoreleasepool {
        if (argc != 5) {
            std::fprintf(stderr, "usage: verify_triangle <reference-vs> <reference-ps> <generated-vs> <generated-ps>\n");
            return 2;
        }
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (device == nil) {
            std::fprintf(stderr, "no Metal device available\n");
            return 1;
        }
        id<MTLFunction> referenceVS = loadFunction(device, argv[1], MTLFunctionTypeVertex);
        id<MTLFunction> referencePS = loadFunction(device, argv[2], MTLFunctionTypeFragment);
        id<MTLFunction> generatedVS = loadFunction(device, argv[3], MTLFunctionTypeVertex);
        id<MTLFunction> generatedPS = loadFunction(device, argv[4], MTLFunctionTypeFragment);
        if (referenceVS == nil || referencePS == nil || generatedVS == nil || generatedPS == nil) {
            return 1;
        }

        Pixels reference = {};
        Pixels generated = {};
        if (!render(device, referenceVS, referencePS, reference) ||
            !render(device, generatedVS, generatedPS, generated)) {
            return 1;
        }
        constexpr size_t center = (imageSize / 2 * imageSize + imageSize / 2) * pixelSize;
        if (reference[center] == 0 || reference[center + 1] == 0 || reference[center + 2] == 0) {
            std::fprintf(stderr, "the reference did not draw the expected triangle\n");
            return 1;
        }
        if (reference != generated) {
            for (size_t i = 0; i < imageBytes; ++i) {
                if (reference[i] != generated[i]) {
                    std::fprintf(
                        stderr,
                        "pixel (%zu, %zu) channel %zu: expected %u, got %u\n",
                        i / pixelSize % imageSize,
                        i / pixelSize / imageSize,
                        i % pixelSize,
                        reference[i],
                        generated[i]);
                    break;
                }
            }
            return 1;
        }
        std::printf("%s: all %d pixels match the reference\n", device.name.UTF8String, imageSize * imageSize);
    }
    return 0;
}
