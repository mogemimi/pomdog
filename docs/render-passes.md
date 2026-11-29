# Render Passes

This document describes render passes in Pomdog for developers who work on its
graphics backends. It compares Pomdog's API and backend behavior with graphics
APIs such as Direct3D 12, Vulkan, Metal, and WebGPU, and records the decisions
and constraints that are hard to read from the code.

Use `gpu::RenderPass` to describe the attachments for a sequence of draws and
how their contents start and end. Its shape follows the render pass model that
Direct3D 12, Metal, Vulkan dynamic rendering, and WebGPU share, rather than any
one of them.

- `colorAttachments` start at slot zero and end at the first null texture.
  Slot zero needs a texture. Debug builds assert when a later slot still holds
  a texture.
- `GraphicsDevice::getBackBuffer()` returns the back buffer, which is the only
  color attachment of its pass. `getBackBufferDepthStencil()` returns its
  depth-stencil buffer, which goes only with it.
- `depthStencilAttachment` is `std::nullopt` for a pass without depth and
  stencil.
- Offscreen color and depth-stencil attachments must have the same physical
  size.
- `viewport` and `scissorRect` cover the entire attachment when omitted.
- A viewport with zero width or height, in the pass or from `setViewport()`,
  draws nothing. Vulkan rejects such a viewport, so the backends skip draws
  while it is set.
- A scissor rectangle, in the pass or from `setScissorRect()`, must lie inside
  the attachment. Metal and WebGPU reject one outside it, so debug builds assert
  on every backend. An empty scissor rectangle discards every fragment.

## Why passes have load and store operations

Pomdog games run in web browsers, including mobile browsers, where power use
matters, and a WebGPU backend is planned. Load and store operations let a pass
skip memory traffic that it does not need, which helps most on the tile-based
GPUs of phones and Apple silicon.

## Load and store operations

Each color attachment, and each aspect of the depth-stencil attachment, has its
own `AttachmentLoadOp` and `AttachmentStoreOp`. Operations left out of a
designated initializer clear every attachment, store color, and discard depth
and stencil.

`Clear` writes the attachment's clear value. It fills the whole attachment,
independently of the viewport and scissor rectangle. The depth clear value must
lie in [0, 1], which Vulkan and WebGPU require, so debug builds assert on every
backend. `Discard` permits an optimization, such as skipping a load into tile
memory. Its effect on physical memory varies by backend, so write every pixel
before using a discarded attachment again.

To draw an overlay on the back buffer, set `loadOp` to `Load` in the later pass.
If the overlay tests against the depth of an earlier pass, store the depth there
and load it in the overlay. Use an offscreen target to carry color contents
across frames.

The following pass clears the back buffer and its depth and stencil:

```cpp
commandList.beginRenderPass({
    .colorAttachments = {gpu::ColorAttachment{
        .texture = graphicsDevice->getBackBuffer(),
        .loadOp = gpu::AttachmentLoadOp::Clear,
        .storeOp = gpu::AttachmentStoreOp::Store,
        .clearValue = Color::createCornflowerBlue().toVector4(),
    }},
    .depthStencilAttachment = gpu::DepthStencilAttachment{
        .texture = graphicsDevice->getBackBufferDepthStencil(),
        .depthLoadOp = gpu::AttachmentLoadOp::Clear,
        .depthStoreOp = gpu::AttachmentStoreOp::Discard,
        .depthClearValue = 1.0f,
        .stencilLoadOp = gpu::AttachmentLoadOp::Clear,
        .stencilStoreOp = gpu::AttachmentStoreOp::Discard,
        .stencilClearValue = 0,
    },
});
```

A full-screen effect that overwrites its output needs neither the previous
contents nor a depth-stencil attachment:

```cpp
commandList.beginRenderPass({
    .colorAttachments = {gpu::ColorAttachment{
        .texture = output,
        .loadOp = gpu::AttachmentLoadOp::Discard,
        .storeOp = gpu::AttachmentStoreOp::Store,
    }},
});
// Draw the effect across the entire output.
commandList.endRenderPass();
```

## The back buffer

The back buffer is an object, as in WebGPU, Metal, and Direct3D 12. Unlike
`getCurrentTexture()` in WebGPU, `getBackBuffer()` returns the same object
every frame, and a backend resolves it to the current drawable, swap chain
image, or default framebuffer when a pass begins. Command lists can be recorded
before the frame's image exists, and code can keep the object. It follows the
back buffer size and cannot be sampled or read back.

Pomdog keeps the back buffer's depth-stencil buffer, which follows window
resizes. Direct3D 12, Vulkan, and WebGPU leave that buffer to the application.
`getBackBufferDepthStencil()` returns null when the presentation parameters
have no depth-stencil format. Backends cannot mix the back buffer with offscreen
attachments, because OpenGL cannot attach the default framebuffer's storage to a
framebuffer object.

## Pipeline compatibility

A pipeline draws only in passes whose attachments match its
`renderTargetViewFormats` and `depthStencilViewFormat` in count and format. The
back buffer's depth-stencil buffer has the `depthStencilFormat` of the
presentation parameters. The effect pass above therefore needs a pipeline with
`PixelFormat::Invalid` as its depth-stencil format.

