cmake_minimum_required(VERSION 3.31)
project(pomdog_tests CXX)

# NOTE: Remove /RTC1 option from default compiler options for Visual Studio
STRING(REGEX REPLACE "/RTC(su|[1su])" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")

cmake_path(SET POMDOG_DIR      NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/..")
cmake_path(SET POMDOG_TEST_DIR NORMALIZE "${POMDOG_DIR}/tests")

set(CMAKE_CONFIGURATION_TYPES Debug Release)

if(PROJECT_IS_TOP_LEVEL)
    add_subdirectory(${POMDOG_DIR}/cmake/pomdog ${CMAKE_CURRENT_BINARY_DIR}/pomdog_build)
endif()
if(NOT TARGET pomdog::base)
    message(FATAL_ERROR "The parent project must add cmake/pomdog before tests.")
endif()

source_group(application            REGULAR_EXPRESSION tests/application/*)
source_group(basic                  REGULAR_EXPRESSION tests/basic/*)
source_group(chrono                 REGULAR_EXPRESSION tests/chrono/*)
source_group(ecs                    REGULAR_EXPRESSION tests/ecs/*)
source_group(content                REGULAR_EXPRESSION tests/content/*)
source_group(experimental\\async    REGULAR_EXPRESSION tests/experimental/async/*)
source_group(experimental\\clipboard REGULAR_EXPRESSION tests/experimental/clipboard/*)
source_group(experimental\\devgui   REGULAR_EXPRESSION tests/experimental/devgui/*)
source_group(experimental\\i18n     REGULAR_EXPRESSION tests/experimental/i18n/*)
source_group(experimental\\mesh3d   REGULAR_EXPRESSION tests/experimental/mesh3d/*)
source_group(experimental\\particles REGULAR_EXPRESSION tests/experimental/particles/*)
source_group(experimental\\skeletal2d REGULAR_EXPRESSION tests/experimental/skeletal2d/*)
source_group(experimental\\text_input REGULAR_EXPRESSION tests/experimental/text_input/*)
source_group(experimental\\voxelmodel REGULAR_EXPRESSION tests/experimental/voxelmodel/*)
source_group(random                 REGULAR_EXPRESSION tests/random/*)
source_group(filesystem             REGULAR_EXPRESSION tests/filesystem/*)
source_group(gpu                    REGULAR_EXPRESSION tests/gpu/*)
source_group(graphics               REGULAR_EXPRESSION tests/graphics/*)
source_group(input                  REGULAR_EXPRESSION tests/input/*)
source_group(math                   REGULAR_EXPRESSION tests/math/*)
source_group(memory                 REGULAR_EXPRESSION tests/memory/*)
source_group(network                REGULAR_EXPRESSION tests/network/*)
source_group(signals                REGULAR_EXPRESSION tests/signals/*)
source_group(testing                REGULAR_EXPRESSION tests/testing/*)
source_group(utility                REGULAR_EXPRESSION tests/utility/*)
source_group(vfs                    REGULAR_EXPRESSION tests/vfs/*)

add_executable(pomdog_tests)

target_sources(pomdog_tests PRIVATE
    $<$<PLATFORM_ID:Windows>:
        ${POMDOG_TEST_DIR}/application/dark_mode_test.cpp
    >
    ${POMDOG_TEST_DIR}/application/frame_rate_limiter_test.cpp
    ${POMDOG_TEST_DIR}/application/high_dpi_settings_test.cpp
    ${POMDOG_TEST_DIR}/application/system_event_queue_test.cpp
    ${POMDOG_TEST_DIR}/basic/types_test.cpp
    ${POMDOG_TEST_DIR}/chrono/game_clock_test.cpp
    ${POMDOG_TEST_DIR}/chrono/time_source_test.cpp
    ${POMDOG_TEST_DIR}/chrono/timer_test.cpp
    ${POMDOG_TEST_DIR}/content/audio_clip_file_test.cpp
    ${POMDOG_TEST_DIR}/content/dds_test.cpp
    ${POMDOG_TEST_DIR}/content/pnm_test.cpp
    ${POMDOG_TEST_DIR}/ecs/entity_bin_test.cpp
    ${POMDOG_TEST_DIR}/ecs/entity_lru_queue_test.cpp
    ${POMDOG_TEST_DIR}/ecs/entity_pool_test.cpp
    ${POMDOG_TEST_DIR}/ecs/entity_test.cpp
    ${POMDOG_TEST_DIR}/ecs/tagged_entity_test.cpp
    $<$<PLATFORM_ID:Windows,Linux,Darwin>:
        # TODO: Need to implement for Emscripten.
        ${POMDOG_TEST_DIR}/experimental/async/immediate_scheduler_test.cpp
        ${POMDOG_TEST_DIR}/experimental/async/queued_scheduler_test.cpp
        ${POMDOG_TEST_DIR}/experimental/async/task_test.cpp
    >
    ${POMDOG_TEST_DIR}/experimental/clipboard/clipboard_service_local_test.cpp
    ${POMDOG_TEST_DIR}/experimental/clipboard/line_breaks_test.cpp
    ${POMDOG_TEST_DIR}/experimental/clipboard/text_encoding_test.cpp
    ${POMDOG_TEST_DIR}/experimental/devgui/antialiasing_test.cpp
    ${POMDOG_TEST_DIR}/experimental/devgui/dock_space_test.cpp
    ${POMDOG_TEST_DIR}/experimental/devgui/input_test.cpp
    ${POMDOG_TEST_DIR}/experimental/devgui/key_test.cpp
    ${POMDOG_TEST_DIR}/experimental/devgui/list_view_test.cpp
    ${POMDOG_TEST_DIR}/experimental/devgui/menu_test.cpp
    ${POMDOG_TEST_DIR}/experimental/devgui/text_utility_test.cpp
    ${POMDOG_TEST_DIR}/experimental/devgui/ui_test.cpp
    ${POMDOG_TEST_DIR}/experimental/devgui/widget_state_storage_test.cpp
    ${POMDOG_TEST_DIR}/experimental/devgui/widgets_test.cpp
    ${POMDOG_TEST_DIR}/experimental/i18n/line_break_rules_test.cpp
    ${POMDOG_TEST_DIR}/experimental/i18n/text_wrap_test.cpp
    ${POMDOG_TEST_DIR}/experimental/mesh3d/mesh_data_test.cpp
    ${POMDOG_TEST_DIR}/experimental/particles/beam_system_test.cpp
    ${POMDOG_TEST_DIR}/experimental/particles/particle_clip_loader_test.cpp
    ${POMDOG_TEST_DIR}/experimental/particles/particle_emitter_shape_sector_test.cpp
    ${POMDOG_TEST_DIR}/experimental/particles/particle_system_test.cpp
    ${POMDOG_TEST_DIR}/experimental/skeletal2d/skeletal2d_loader_test.cpp
    ${POMDOG_TEST_DIR}/experimental/skeletal2d/skeleton_helper_test.cpp
    ${POMDOG_TEST_DIR}/experimental/text_input/composition_buffer_test.cpp
    ${POMDOG_TEST_DIR}/experimental/text_input/text_input_service_keyboard_test.cpp
    ${POMDOG_TEST_DIR}/experimental/text_input/text_mirror_test.cpp
    ${POMDOG_TEST_DIR}/experimental/text_input/utf16_conversion_test.cpp
    ${POMDOG_TEST_DIR}/experimental/text_input/utf32_conversion_test.cpp
    ${POMDOG_TEST_DIR}/experimental/voxelmodel/voxel_model_test.cpp
    ${POMDOG_TEST_DIR}/random/uniform_int_distribution_test.cpp
    ${POMDOG_TEST_DIR}/random/xoroshiro128_star_star_test.cpp
    $<$<PLATFORM_ID:Windows,Linux,Darwin>:
        # TODO: Need to implement for Emscripten.
        ${POMDOG_TEST_DIR}/filesystem/file_system_test.cpp
    >
    ${POMDOG_TEST_DIR}/gpu/input_layout_builder_test.cpp
    ${POMDOG_TEST_DIR}/gpu/render_pass_helper_test.cpp
    ${POMDOG_TEST_DIR}/graphics/sprite_font_sdf_test.cpp
    ${POMDOG_TEST_DIR}/input/game_controller_db_test.cpp
    ${POMDOG_TEST_DIR}/input/gamepad_uuid_test.cpp
    ${POMDOG_TEST_DIR}/input/gesture_tracker_test.cpp
    ${POMDOG_TEST_DIR}/input/keys_test.cpp
    ${POMDOG_TEST_DIR}/math/bounding_box_test.cpp
    ${POMDOG_TEST_DIR}/math/bounding_box2d_test.cpp
    ${POMDOG_TEST_DIR}/math/bounding_box_xz_test.cpp
    ${POMDOG_TEST_DIR}/math/bounding_circle_test.cpp
    ${POMDOG_TEST_DIR}/math/bounding_circle_xz_test.cpp
    ${POMDOG_TEST_DIR}/math/bounding_frustum_test.cpp
    ${POMDOG_TEST_DIR}/math/bounding_sphere_test.cpp
    ${POMDOG_TEST_DIR}/math/color_test.cpp
    ${POMDOG_TEST_DIR}/math/degree_test.cpp
    ${POMDOG_TEST_DIR}/math/easing_test.cpp
    ${POMDOG_TEST_DIR}/math/f32_color_test.cpp
    ${POMDOG_TEST_DIR}/math/f32_rect2d_test.cpp
    ${POMDOG_TEST_DIR}/math/f32x4_test.cpp
    ${POMDOG_TEST_DIR}/math/math_constants_test.cpp
    ${POMDOG_TEST_DIR}/math/math_functions_test.cpp
    ${POMDOG_TEST_DIR}/math/matrix2x2_test.cpp
    ${POMDOG_TEST_DIR}/math/matrix3x2_test.cpp
    ${POMDOG_TEST_DIR}/math/matrix3x3_test.cpp
    ${POMDOG_TEST_DIR}/math/matrix4x4_test.cpp
    ${POMDOG_TEST_DIR}/math/pixel_ratio_conversion_test.cpp
    ${POMDOG_TEST_DIR}/math/plane_test.cpp
    ${POMDOG_TEST_DIR}/math/point2d_test.cpp
    ${POMDOG_TEST_DIR}/math/point3d_test.cpp
    ${POMDOG_TEST_DIR}/math/point_xz_test.cpp
    ${POMDOG_TEST_DIR}/math/quaternion_test.cpp
    ${POMDOG_TEST_DIR}/math/radian_test.cpp
    ${POMDOG_TEST_DIR}/math/ray_test.cpp
    ${POMDOG_TEST_DIR}/math/rect2d_test.cpp
    ${POMDOG_TEST_DIR}/math/rect_xz_test.cpp
    ${POMDOG_TEST_DIR}/math/trigonometry_test.cpp
    ${POMDOG_TEST_DIR}/math/turn_test.cpp
    ${POMDOG_TEST_DIR}/math/vector2_test.cpp
    ${POMDOG_TEST_DIR}/math/vector3_test.cpp
    ${POMDOG_TEST_DIR}/math/vector4_test.cpp
    ${POMDOG_TEST_DIR}/math/vector_xz_test.cpp
    ${POMDOG_TEST_DIR}/memory/aligned_alloc_test.cpp
    ${POMDOG_TEST_DIR}/memory/alignment_test.cpp
    ${POMDOG_TEST_DIR}/memory/linear_allocator_test.cpp
    ${POMDOG_TEST_DIR}/memory/linear_page_allocator_test.cpp
    ${POMDOG_TEST_DIR}/memory/memcpy_span_test.cpp
    ${POMDOG_TEST_DIR}/memory/memset_span_test.cpp
    ${POMDOG_TEST_DIR}/memory/placement_new_test.cpp
    ${POMDOG_TEST_DIR}/memory/raw_ptr_test.cpp
    ${POMDOG_TEST_DIR}/memory/unsafe_ptr_test.cpp
    ${POMDOG_TEST_DIR}/network/connect_timeout_test.cpp
    ${POMDOG_TEST_DIR}/network/distrusted_keys_helper.h
    ${POMDOG_TEST_DIR}/network/host_port_test.cpp
    ${POMDOG_TEST_DIR}/network/http_parser_test.cpp
    ${POMDOG_TEST_DIR}/network/http_redirect_test.cpp
    ${POMDOG_TEST_DIR}/network/http_request_check_test.cpp
    ${POMDOG_TEST_DIR}/network/trust_store_test.cpp
    ${POMDOG_TEST_DIR}/network/web_socket_check_test.cpp
    ${POMDOG_TEST_DIR}/network/web_socket_frame_test.cpp
    ${POMDOG_TEST_DIR}/signals/connection_list_test.cpp
    ${POMDOG_TEST_DIR}/signals/connection_test.cpp
    ${POMDOG_TEST_DIR}/signals/delegate_test.cpp
    ${POMDOG_TEST_DIR}/signals/scoped_connection_test.cpp
    ${POMDOG_TEST_DIR}/signals/signal_helpers_test.cpp
    ${POMDOG_TEST_DIR}/signals/signal_test.cpp
    ${POMDOG_TEST_DIR}/utility/bit_cast_span_test.cpp
    ${POMDOG_TEST_DIR}/utility/circular_buffer_test.cpp
    ${POMDOG_TEST_DIR}/utility/cli_parser_test.cpp
    ${POMDOG_TEST_DIR}/utility/crc32_test.cpp
    ${POMDOG_TEST_DIR}/utility/diagnostic_queue_test.cpp
    ${POMDOG_TEST_DIR}/utility/errors_test.cpp
    ${POMDOG_TEST_DIR}/utility/fixed_vector_test.cpp
    ${POMDOG_TEST_DIR}/utility/path_helper_test.cpp
    ${POMDOG_TEST_DIR}/utility/scope_guard_test.cpp
    $<$<PLATFORM_ID:Windows,Linux,Darwin>:
        # TODO: Need to implement for Emscripten.
        ${POMDOG_TEST_DIR}/utility/spin_lock_test.cpp
    >
    ${POMDOG_TEST_DIR}/utility/string_compiletime_test.cpp
    ${POMDOG_TEST_DIR}/utility/string_format_test.cpp
    ${POMDOG_TEST_DIR}/utility/string_hash32_test.cpp
    ${POMDOG_TEST_DIR}/utility/string_hash64_test.cpp
    ${POMDOG_TEST_DIR}/utility/string_helper_test.cpp
    ${POMDOG_TEST_DIR}/utility/variant_index_test.cpp
    ${POMDOG_TEST_DIR}/utility/xxhash32_test.cpp
    ${POMDOG_TEST_DIR}/utility/xxhash64_test.cpp
    ${POMDOG_TEST_DIR}/vfs/file_archive_test.cpp
    ${POMDOG_TEST_DIR}/vfs/file_system_test.cpp
    ${POMDOG_TEST_DIR}/testing/main.cpp
    ${POMDOG_TEST_DIR}/testing/test_options.h
    ${POMDOG_TEST_DIR}/testing/test_options_test.cpp
    ${POMDOG_TEST_DIR}/testing/testing.h
)

# NOTE: The network tests talk to the local servers that
# tools/cmd/network-test-runner starts, so they build into their own executable.
add_executable(pomdog_network_tests)
target_sources(pomdog_network_tests PRIVATE
    ${POMDOG_TEST_DIR}/network/distrusted_keys_helper.h
    ${POMDOG_TEST_DIR}/network/http_client_test.cpp
    ${POMDOG_TEST_DIR}/network/main.cpp
    ${POMDOG_TEST_DIR}/network/network_test_helper.h
    ${POMDOG_TEST_DIR}/network/network_test_options.h
    ${POMDOG_TEST_DIR}/network/web_socket_test.cpp
    ${POMDOG_TEST_DIR}/testing/testing.h

    # NOTE: The web has no TCP or UDP sockets.
    $<$<NOT:$<PLATFORM_ID:Emscripten>>:
        ${POMDOG_TEST_DIR}/network/tcp_stream_test.cpp
        ${POMDOG_TEST_DIR}/network/tls_stream_test.cpp
        ${POMDOG_TEST_DIR}/network/udp_stream_test.cpp
    >
)

set(POMDOG_TEST_TARGETS pomdog_tests pomdog_network_tests)

set_target_properties(${POMDOG_TEST_TARGETS} PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF

    # NOTE: Sources use headers, not C++ named modules (CMP0155).
    CXX_SCAN_FOR_MODULES OFF
)

set_target_properties(pomdog_tests PROPERTIES
    # NOTE: Tests that read files from the checkout take its path on the
    # command line, and are skipped without it.
    VS_DEBUGGER_COMMAND_ARGUMENTS "--pomdog-dir=${POMDOG_DIR}"
    XCODE_SCHEME_ARGUMENTS "--pomdog-dir=${POMDOG_DIR}"
)

# NOTE: The compiler settings below apply to each test executable.
add_library(pomdog_test_settings INTERFACE)

target_include_directories(pomdog_test_settings INTERFACE
    ${POMDOG_DIR}
    ${POMDOG_DIR}/thirdparty/doctest
    ${POMDOG_DIR}/thirdparty/fmt/include

    # NOTE: Archive tests build index files with the generated FlatBuffers schemas.
    ${POMDOG_DIR}/build/schemas-cpp
    ${POMDOG_DIR}/thirdparty/flatbuffers/include
)

target_compile_definitions(pomdog_test_settings INTERFACE
    $<$<CONFIG:Debug>:POMDOG_DEBUG_BUILD=1>
    $<$<CONFIG:Release>:NDEBUG>

    # NOTE: doctest::Approx takes a float without converting it to double only
    # when doctest includes <type_traits>, which it does by itself only with
    # libc++. With libstdc++ and the MSVC STL, Clang warns about the conversion
    # (-Wdouble-promotion).
    DOCTEST_CONFIG_INCLUDE_TYPE_TRAITS

    # On Windows
    $<$<PLATFORM_ID:Windows>:
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    >
)

target_compile_options(pomdog_test_settings INTERFACE
    # NOTE: Clang, Emscripten, Apple Clang, clang-cl, and GCC.
    $<$<CXX_COMPILER_ID:Clang,AppleClang,GNU>:
        -Wall
        -Werror
    >
    # NOTE: GNU-style frontend (Clang, Emscripten, Apple Clang, and GCC; excludes clang-cl).
    $<$<CXX_COMPILER_FRONTEND_VARIANT:GNU>:
        $<$<PLATFORM_ID:Linux,Windows,Darwin>:
            # Linux, Windows and macOS
            $<$<CONFIG:Debug>:-g;-O0>
            $<$<CONFIG:Release>:-O3>
        >
        $<$<PLATFORM_ID:Emscripten>:
            # Emscripten
            $<$<CONFIG:Debug>:-g3;-O0>
            $<$<CONFIG:Release>:-O3>
        >
    >
    # NOTE: Clang, Emscripten, Apple Clang, and clang-cl.
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:
        -Weverything
        -Wextra
        -Wmost
        -Wpedantic
        -Wcomma
        -Wnewline-eof
        -Wold-style-cast
        -Wshorten-64-to-32
        -Wundef
        -Wno-c++98-compat
        -Wno-c++98-compat-pedantic
        -Wno-c++98-compat-bind-to-temporary-copy
        -Wno-c++98-compat-local-type-template-args
        -Wno-c++20-compat
        -Wno-c++20-compat-pedantic
        -Wno-padded

        # NOTE: Suppress several warnings for unit testing.
        -Wno-float-equal
    >
    $<$<AND:$<CXX_COMPILER_ID:Clang>,$<PLATFORM_ID:Linux>,$<BOOL:${POMDOG_USE_ADDRESS_SANITIZER}>>:
        -fsanitize=address # NOTE: Enable address sanitizer
        -g # NOTE: Generate debugging information to support address sanitizer
    >
    $<$<AND:$<CXX_COMPILER_ID:Clang>,$<PLATFORM_ID:Linux>,$<VERSION_GREATER_EQUAL:$<CXX_COMPILER_VERSION>,21>>:
        # NOTE: Disable thread safety analysis for Linux with Clang >= 21, because it causes false positives.
        -Wno-thread-safety-negative

        # FIXME: Disable NRVO warning, because it causes false positives in some cases.
        -Wno-nrvo
    >
    # NOTE: Apple Clang
    $<$<CXX_COMPILER_ID:AppleClang>:
        -Wempty-init-stmt
        -Wexit-time-destructors
        -Wextra-semi
        -Wextra-semi-stmt
        -Wimplicit-fallthrough
        -Wnoexcept-type
        -Wnon-virtual-dtor
        -Wnullability-extension
        -Woverloaded-virtual
        -Woverriding-method-mismatch
        -Wsign-conversion
        -Wstring-conversion
        -Wsuggest-destructor-override
        -Wsuggest-override
        -Wthread-safety
        -Wunneeded-internal-declaration
        -Wunneeded-member-function
    >
    $<$<AND:$<CXX_COMPILER_ID:AppleClang>,$<STREQUAL:${CMAKE_GENERATOR},Xcode>>:
        # NOTE: Xcode adds include search paths such as `$(BUILT_PRODUCTS_DIR)/include`
        # and DerivedSources to every compile command, and creates those directories
        # only when a build step writes files there. Disable the warning only for Xcode;
        # the other generators and compilers still report missing include paths.
        -Wno-missing-include-dirs
    >
    $<$<AND:$<CXX_COMPILER_ID:AppleClang>,$<VERSION_GREATER_EQUAL:$<CXX_COMPILER_VERSION>,21>>:
        # NOTE: Disable thread safety analysis for Apple Clang >= 21, because it causes false positives.
        -Wno-thread-safety-negative

        # FIXME: Disable NRVO warning, because it causes false positives in some cases.
        -Wno-nrvo
    >
    # NOTE: GCC
    $<$<CXX_COMPILER_ID:GNU>:
        -Wimplicit-fallthrough
    >
    # NOTE: MSVC-style frontend (MSVC and clang-cl).
    $<$<CXX_COMPILER_FRONTEND_VARIANT:MSVC>:
        # NOTE: In clang-cl, /Wall means -Weverything and /WX means -Werror.
        /Wall
        /WX

        /utf-8
        /MP # NOTE: Build with multiple processes for faster builds
        $<$<CONFIG:Debug>:/Od;/MTd>
        $<$<CONFIG:Release>:/O2;/Ob2;/MT>
    >
    # NOTE: MSVC
    $<$<CXX_COMPILER_ID:MSVC>:
        $<$<CONFIG:Release>:/wd4710> # NOTE: Disable warning C4710 for function not inlined
        $<$<CONFIG:Release>:/wd4711> # NOTE: Disable warning C4711 for automatic inline expansion
        /wd4514 # NOTE: Disable warning C4514 for unreferenced inline function has been removed
        /wd4820 # NOTE: Disable warning C4820 for padding
        /wd5045 # NOTE: Disable warning C4820 for Spectre mitigation with /Qspectre
        /std:c++latest
        $<$<BOOL:${POMDOG_USE_ADDRESS_SANITIZER}>:
            /fsanitize=address # NOTE: Enable address sanitizer
            /Zi # NOTE: Generate debugging information to support address sanitizer
        >
    >
    # NOTE: Emscripten
    $<$<PLATFORM_ID:Emscripten>:
        $<$<BOOL:${POMDOG_ENABLE_EMSCRIPTEN_PTHREAD}>:
            # NOTE: pthreads can only be used in browsers that have SharedArrayBuffer enabled.
            -pthread
        >

        # FIXME: Please fix the following warning and enable the warning option.
        -Wno-c2y-extensions

        # NOTE: Disable thread safety analysis for Emscripten, because it causes false positives.
        -Wno-thread-safety-negative

        # NOTE: Disable the experimental lifetime-safety diagnostics (Clang >= 21).
        # They fire false positives on standard container patterns such as `vector::push_back`.
        $<$<VERSION_GREATER_EQUAL:$<CXX_COMPILER_VERSION>,21>:
            -Wno-lifetime-safety-cross-tu-suggestions
            -Wno-lifetime-safety-intra-tu-suggestions
        >
        $<$<VERSION_GREATER_EQUAL:$<CXX_COMPILER_VERSION>,23>:
            -Wno-lifetime-safety-experimental-invalidation
        >
        # NOTE: Clang 24 also reports accessors that return what a field points to,
        # such as `string_view::data()`.
        $<$<VERSION_GREATER_EQUAL:$<CXX_COMPILER_VERSION>,24>:
            -Wno-lifetime-safety-experimental-field-origin-escape
        >
    >
)

target_link_options(pomdog_test_settings INTERFACE
    # NOTE: MSVC-style frontend (MSVC and clang-cl).
    $<$<CXX_COMPILER_FRONTEND_VARIANT:MSVC>:
        $<$<AND:$<CONFIG:Debug>,$<NOT:$<BOOL:${POMDOG_USE_ADDRESS_SANITIZER}>>>:
            /INCREMENTAL
        >
        $<$<OR:$<CONFIG:Debug>,$<BOOL:${POMDOG_USE_ADDRESS_SANITIZER}>>:
            /DEBUG
        >
        $<$<CONFIG:Release>:
            /INCREMENTAL:NO
            /OPT:REF
        >
    >
    # NOTE: Emscripten
    $<$<PLATFORM_ID:Emscripten>:
        "SHELL:-s WASM=1"

        $<$<BOOL:${POMDOG_ENABLE_EMSCRIPTEN_PTHREAD}>:
            # NOTE: pthreads can only be used in browsers that have SharedArrayBuffer enabled.
            "SHELL:-s USE_PTHREADS=1"
        >
    >
)

set_target_properties(${POMDOG_TEST_TARGETS} PROPERTIES
    XCODE_ATTRIBUTE_GCC_OPTIMIZATION_LEVEL[variant=Debug] "0" # -O0
    XCODE_ATTRIBUTE_GCC_OPTIMIZATION_LEVEL[variant=Release] "3" # -O3
    XCODE_ATTRIBUTE_ONLY_ACTIVE_ARCH[variant=Debug] "YES"
    XCODE_ATTRIBUTE_COMBINE_HIDPI_IMAGES "YES"

    XCODE_ATTRIBUTE_GCC_VERSION "com.apple.compilers.llvm.clang.1_0"
    XCODE_ATTRIBUTE_GCC_C_LANGUAGE_STANDARD "c11"
    XCODE_ATTRIBUTE_CLANG_CXX_LANGUAGE_STANDARD "c++2b"
    XCODE_ATTRIBUTE_CLANG_CXX_LIBRARY "libc++"
    XCODE_ATTRIBUTE_MACOSX_DEPLOYMENT_TARGET "13.0"

    # Warnings (Clang)
    XCODE_ATTRIBUTE_CLANG_WARN_BOOL_CONVERSION "YES"
    XCODE_ATTRIBUTE_CLANG_WARN_CONSTANT_CONVERSION "YES"
    XCODE_ATTRIBUTE_CLANG_WARN_EMPTY_BODY "YES"
    XCODE_ATTRIBUTE_CLANG_WARN_ENUM_CONVERSION "YES"
    XCODE_ATTRIBUTE_CLANG_WARN_INT_CONVERSION "YES"
    XCODE_ATTRIBUTE_CLANG_WARN_UNGUARDED_AVAILABILITY "YES_AGGRESSIVE"
    XCODE_ATTRIBUTE_CLANG_WARN_UNREACHABLE_CODE "YES"

    # Warnings (GCC and Clang)
    XCODE_ATTRIBUTE_GCC_WARN_ABOUT_DEPRECATED_FUNCTIONS "YES"
    XCODE_ATTRIBUTE_GCC_WARN_ABOUT_MISSING_FIELD_INITIALIZERS "YES"
    XCODE_ATTRIBUTE_GCC_WARN_ABOUT_MISSING_NEWLINE "YES"
    XCODE_ATTRIBUTE_GCC_WARN_ABOUT_RETURN_TYPE "YES_ERROR"
    XCODE_ATTRIBUTE_GCC_WARN_CHECK_SWITCH_STATEMENTS "YES"
    XCODE_ATTRIBUTE_GCC_WARN_HIDDEN_VIRTUAL_FUNCTIONS "YES"
    XCODE_ATTRIBUTE_GCC_WARN_MISSING_PARENTHESES "YES"
    XCODE_ATTRIBUTE_GCC_WARN_NON_VIRTUAL_DESTRUCTOR "YES"
    XCODE_ATTRIBUTE_GCC_WARN_SHADOW "YES"
    XCODE_ATTRIBUTE_GCC_WARN_SIGN_COMPARE "YES"
    XCODE_ATTRIBUTE_GCC_WARN_TYPECHECK_CALLS_TO_PRINTF "YES"
    XCODE_ATTRIBUTE_GCC_WARN_UNINITIALIZED_AUTOS "YES_AGGRESSIVE"
    XCODE_ATTRIBUTE_GCC_WARN_UNKNOWN_PRAGMAS "YES"
    XCODE_ATTRIBUTE_GCC_WARN_UNUSED_FUNCTION "YES"
    XCODE_ATTRIBUTE_GCC_WARN_UNUSED_LABEL "YES"
    XCODE_ATTRIBUTE_GCC_WARN_UNUSED_VALUE "YES"
    XCODE_ATTRIBUTE_GCC_WARN_UNUSED_VARIABLE "YES"

    # Warnings - Objective-C
    XCODE_ATTRIBUTE_CLANG_WARN_DIRECT_OBJC_ISA_USAGE "YES_ERROR"
    XCODE_ATTRIBUTE_CLANG_WARN__DUPLICATE_METHOD_MATCH "YES"
    XCODE_ATTRIBUTE_GCC_WARN_ALLOW_INCOMPLETE_PROTOCOL "YES"
    XCODE_ATTRIBUTE_GCC_WARN_UNDECLARED_SELECTOR "YES"
    XCODE_ATTRIBUTE_CLANG_WARN_DEPRECATED_OBJC_IMPLEMENTATIONS "YES"
    XCODE_ATTRIBUTE_CLANG_WARN_OBJC_IMPLICIT_RETAIN_SELF "YES"
    XCODE_ATTRIBUTE_CLANG_WARN_OBJC_LITERAL_CONVERSION "YES"
    XCODE_ATTRIBUTE_CLANG_WARN_OBJC_ROOT_CLASS "YES_ERROR"

    # Warning Policies
    XCODE_ATTRIBUTE_GCC_TREAT_WARNINGS_AS_ERRORS "YES"
    XCODE_ATTRIBUTE_WARNING_CFLAGS "-Wall"

    # Metal Compiler
    XCODE_ATTRIBUTE_MTL_ENABLE_DEBUG_INFO[variant=Debug] "INCLUDE_SOURCE"
    XCODE_ATTRIBUTE_MTL_ENABLE_DEBUG_INFO[variant=Release] "NO"
    XCODE_ATTRIBUTE_MTL_FAST_MATH "YES"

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
pomdog_copy_asan_runtime(pomdog_tests)

# NOTE: Keep vector arguments inside Wasm when doctest catches a failed REQUIRE.
target_compile_options(pomdog_tests PRIVATE
    $<$<PLATFORM_ID:Emscripten>:-fwasm-exceptions>
)
target_link_options(pomdog_tests PRIVATE
    $<$<PLATFORM_ID:Emscripten>:-fwasm-exceptions>
)

target_link_libraries(pomdog_tests PRIVATE
    pomdog_fp_settings
    pomdog_lto_settings
    pomdog_sanitizer_settings
    pomdog_simd_settings
    pomdog_test_settings
    pomdog::application
    pomdog::application_gpu
    pomdog::audio
    pomdog::base
    pomdog::console
    pomdog::content_audio
    pomdog::content_gpu
    pomdog::content_input
    pomdog::content_utility
    pomdog::ecs
    pomdog::experimental_async
    pomdog::experimental_clipboard
    pomdog::experimental_devgui
    pomdog::experimental_i18n
    pomdog::experimental_mesh3d
    pomdog::experimental_particles
    pomdog::experimental_skeletal2d
    pomdog::experimental_text_input
    pomdog::experimental_voxelmodel
    pomdog::filesystem
    pomdog::gpu
    pomdog::graphics
    pomdog::input
    pomdog::math
    pomdog::network
    pomdog::random
    pomdog::vfs
)

pomdog_copy_asan_runtime(pomdog_network_tests)

target_link_libraries(pomdog_network_tests PRIVATE
    pomdog_fp_settings
    pomdog_lto_settings
    pomdog_sanitizer_settings
    pomdog_simd_settings
    pomdog_test_settings
    pomdog::base
    pomdog::network
)

target_compile_options(pomdog_network_tests PRIVATE
    # NOTE: The network tests use Asyncify, which requires JavaScript-based exceptions.
    $<$<PLATFORM_ID:Emscripten>:-fexceptions>
)

target_link_options(pomdog_network_tests PRIVATE
    # NOTE: fetch() settles its promises only when the test returns to the
    # event loop, which ASYNCIFY lets emscripten_sleep() do. EXIT_RUNTIME keeps
    # the exit code of the tests, which main() reports after the loop resumes.
    $<$<PLATFORM_ID:Emscripten>:
        -fexceptions
        "SHELL:-s ASYNCIFY=1"
        "SHELL:-s EXIT_RUNTIME=1"
    >
)
