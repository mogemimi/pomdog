add_library(pomdog_gpu STATIC)
add_library(pomdog::gpu ALIAS pomdog_gpu)

target_link_libraries(pomdog_gpu
    PUBLIC
        pomdog_math
    PRIVATE
        pomdog_build_settings
        $<$<AND:$<PLATFORM_ID:Windows>,$<BOOL:${POMDOG_USE_DIRECT3D11}>>:
            dxgi.lib
            d3d11.lib
        >
        $<$<AND:$<PLATFORM_ID:Windows>,$<BOOL:${POMDOG_USE_GL4}>>:
            opengl32.lib
        >
        $<$<AND:$<PLATFORM_ID:Linux>,$<BOOL:${POMDOG_USE_GL4}>>:
            GL
        >
        $<$<AND:$<PLATFORM_ID:Windows,Linux>,$<BOOL:${POMDOG_USE_GL4}>>:
            glew_static
        >
        $<$<BOOL:${POMDOG_USE_VULKAN}>:
            Vulkan::Vulkan
        >
)

source_group(gpu                    REGULAR_EXPRESSION "pomdog/gpu/*")
source_group(gpu/backends           REGULAR_EXPRESSION "pomdog/gpu/backends/*")
source_group(gpu/dxgi               REGULAR_EXPRESSION "pomdog/gpu/dxgi/*")
source_group(gpu/direct3d11         REGULAR_EXPRESSION "pomdog/gpu/direct3d11/*")
source_group(gpu/gl4                REGULAR_EXPRESSION "pomdog/gpu/gl4/*")
source_group(gpu/metal              REGULAR_EXPRESSION "pomdog/gpu/metal/*")
source_group(gpu/vulkan             REGULAR_EXPRESSION "pomdog/gpu/vulkan/*")