Metal and Vulkan reject a mismatch. Direct3D 11 and OpenGL accept it, so debug
builds assert on every backend when a pipeline does not match the current pass.

## State in a pass

Set the pipeline, vertex and index buffers, constant buffers, textures,
samplers, blend factor, viewport, and scissor rectangle between
`beginRenderPass()` and `endRenderPass()`, as Metal and WebGPU require. Debug
builds assert on a draw or state command outside a pass.

Write each pass as if it starts without a pipeline or bound resources, and set
that state in every pass that draws, even when an earlier pass used the same
state. Metal and WebGPU encode each pass separately, so their bindings end with
the pass. Direct3D 11, OpenGL, and Vulkan keep bindings across passes, but
portable code must not rely on that. The viewport and scissor rectangle start
as those of the `RenderPass` on every backend.

## Frames

Submit the command lists of a frame with one `executeCommandLists()` call, then
call `present()`. Metal commits its command buffer and presents the drawable
inside `executeCommandLists()`, and its limit on frames in flight counts one
submission per frame. Several submissions per frame are not supported; Pomdog
may support them when they enable an optimization.

## Backend behavior

- Direct3D 11 implements `Discard` with `DiscardView`. It discards a packed
  depth-stencil view at the start only when neither aspect loads its previous
  contents, and at the end only when neither aspect stores its result.
- Metal maps the operations to the load and store actions of the render pass
  descriptor. Apple GPUs render in tile memory: `Load` copies an attachment
  into it and `Store` copies the result back, so `Clear` and `Discard` save
  memory bandwidth there.
- On Metal, the back buffer is the view's current drawable, and the back
  buffer's depth-stencil buffer is the view's depth-stencil texture. Metal
  rejects a pipeline that does not match the pass only while API validation is
  enabled, and debug builds check the formats when the pass sets the pipeline
  instead of at each draw.
- OpenGL and WebGL implement `Discard` with framebuffer invalidation when
  available. OpenGL 4.1 on macOS lacks it and keeps the contents. The default
  framebuffer keeps its depth and stencil storage, so a back buffer pass
  without a depth-stencil attachment disables the depth and stencil tests.
- Vulkan caches render pass descriptions and offscreen framebuffers on the
  command list. Framebuffers keep their attachments alive and can be reused
  across load and store variants and through an intervening back-buffer
  submission. The swap chain owns its framebuffers and replaces them on
  recreation.
- Vulkan moves an offscreen depth-stencil buffer to the attachment layout when
  it is created. Swap chain images and the swap chain's depth-stencil buffer
  start in an undefined layout, so `Load` clears them until a pass writes
  them.
- On Vulkan, the back-buffer submission waits for image acquisition, and the
  semaphore used by presentation belongs to the acquired image.

## Limits and direction

Pomdog adds a feature when a game or example needs it.

- Every pass needs a color attachment. Depth-only passes, such as those that
  render shadow maps, are not supported yet.
- Pomdog does not plan to support MSAA, so attachments have no sample count or
  resolve target. Current games usually anti-alias with post-processing, such
  as FXAA and TAA, or with upscalers, such as TAAU, DLSS, and FSR.
- An attachment is always mip level zero of a 2D render target, and a pass has
  at most eight color attachments. Rendering to other mip levels or array
  slices, and more color attachments, are not supported yet.
- The Vulkan backend creates render pass objects and caches framebuffers,
  although the `RenderPass` API does not need them. The backend should move to
  dynamic rendering, which is core in Vulkan 1.3 and an extension on Vulkan 1.1
  and 1.2. It targets Vulkan 1.1 or later, and may raise the minimum to 1.3 once
  enough devices support it. The Vulkan backend runs only on Windows for now,
  where Direct3D 11 is the stable choice. Vulkan support on Linux and macOS
  comes later.
- A WebGPU backend is planned. Debug builds already assert on what WebGPU
  rejects, such as draws and state commands outside a pass, a scissor rectangle
  outside the attachment, and a depth clear value outside [0, 1], so that such
  mistakes surface before the backend exists.

## Verification

Pomdog has example programs in `examples/`. Two of them show several render
pass behaviors: `feature_showcase`, which collects test scenes for engine
features, and `pong`, a small game.

> **Note:** The examples change over time, so the scenes and passes described
> here may differ from the current code.

In `feature_showcase`, open **MultiRenderTarget Test**. It clears four
half-size color targets with a one-pixel viewport and scissor in a depth-free
pass, then loads the four backgrounds while drawing with depth. Check that the
backgrounds fill all four views before and after resizing the window. On Vulkan,
run this example with the validation layer enabled. In an API trace, check that
steady-state frames reuse their `VkRenderPass` and `VkFramebuffer` objects.
Resizing should create framebuffers for the new attachments.

**ImageEffects Test** and **pong** draw intermediate passes with `Discard` and
then the back buffer with `Load`. Check that the effects cover the whole window.
