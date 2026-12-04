cmake_minimum_required(VERSION 3.31)
project(feature_showcase CXX)

# NOTE: Remove /RTC1 option from default compiler options for Visual Studio
STRING(REGEX REPLACE "/RTC(su|[1su])" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")

set(PRODUCT_NAME feature_showcase)
set(CMAKE_CONFIGURATION_TYPES Debug Release)

cmake_path(SET APP_DIR           NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}")
cmake_path(SET POMDOG_DIR        NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../..")
cmake_path(SET BUILD_CONTENT_DIR NORMALIZE "${POMDOG_DIR}/build/${PRODUCT_NAME}/content")
cmake_path(SET BUILD_WORK_DIR    NORMALIZE "${POMDOG_DIR}/build/${PRODUCT_NAME}/work")
cmake_path(SET SHIPPING_DIR      NORMALIZE "${POMDOG_DIR}/build/${PRODUCT_NAME}/shipping")

if(PROJECT_IS_TOP_LEVEL)
    add_subdirectory(${POMDOG_DIR}/cmake/pomdog ${CMAKE_CURRENT_BINARY_DIR}/pomdog_build)
    add_subdirectory(${POMDOG_DIR}/cmake/pomdog_app_settings ${CMAKE_CURRENT_BINARY_DIR}/pomdog_app_settings_build)
endif()
if(NOT TARGET pomdog::base OR NOT TARGET pomdog_app_settings)
    message(FATAL_ERROR "The parent project must add cmake/pomdog and cmake/pomdog_app_settings before this application.")
endif()

source_group(source                             REGULAR_EXPRESSION "source/*")
source_group(source/animation_graph_test        REGULAR_EXPRESSION "source/animation_graph_test/*")
source_group(source/audio_clip_test             REGULAR_EXPRESSION "source/audio_clip_test/*")
source_group(source/basic_effect_test           REGULAR_EXPRESSION "source/basic_effect_test/*")
source_group(source/beam2d_test                 REGULAR_EXPRESSION "source/beam2d_test/*")
source_group(source/billboard_batch_test        REGULAR_EXPRESSION "source/billboard_batch_test/*")
source_group(source/bug_issue_49_test           REGULAR_EXPRESSION "source/bug_issue_49_test/*")
source_group(source/clear_color_test            REGULAR_EXPRESSION "source/clear_color_test/*")
source_group(source/devgui_overlay              REGULAR_EXPRESSION "source/devgui_overlay/*")
source_group(source/devgui_test                 REGULAR_EXPRESSION "source/devgui_test/*")
source_group(source/display_settings_test       REGULAR_EXPRESSION "source/display_settings_test/*")
source_group(source/distance_field_font_test    REGULAR_EXPRESSION "source/distance_field_font_test/*")
source_group(source/emoji_font_test             REGULAR_EXPRESSION "source/emoji_font_test/*")
source_group(source/gamepad_test                REGULAR_EXPRESSION "source/gamepad_test/*")
source_group(source/hardware_instancing_test    REGULAR_EXPRESSION "source/hardware_instancing_test/*")
source_group(source/http_client_test            REGULAR_EXPRESSION "source/http_client_test/*")
source_group(source/image_effects_test          REGULAR_EXPRESSION "source/image_effects_test/*")
source_group(source/line_batch_test             REGULAR_EXPRESSION "source/line_batch_test/*")
source_group(source/mesh3d_test                 REGULAR_EXPRESSION "source/mesh3d_test/*")
source_group(source/multi_render_target_test    REGULAR_EXPRESSION "source/multi_render_target_test/*")
source_group(source/particle_clip_loader_test   REGULAR_EXPRESSION "source/particle_clip_loader_test/*")
source_group(source/particle3d_test             REGULAR_EXPRESSION "source/particle3d_test/*")
source_group(source/polyline_drawing_test       REGULAR_EXPRESSION "source/polyline_drawing_test/*")
source_group(source/primitive_batch_test        REGULAR_EXPRESSION "source/primitive_batch_test/*")
source_group(source/skeletal2d_test             REGULAR_EXPRESSION "source/skeletal2d_test/*")
source_group(source/skinning2d_test             REGULAR_EXPRESSION "source/skinning2d_test/*")
source_group(source/sprite_batch_test           REGULAR_EXPRESSION "source/sprite_batch_test/*")
source_group(source/sprite_batch_effect_test    REGULAR_EXPRESSION "source/sprite_batch_effect_test/*")
source_group(source/sprite_font_test            REGULAR_EXPRESSION "source/sprite_font_test/*")
source_group(source/sprite_line_test            REGULAR_EXPRESSION "source/sprite_line_test/*")
source_group(source/svg_decode_test             REGULAR_EXPRESSION "source/svg_decode_test/*")
source_group(source/text_wrap_test              REGULAR_EXPRESSION "source/text_wrap_test/*")
source_group(source/texture_atlas_dynamic_test  REGULAR_EXPRESSION "source/texture_atlas_dynamic_test/*")
source_group(source/texture_atlas_static_test   REGULAR_EXPRESSION "source/texture_atlas_static_test/*")
source_group(source/texture2d_loader_test       REGULAR_EXPRESSION "source/texture2d_loader_test/*")
source_group(source/triangle_test               REGULAR_EXPRESSION "source/triangle_test/*")
source_group(source/true_crt_test               REGULAR_EXPRESSION "source/true_crt_test/*")
source_group(source/voxel_model_test            REGULAR_EXPRESSION "source/voxel_model_test/*")
source_group(platform/cocoa                     REGULAR_EXPRESSION "platform/cocoa/*")
source_group(platform/emscripten                REGULAR_EXPRESSION "platform/emscripten/*")
source_group(platform/linux                     REGULAR_EXPRESSION "platform/linux/*")
source_group(platform/win32                     REGULAR_EXPRESSION "platform/win32/*")

set(RESOURCE_FILES
    # On Mac
    $<$<PLATFORM_ID:Darwin>:
        platform/cocoa/Assets.xcassets
        platform/cocoa/Base.lproj/MainMenu.xib
    >
)

add_executable(${PRODUCT_NAME} WIN32)

target_sources(${PRODUCT_NAME} PRIVATE
    source/game_main.cpp
    source/game_main.h
    source/game_setup.cpp
    source/game_setup.h
    source/animation_graph_test/animation_graph_test.cpp
    source/animation_graph_test/animation_graph_test.h
    source/audio_clip_test/audio_clip_test.cpp
    source/audio_clip_test/audio_clip_test.h
    source/basic_effect_test/basic_effect_test.cpp
    source/basic_effect_test/basic_effect_test.h
    source/beam2d_test/beam2d_test.cpp
    source/beam2d_test/beam2d_test.h
    source/billboard_batch_test/billboard_batch_test.cpp
    source/billboard_batch_test/billboard_batch_test.h
    source/bug_issue_49_test/bug_issue_49_test.cpp
    source/bug_issue_49_test/bug_issue_49_test.h
    source/clear_color_test/clear_color_test.cpp
    source/clear_color_test/clear_color_test.h
    source/devgui_overlay/devgui_overlay.cpp
    source/devgui_overlay/devgui_overlay.h
    source/devgui_test/devgui_test.cpp
    source/devgui_test/devgui_test.h
    source/display_settings_test/display_settings_test.cpp
    source/display_settings_test/display_settings_test.h
    source/distance_field_font_test/distance_field_font_test.cpp
    source/distance_field_font_test/distance_field_font_test.h
    source/emoji_font_test/emoji_font_test.cpp
    source/emoji_font_test/emoji_font_test.h
    source/gamepad_test/gamepad_test.cpp
    source/gamepad_test/gamepad_test.h
    source/hardware_instancing_test/hardware_instancing_test.cpp
    source/hardware_instancing_test/hardware_instancing_test.h
    source/http_client_test/http_client_test.cpp
    source/http_client_test/http_client_test.h
    source/image_effects_test/image_effects_test.cpp
    source/image_effects_test/image_effects_test.h
    source/line_batch_test/line_batch_test.cpp
    source/line_batch_test/line_batch_test.h
    source/mesh3d_test/mesh3d_test.cpp
    source/mesh3d_test/mesh3d_test.h
    source/multi_render_target_test/multi_render_target_test.cpp
    source/multi_render_target_test/multi_render_target_test.h
    source/particle_clip_loader_test/particle_clip_loader_test.cpp
    source/particle_clip_loader_test/particle_clip_loader_test.h
    source/particle3d_test/particle3d_test.cpp
    source/particle3d_test/particle3d_test.h
    source/polyline_drawing_test/polyline_drawing_test.cpp
    source/polyline_drawing_test/polyline_drawing_test.h
    source/primitive_batch_test/primitive_batch_test.cpp
    source/primitive_batch_test/primitive_batch_test.h
    source/skeletal2d_test/skeletal2d_test.cpp
    source/skeletal2d_test/skeletal2d_test.h
    source/skinning2d_test/skinning2d_test.cpp
    source/skinning2d_test/skinning2d_test.h
    source/sprite_batch_test/sprite_batch_test.cpp
    source/sprite_batch_test/sprite_batch_test.h
    source/sprite_batch_effect_test/sprite_batch_effect_test.cpp
    source/sprite_batch_effect_test/sprite_batch_effect_test.h
    source/sprite_font_test/sprite_font_test.cpp
    source/sprite_font_test/sprite_font_test.h
    source/sprite_line_test/sprite_line_test.cpp
    source/sprite_line_test/sprite_line_test.h
    source/svg_decode_test/svg_decode_test.cpp
    source/svg_decode_test/svg_decode_test.h
    source/text_wrap_test/text_wrap_test.cpp
    source/text_wrap_test/text_wrap_test.h
    source/texture_atlas_dynamic_test/texture_atlas_dynamic_test.cpp
    source/texture_atlas_dynamic_test/texture_atlas_dynamic_test.h
    source/texture_atlas_static_test/texture_atlas_static_test.cpp
    source/texture_atlas_static_test/texture_atlas_static_test.h
    source/texture2d_loader_test/texture2d_loader_test.cpp
    source/texture2d_loader_test/texture2d_loader_test.h
    source/triangle_test/triangle_test.cpp
    source/triangle_test/triangle_test.h
    source/true_crt_test/true_crt_test.cpp
    source/true_crt_test/true_crt_test.h
    source/voxel_model_test/voxel_model_test.cpp
    source/voxel_model_test/voxel_model_test.h
    ${RESOURCE_FILES}

    # On Mac
    $<$<PLATFORM_ID:Darwin>:
        platform/cocoa/AppDelegate.h
        platform/cocoa/AppDelegate.mm
        platform/cocoa/main.mm
    >

    # On Linux
    $<$<PLATFORM_ID:Linux>:
        platform/linux/main.cpp
    >

    # On Emscripten
    $<$<PLATFORM_ID:Emscripten>:
        platform/emscripten/main.cpp
    >

    # On Windows
    $<$<PLATFORM_ID:Windows>:
        platform/win32/game.rc
        platform/win32/main.cpp
        platform/win32/resource.h
    >
)

set_target_properties(${PRODUCT_NAME} PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF

    # NOTE: Sources use headers, not C++ named modules (CMP0155).
    CXX_SCAN_FOR_MODULES OFF
)

target_include_directories(${PRODUCT_NAME} PRIVATE
    ${POMDOG_DIR}
    ${POMDOG_DIR}/thirdparty/fmt/include
    source
)

target_compile_options(${PRODUCT_NAME} PRIVATE
    # NOTE: Clang and GCC
    $<$<CXX_COMPILER_ID:Clang,AppleClang,GNU>:
        -Werror
    >
    # NOTE: Clang
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:
        # NOTE: This warns when an initializer omits a field without a default member initializer,
        # even though the field is zero-initialized. Enable it per application instead of in
        # pomdog_app_settings_warnings.
        -Wmissing-field-initializers
    >
    # NOTE: MSVC
    $<$<CXX_COMPILER_ID:MSVC>:
        /WX
    >
)

target_link_options(${PRODUCT_NAME} PRIVATE
    # NOTE: Emscripten app-specific link options
    $<$<PLATFORM_ID:Emscripten>:
        "SHELL:-s EXPORTED_FUNCTIONS=['_main','_malloc','_free','_pomdog_enter_full_screen','_pomdog_enter_soft_full_screen']"
        "SHELL:--pre-js ${POMDOG_DIR}/assets/web/download_files.js"
        "SHELL:--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/platform/emscripten/preload.js"
    >
)

set(POMDOG_VS_DEBUGGER_COMMAND_ARGUMENTS
    "--assets-dir ${BUILD_CONTENT_DIR}"
    # "--appdata-dir ${BUILD_WORK_DIR}/savedata"
    "--archive-file ${SHIPPING_DIR}/windows/content.idx"
)
set_property(TARGET feature_showcase PROPERTY VS_DEBUGGER_COMMAND_ARGUMENTS
    "$<JOIN:${POMDOG_VS_DEBUGGER_COMMAND_ARGUMENTS}, >"
)

set_property(TARGET feature_showcase PROPERTY XCODE_SCHEME_ARGUMENTS
    "--assets-dir ${BUILD_CONTENT_DIR}"
    # "--appdata-dir ${BUILD_WORK_DIR}/savedata"
    "--archive-file ${SHIPPING_DIR}/macos/content.idx"
)

if(APPLE)
    set_source_files_properties(
        ${RESOURCE_FILES}
        PROPERTIES
        MACOSX_PACKAGE_LOCATION Resources
    )

    set_target_properties(${PRODUCT_NAME} PROPERTIES
        MACOSX_BUNDLE TRUE
        RESOURCE "${RESOURCE_FILES}"
    )
endif()

set_target_properties(${PRODUCT_NAME} PROPERTIES
    # Change working directory in Visual Studio
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"

    # Xcode
    XCODE_ATTRIBUTE_ONLY_ACTIVE_ARCH[variant=Debug] "YES"
    XCODE_ATTRIBUTE_GCC_C_LANGUAGE_STANDARD "c11"
    XCODE_ATTRIBUTE_MACOSX_DEPLOYMENT_TARGET "13.0"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "net.enginetrouble.pomdog.examples.featureshowcase"

    # NOTE: Info.plist reads the version from these settings. CFBundleVersion must
    # increase with each build uploaded to the App Store.
    XCODE_ATTRIBUTE_MARKETING_VERSION "1.0"
    XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION "1"

    # NOTE: Compile Assets.xcassets/AppIcon.appiconset into the app icon.
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"

    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_LIST_DIR}/platform/cocoa/info.plist
    XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "$(inherited) @loader_path @executable_path/../Frameworks"

    # Static Analyzer
    XCODE_ATTRIBUTE_CLANG_ANALYZER_LOCALIZABILITY_NONLOCALIZED "YES"

    # Symbols
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC "YES"
    XCODE_ATTRIBUTE_GCC_INLINES_ARE_PRIVATE_EXTERN "YES" # -fvisibility-inlines-hidden
    XCODE_ATTRIBUTE_GCC_SYMBOLS_PRIVATE_EXTERN "YES" # -fvisibility=hidden

    # Address Sanitizer
    XCODE_ATTRIBUTE_CLANG_ADDRESS_SANITIZER_CONTAINER_OVERFLOW "$<IF:$<BOOL:${POMDOG_USE_ADDRESS_SANITIZER}>,YES,NO>"

    # Undefined Sanitizer
    XCODE_ATTRIBUTE_CLANG_UNDEFINED_BEHAVIOR_SANITIZER_INTEGER "$<IF:$<BOOL:${POMDOG_USE_ADDRESS_SANITIZER}>,YES,NO>"
    XCODE_ATTRIBUTE_CLANG_UNDEFINED_BEHAVIOR_SANITIZER_NULLABILITY "$<IF:$<BOOL:${POMDOG_USE_ADDRESS_SANITIZER}>,YES,NO>"
)

include(${POMDOG_DIR}/cmake/pomdog/asan.cmake)
pomdog_copy_asan_runtime(${PRODUCT_NAME})

target_link_libraries(${PRODUCT_NAME} PRIVATE
    pomdog_app_settings
    pomdog::application_gpu
    pomdog::console
    pomdog::content_audio
    pomdog::content_gpu
    pomdog::content_input
    pomdog::ecs
    pomdog::experimental_clipboard_platform
    pomdog::experimental_devgui_gpu
    pomdog::experimental_i18n
    pomdog::experimental_image
    pomdog::experimental_image_effects
    pomdog::experimental_mesh3d
    pomdog::experimental_particles
    pomdog::experimental_skeletal2d
    pomdog::experimental_text_input_platform
    pomdog::experimental_texture_atlas
    pomdog::experimental_voxelmodel
    pomdog::graphics
    pomdog::network
    pomdog::random
    pomdog::vfs
)