target_sources(pomdog_gpu PRIVATE
    # NOTE: graphics
    ${POMDOG_SRC_DIR}/gpu/blend_desc.cpp
    ${POMDOG_SRC_DIR}/gpu/blend_desc.h
    ${POMDOG_SRC_DIR}/gpu/blend_factor.h
    ${POMDOG_SRC_DIR}/gpu/blend_operation.h
    ${POMDOG_SRC_DIR}/gpu/buffer_bind_flags.h
    ${POMDOG_SRC_DIR}/gpu/buffer_desc.h
    ${POMDOG_SRC_DIR}/gpu/buffer_usage.h
    ${POMDOG_SRC_DIR}/gpu/buffer_view.h
    ${POMDOG_SRC_DIR}/gpu/buffer.cpp
    ${POMDOG_SRC_DIR}/gpu/buffer.h
    ${POMDOG_SRC_DIR}/gpu/command_list.cpp
    ${POMDOG_SRC_DIR}/gpu/command_list.h
    ${POMDOG_SRC_DIR}/gpu/command_queue.cpp
    ${POMDOG_SRC_DIR}/gpu/command_queue.h
    ${POMDOG_SRC_DIR}/gpu/comparison_function.h
    ${POMDOG_SRC_DIR}/gpu/constant_buffer.cpp
    ${POMDOG_SRC_DIR}/gpu/constant_buffer.h
    ${POMDOG_SRC_DIR}/gpu/cull_mode.h
    ${POMDOG_SRC_DIR}/gpu/depth_stencil_buffer.cpp
    ${POMDOG_SRC_DIR}/gpu/depth_stencil_buffer.h
    ${POMDOG_SRC_DIR}/gpu/depth_stencil_desc.cpp
    ${POMDOG_SRC_DIR}/gpu/depth_stencil_desc.h
    ${POMDOG_SRC_DIR}/gpu/depth_stencil_operation.h
    ${POMDOG_SRC_DIR}/gpu/fill_mode.h
    ${POMDOG_SRC_DIR}/gpu/graphics_backend.h
    ${POMDOG_SRC_DIR}/gpu/graphics_device.cpp
    ${POMDOG_SRC_DIR}/gpu/graphics_device.h
    ${POMDOG_SRC_DIR}/gpu/graphics_device_info.h
    ${POMDOG_SRC_DIR}/gpu/index_buffer.cpp
    ${POMDOG_SRC_DIR}/gpu/index_buffer.h
    ${POMDOG_SRC_DIR}/gpu/index_format.h
    ${POMDOG_SRC_DIR}/gpu/input_classification.h
    ${POMDOG_SRC_DIR}/gpu/input_element_format.h
    ${POMDOG_SRC_DIR}/gpu/input_element.h
    ${POMDOG_SRC_DIR}/gpu/input_layout_desc.h
    ${POMDOG_SRC_DIR}/gpu/input_layout_builder.cpp
    ${POMDOG_SRC_DIR}/gpu/input_layout_builder.h
    ${POMDOG_SRC_DIR}/gpu/memory_usage.h
    ${POMDOG_SRC_DIR}/gpu/pipeline_desc.h
    ${POMDOG_SRC_DIR}/gpu/pipeline_state.cpp
    ${POMDOG_SRC_DIR}/gpu/pipeline_state.h
    ${POMDOG_SRC_DIR}/gpu/pixel_format.h
    ${POMDOG_SRC_DIR}/gpu/presentation_parameters.h
    ${POMDOG_SRC_DIR}/gpu/present_mode.h
    ${POMDOG_SRC_DIR}/gpu/primitive_topology.h
    ${POMDOG_SRC_DIR}/gpu/rasterizer_desc.cpp
    ${POMDOG_SRC_DIR}/gpu/rasterizer_desc.h
    ${POMDOG_SRC_DIR}/gpu/render_pass.h
    ${POMDOG_SRC_DIR}/gpu/render_target_blend_desc.cpp
    ${POMDOG_SRC_DIR}/gpu/render_target_blend_desc.h
    ${POMDOG_SRC_DIR}/gpu/render_target2d.cpp
    ${POMDOG_SRC_DIR}/gpu/render_target2d.h
    ${POMDOG_SRC_DIR}/gpu/sampler_desc.cpp
    ${POMDOG_SRC_DIR}/gpu/sampler_desc.h
    ${POMDOG_SRC_DIR}/gpu/sampler_state.cpp
    ${POMDOG_SRC_DIR}/gpu/sampler_state.h
    ${POMDOG_SRC_DIR}/gpu/shader_pipeline_stage.h
    ${POMDOG_SRC_DIR}/gpu/shader.cpp
    ${POMDOG_SRC_DIR}/gpu/shader.h
    ${POMDOG_SRC_DIR}/gpu/stencil_operation.h
    ${POMDOG_SRC_DIR}/gpu/texture_address_mode.h
    ${POMDOG_SRC_DIR}/gpu/texture_desc.h
    ${POMDOG_SRC_DIR}/gpu/texture_filter.h
    ${POMDOG_SRC_DIR}/gpu/texture_usage.h
    ${POMDOG_SRC_DIR}/gpu/texture.cpp
    ${POMDOG_SRC_DIR}/gpu/texture.h
    ${POMDOG_SRC_DIR}/gpu/texture2d.cpp
    ${POMDOG_SRC_DIR}/gpu/texture2d.h
    ${POMDOG_SRC_DIR}/gpu/vertex_buffer.cpp
    ${POMDOG_SRC_DIR}/gpu/vertex_buffer.h
    ${POMDOG_SRC_DIR}/gpu/viewport.cpp
    ${POMDOG_SRC_DIR}/gpu/viewport.h

    # NOTE: gpu/backends
    ${POMDOG_SRC_DIR}/gpu/backends/attachment_formats.cpp
    ${POMDOG_SRC_DIR}/gpu/backends/attachment_formats.h
    ${POMDOG_SRC_DIR}/gpu/backends/back_buffer.cpp
    ${POMDOG_SRC_DIR}/gpu/backends/back_buffer.h
    ${POMDOG_SRC_DIR}/gpu/backends/buffer_helper.cpp
    ${POMDOG_SRC_DIR}/gpu/backends/buffer_helper.h
    ${POMDOG_SRC_DIR}/gpu/backends/command_list_immediate.cpp
    ${POMDOG_SRC_DIR}/gpu/backends/command_list_immediate.h
    ${POMDOG_SRC_DIR}/gpu/backends/command_queue_immediate.cpp
    ${POMDOG_SRC_DIR}/gpu/backends/command_queue_immediate.h
    ${POMDOG_SRC_DIR}/gpu/backends/graphics_capabilities.h
    ${POMDOG_SRC_DIR}/gpu/backends/graphics_context.cpp
    ${POMDOG_SRC_DIR}/gpu/backends/graphics_context.h
    ${POMDOG_SRC_DIR}/gpu/backends/render_pass_helper.cpp
    ${POMDOG_SRC_DIR}/gpu/backends/render_pass_helper.h
    ${POMDOG_SRC_DIR}/gpu/backends/shader_compile_options.h
    ${POMDOG_SRC_DIR}/gpu/backends/surface_format_helper.cpp
    ${POMDOG_SRC_DIR}/gpu/backends/surface_format_helper.h
    ${POMDOG_SRC_DIR}/gpu/backends/texture_helper.cpp
    ${POMDOG_SRC_DIR}/gpu/backends/texture_helper.h

    $<$<AND:$<PLATFORM_ID:Windows,Linux,Darwin,Emscripten>,$<BOOL:${POMDOG_USE_GL4}>>:
        # NOTE: gpu/gl4
        ${POMDOG_SRC_DIR}/gpu/gl4/blend_state_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/blend_state_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/buffer_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/buffer_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/depth_stencil_buffer_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/depth_stencil_buffer_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/depth_stencil_state_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/depth_stencil_state_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/effect_reflection_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/effect_reflection_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/error_checker.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/error_checker.h
        ${POMDOG_SRC_DIR}/gpu/gl4/format_helper.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/format_helper.h
        ${POMDOG_SRC_DIR}/gpu/gl4/graphics_context_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/graphics_context_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/graphics_device_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/graphics_device_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/input_layout_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/input_layout_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/opengl_context.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/opengl_context.h
        ${POMDOG_SRC_DIR}/gpu/gl4/opengl_prerequisites.h
        ${POMDOG_SRC_DIR}/gpu/gl4/pipeline_state_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/pipeline_state_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/rasterizer_state_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/rasterizer_state_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/render_target2d_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/render_target2d_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/sampler_state_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/sampler_state_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/shader_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/shader_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/texture2d_gl4.cpp
        ${POMDOG_SRC_DIR}/gpu/gl4/texture2d_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/typesafe_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/typesafe_helper_gl4.h
        ${POMDOG_SRC_DIR}/gpu/gl4/vertex_buffer_binding_gl4.h
    >

    $<$<PLATFORM_ID:Windows>:
        # NOTE: gpu/dxgi
        ${POMDOG_SRC_DIR}/gpu/dxgi/dxgi_format_helper.cpp
        ${POMDOG_SRC_DIR}/gpu/dxgi/dxgi_format_helper.h
    >

    $<$<PLATFORM_ID:Windows>:
        # NOTE: gpu/direct3d11
        ${POMDOG_SRC_DIR}/gpu/direct3d11/buffer_direct3d11.cpp
        ${POMDOG_SRC_DIR}/gpu/direct3d11/buffer_direct3d11.h
        ${POMDOG_SRC_DIR}/gpu/direct3d11/depth_stencil_buffer_direct3d11.cpp
        ${POMDOG_SRC_DIR}/gpu/direct3d11/depth_stencil_buffer_direct3d11.h
        ${POMDOG_SRC_DIR}/gpu/direct3d11/format_helper.cpp
        ${POMDOG_SRC_DIR}/gpu/direct3d11/format_helper.h
        ${POMDOG_SRC_DIR}/gpu/direct3d11/graphics_context_direct3d11.cpp
        ${POMDOG_SRC_DIR}/gpu/direct3d11/graphics_context_direct3d11.h
        ${POMDOG_SRC_DIR}/gpu/direct3d11/graphics_device_direct3d11.cpp
        ${POMDOG_SRC_DIR}/gpu/direct3d11/graphics_device_direct3d11.h
        ${POMDOG_SRC_DIR}/gpu/direct3d11/pipeline_state_direct3d11.cpp
        ${POMDOG_SRC_DIR}/gpu/direct3d11/pipeline_state_direct3d11.h
        ${POMDOG_SRC_DIR}/gpu/direct3d11/prerequisites_direct3d11.h
        ${POMDOG_SRC_DIR}/gpu/direct3d11/render_target2d_direct3d11.cpp
        ${POMDOG_SRC_DIR}/gpu/direct3d11/render_target2d_direct3d11.h
        ${POMDOG_SRC_DIR}/gpu/direct3d11/sampler_state_direct3d11.cpp
        ${POMDOG_SRC_DIR}/gpu/direct3d11/sampler_state_direct3d11.h
        ${POMDOG_SRC_DIR}/gpu/direct3d11/shader_direct3d11.cpp
        ${POMDOG_SRC_DIR}/gpu/direct3d11/shader_direct3d11.h
        ${POMDOG_SRC_DIR}/gpu/direct3d11/texture2d_direct3d11.cpp
        ${POMDOG_SRC_DIR}/gpu/direct3d11/texture2d_direct3d11.h
    >

    $<$<PLATFORM_ID:Darwin>:
        # NOTE: gpu/metal
        ${POMDOG_SRC_DIR}/gpu/metal/buffer_metal.h
        ${POMDOG_SRC_DIR}/gpu/metal/buffer_metal.mm
        ${POMDOG_SRC_DIR}/gpu/metal/constants_metal.h
        ${POMDOG_SRC_DIR}/gpu/metal/depth_stencil_buffer_metal.h
        ${POMDOG_SRC_DIR}/gpu/metal/depth_stencil_buffer_metal.mm
        ${POMDOG_SRC_DIR}/gpu/metal/frame_counter.cpp
        ${POMDOG_SRC_DIR}/gpu/metal/frame_counter.h
        ${POMDOG_SRC_DIR}/gpu/metal/graphics_context_metal.h
        ${POMDOG_SRC_DIR}/gpu/metal/graphics_context_metal.mm
        ${POMDOG_SRC_DIR}/gpu/metal/graphics_device_metal.h
        ${POMDOG_SRC_DIR}/gpu/metal/graphics_device_metal.mm
        ${POMDOG_SRC_DIR}/gpu/metal/metal_format_helper.h
        ${POMDOG_SRC_DIR}/gpu/metal/metal_format_helper.mm
        ${POMDOG_SRC_DIR}/gpu/metal/pipeline_state_metal.h
        ${POMDOG_SRC_DIR}/gpu/metal/pipeline_state_metal.mm
        ${POMDOG_SRC_DIR}/gpu/metal/render_target2d_metal.h
        ${POMDOG_SRC_DIR}/gpu/metal/render_target2d_metal.mm
        ${POMDOG_SRC_DIR}/gpu/metal/sampler_state_metal.h
        ${POMDOG_SRC_DIR}/gpu/metal/sampler_state_metal.mm
        ${POMDOG_SRC_DIR}/gpu/metal/shader_metal.h
        ${POMDOG_SRC_DIR}/gpu/metal/shader_metal.mm
        ${POMDOG_SRC_DIR}/gpu/metal/texture2d_metal.h
        ${POMDOG_SRC_DIR}/gpu/metal/texture2d_metal.mm
    >

    $<$<BOOL:${POMDOG_USE_VULKAN}>:
        # NOTE: gpu/vulkan
        ${POMDOG_SRC_DIR}/gpu/vulkan/buffer_vulkan.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/buffer_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/command_list_vulkan.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/command_list_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/command_queue_vulkan.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/command_queue_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/depth_stencil_buffer_vulkan.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/depth_stencil_buffer_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/format_helper.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/format_helper.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/graphics_device_vulkan.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/graphics_device_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/pipeline_state_vulkan.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/pipeline_state_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/prerequisites_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/render_pass_vulkan.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/render_pass_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/render_target2d_vulkan.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/render_target2d_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/sampler_state_vulkan.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/sampler_state_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/shader_vulkan.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/shader_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/swap_chain_vulkan.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/swap_chain_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/texture2d_vulkan.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/texture2d_vulkan.h
        ${POMDOG_SRC_DIR}/gpu/vulkan/vulkan_format_helper.cpp
        ${POMDOG_SRC_DIR}/gpu/vulkan/vulkan_format_helper.h
    >
)

target_link_options(pomdog_gpu INTERFACE
    $<$<AND:$<PLATFORM_ID:Darwin>,$<BOOL:${POMDOG_USE_METAL}>>:
        "SHELL:-framework Metal"
        "SHELL:-framework MetalKit"
        "SHELL:-framework Foundation"
    >
    $<$<AND:$<PLATFORM_ID:Darwin>,$<BOOL:${POMDOG_USE_GL4}>>:
        "SHELL:-framework OpenGL"
    >
    $<$<PLATFORM_ID:Emscripten>:
        "SHELL:-s MIN_WEBGL_VERSION=2"
        "SHELL:-s MAX_WEBGL_VERSION=2"
        "SHELL:-s FULL_ES3=1"
    >
)

target_compile_definitions(pomdog_gpu PRIVATE
    $<$<AND:$<PLATFORM_ID:Darwin>,$<BOOL:${POMDOG_USE_GL4}>>:
        GL_SILENCE_DEPRECATION # For silencing OpenGL warnings on macOS >= 10.14.
    >
)
