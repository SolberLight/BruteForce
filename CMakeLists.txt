cmake_minimum_required(VERSION 3.20)
project(BruteForceRecomp LANGUAGES C)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Brute Force bring-up currently requires 64-bit Windows.")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(XBOXRECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.deps/xboxrecomp" CACHE PATH
    "Path to the pinned, patched xboxrecomp checkout")
set(BRUTEFORCE_GEN_DIR "" CACHE PATH "Directory containing this build's generated C")
set(BRUTEFORCE_COMPILE_JOBS 4 CACHE STRING "Parallel MSVC compilation jobs")
set(BRUTEFORCE_VULKAN_HEADERS_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/.deps/vulkan-headers" CACHE PATH
    "Path to the pinned Vulkan-Headers checkout")
set(BRUTEFORCE_DXC
    "${CMAKE_CURRENT_SOURCE_DIR}/.deps/dxc/bin/x64/dxc.exe" CACHE FILEPATH
    "Path to the pinned DirectX Shader Compiler")
option(BRUTEFORCE_LINK_SYMBOLS "Generate local symbols for crash diagnostics" OFF)
option(BRUTEFORCE_ENABLE_LTCG "Enable Release whole-program optimization for the title executable" OFF)
option(BRUTEFORCE_ENABLE_AVX2 "Enable Release AVX2 code generation for the title executable" OFF)

if(BRUTEFORCE_ENABLE_LTCG AND BRUTEFORCE_ENABLE_AVX2)
    message(FATAL_ERROR
        "BRUTEFORCE_ENABLE_LTCG and BRUTEFORCE_ENABLE_AVX2 must be measured independently.")
endif()

if(NOT EXISTS "${XBOXRECOMP_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "xboxrecomp is missing. Run: python tools/toolkit.py")
endif()
foreach(required recomp_types.h recomp_funcs.h recomp_dispatch.c)
    if(NOT EXISTS "${BRUTEFORCE_GEN_DIR}/${required}")
        message(FATAL_ERROR "Missing ${required}. Run: python tools/build.py generate")
    endif()
endforeach()
if(NOT EXISTS "${BRUTEFORCE_VULKAN_HEADERS_DIR}/include/vulkan/vulkan.h"
   OR NOT EXISTS "${BRUTEFORCE_DXC}")
    message(FATAL_ERROR
        "Pinned Vulkan dependencies are missing. Run: python tools/dependencies.py")
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
get_filename_component(BRUTEFORCE_DXC_X64_DIR "${BRUTEFORCE_DXC}" DIRECTORY)
get_filename_component(BRUTEFORCE_DXC_BIN_DIR "${BRUTEFORCE_DXC_X64_DIR}" DIRECTORY)
get_filename_component(BRUTEFORCE_DXC_DIR "${BRUTEFORCE_DXC_BIN_DIR}" DIRECTORY)
execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/dependencies.py"
            --verify
            --vulkan-headers-dir "${BRUTEFORCE_VULKAN_HEADERS_DIR}"
            --dxc-dir "${BRUTEFORCE_DXC_DIR}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    RESULT_VARIABLE BRUTEFORCE_DEPENDENCY_VERIFY_RESULT
    OUTPUT_VARIABLE BRUTEFORCE_DEPENDENCY_VERIFY_OUTPUT
    ERROR_VARIABLE BRUTEFORCE_DEPENDENCY_VERIFY_ERROR)
if(NOT BRUTEFORCE_DEPENDENCY_VERIFY_RESULT EQUAL 0)
    message(FATAL_ERROR
        "Pinned Vulkan dependency verification failed:\n"
        "${BRUTEFORCE_DEPENDENCY_VERIFY_OUTPUT}"
        "${BRUTEFORCE_DEPENDENCY_VERIFY_ERROR}")
endif()

# tools/build.py selects the fingerprint of the extracted executable:
# retail.json (North America) or retail-pal.json (Europe).
set(BRUTEFORCE_FINGERPRINT_FILE "${CMAKE_CURRENT_SOURCE_DIR}/fingerprints/retail.json"
    CACHE FILEPATH "Fingerprint of the executable the generated sources come from")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BRUTEFORCE_FINGERPRINT_FILE}")
file(READ "${BRUTEFORCE_FINGERPRINT_FILE}" BRUTEFORCE_FINGERPRINT)
string(JSON BRUTEFORCE_XBE_SHA256 GET "${BRUTEFORCE_FINGERPRINT}" xbe_sha256)
string(JSON BRUTEFORCE_XBE_SIZE GET "${BRUTEFORCE_FINGERPRINT}" xbe_size)
string(JSON BRUTEFORCE_XBE_ENTRY_POINT GET "${BRUTEFORCE_FINGERPRINT}" entry_point)
configure_file(src/bruteforce_config.h.in bruteforce_config.h @ONLY)

add_subdirectory("${XBOXRECOMP_DIR}" "${CMAKE_BINARY_DIR}/xboxrecomp")
add_subdirectory(src/xemu_dsp)
target_sources(xbox_apu PRIVATE src/audio/recomp_apu_xdsp.c)
target_compile_definitions(xbox_apu PRIVATE RECOMP_EXTERNAL_APU_DSP=1)
target_link_libraries(xbox_apu PUBLIC recomp_xemu_dsp)

file(GLOB RECOMP_SOURCES CONFIGURE_DEPENDS "${BRUTEFORCE_GEN_DIR}/*.c")
set(BRUTEFORCE_VULKAN_SHADERS
    "${CMAKE_CURRENT_BINARY_DIR}/generated/vulkan_shaders.h")
add_custom_command(
    OUTPUT "${BRUTEFORCE_VULKAN_SHADERS}"
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/compile_vulkan_shaders.py"
            --dxc "${BRUTEFORCE_DXC}"
            --source "${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/vulkan_base.hlsl"
            --present-source "${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/vulkan_present.hlsl"
            --fsr1-dir "${CMAKE_CURRENT_SOURCE_DIR}/src/fidelityfx_fsr"
            --output "${BRUTEFORCE_VULKAN_SHADERS}"
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/compile_vulkan_shaders.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/dependencies.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_fsr1.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/vulkan_base.hlsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/vulkan_present.hlsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/fidelityfx_fsr/ffx_a.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/fidelityfx_fsr/ffx_fsr1.h"
        "${BRUTEFORCE_DXC}"
    VERBATIM)
set(BRUTEFORCE_FSR1_SOURCES "${CMAKE_CURRENT_BINARY_DIR}/generated/fsr1_sources.h")
add_custom_command(
    OUTPUT "${BRUTEFORCE_FSR1_SOURCES}"
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_fsr1.py"
            --source-dir "${CMAKE_CURRENT_SOURCE_DIR}/src/fidelityfx_fsr"
            --output "${BRUTEFORCE_FSR1_SOURCES}"
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_fsr1.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/fidelityfx_fsr/ffx_a.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/fidelityfx_fsr/ffx_fsr1.h"
    VERBATIM)
set(BRUTEFORCE_GPU_SOURCES src/gpu/combiner_state.c src/gpu/d3d11_backend.c
    src/gpu/guest_snapshot.c
    src/gpu/render_scale.c src/gpu/render_scale_d3d11.c src/gpu/rc_hlsl.c src/gpu/renderer_startup.c
    src/gpu/shader_cache.c src/gpu/surface_layout.c src/gpu/texture_layout.c
    src/gpu/vsh_hlsl.c src/gpu/texture_decode.c src/gpu/texture_filter.c
    src/gpu/texture_sampler.c src/gpu/upscale_diag_d3d11.c
    src/gpu/vulkan_backend.c src/gpu/vulkan_present.c
    "${BRUTEFORCE_VULKAN_SHADERS}" "${BRUTEFORCE_FSR1_SOURCES}")
add_executable(bruteforce src/main.c src/recomp_manual.c src/crash_diagnostics.c
    src/perf_counters.c src/profile.c src/gpu/null_backend.c
    ${BRUTEFORCE_GPU_SOURCES} ${RECOMP_SOURCES})
target_compile_definitions(bruteforce PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(bruteforce PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${BRUTEFORCE_GEN_DIR}"
    "${BRUTEFORCE_VULKAN_HEADERS_DIR}/include"
    "${XBOXRECOMP_DIR}/include"
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel"
)
target_link_libraries(bruteforce PRIVATE xboxrecomp bcrypt dbghelp winmm d3d11 d3dcompiler)

add_executable(bruteforce_fence_test EXCLUDE_FROM_ALL
    tests/fence_test.c src/recomp_manual.c src/perf_counters.c)
target_compile_definitions(bruteforce_fence_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_fence_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel"
)
target_link_libraries(bruteforce_fence_test PRIVATE host_time)

add_executable(bruteforce_camera_trace_test EXCLUDE_FROM_ALL
    tests/camera_trace_test.c tests/fixtures/generated/recomp_dispatch.c
    src/recomp_manual.c src/perf_counters.c)
target_compile_definitions(bruteforce_camera_trace_test PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_camera_trace_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${XBOXRECOMP_DIR}/templates/runtime"
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel"
)
target_link_libraries(bruteforce_camera_trace_test PRIVATE host_time)

add_executable(bruteforce_read_trace_test EXCLUDE_FROM_ALL tests/read_trace_test.c)
target_compile_definitions(bruteforce_read_trace_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_read_trace_test PRIVATE
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel"
)
target_link_libraries(bruteforce_read_trace_test PRIVATE xboxrecomp)

add_executable(bruteforce_present_test EXCLUDE_FROM_ALL tests/present_test.c)
target_compile_definitions(bruteforce_present_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_present_test PRIVATE "${XBOXRECOMP_DIR}/src")
target_link_libraries(bruteforce_present_test PRIVATE xboxrecomp)

add_executable(bruteforce_gpu_shared_present_test EXCLUDE_FROM_ALL tests/gpu_shared_present_test.c)
target_compile_definitions(bruteforce_gpu_shared_present_test PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_gpu_shared_present_test PRIVATE "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_FSR1_INCLUDE_DIR}")
target_link_libraries(bruteforce_gpu_shared_present_test PRIVATE d3d11 dxgi dxguid d3dcompiler)

add_executable(bruteforce_usb_test EXCLUDE_FROM_ALL tests/usb_test.c)
target_compile_definitions(bruteforce_usb_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_usb_test PRIVATE "${XBOXRECOMP_DIR}/src")
target_link_libraries(bruteforce_usb_test PRIVATE xboxrecomp)

add_executable(bruteforce_mouse_look_test EXCLUDE_FROM_ALL
    tests/mouse_look_test.c src/recomp_manual.c src/perf_counters.c)
target_compile_definitions(bruteforce_mouse_look_test PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_mouse_look_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${XBOXRECOMP_DIR}/templates/runtime"
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel"
)
target_link_libraries(bruteforce_mouse_look_test PRIVATE host_time)

add_executable(bruteforce_interrupt_test EXCLUDE_FROM_ALL
    tests/interrupt_test.c src/recomp_manual.c src/perf_counters.c)
target_compile_definitions(bruteforce_interrupt_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_interrupt_test PRIVATE "${XBOXRECOMP_DIR}/templates/runtime")
target_link_libraries(bruteforce_interrupt_test PRIVATE xboxrecomp)

add_executable(bruteforce_crash_test EXCLUDE_FROM_ALL tests/crash_test.c src/crash_diagnostics.c)
target_compile_definitions(bruteforce_crash_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_crash_test PRIVATE
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel"
    "${XBOXRECOMP_DIR}/src/platform"
)
target_link_libraries(bruteforce_crash_test PRIVATE dbghelp)

add_executable(bruteforce_memory_stats_test EXCLUDE_FROM_ALL tests/memory_stats_test.c)
target_compile_definitions(bruteforce_memory_stats_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_memory_stats_test PRIVATE
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel"
)
target_link_libraries(bruteforce_memory_stats_test PRIVATE xboxrecomp)

add_executable(bruteforce_pushbuffer_test EXCLUDE_FROM_ALL
    tests/pushbuffer_test.c "${XBOXRECOMP_DIR}/src/kernel/nv2a_pb_scan.c")
target_compile_definitions(bruteforce_pushbuffer_test PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)

add_executable(bruteforce_pfb_flush_test EXCLUDE_FROM_ALL
    "${XBOXRECOMP_DIR}/tests/nv2a_pfb_flush/test_main.c"
    "${XBOXRECOMP_DIR}/src/kernel/nv2a_pfb_flush.c")
target_compile_definitions(bruteforce_pfb_flush_test PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_pfb_flush_test PRIVATE
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel")
target_link_libraries(bruteforce_pfb_flush_test PRIVATE platform)

add_executable(bruteforce_pgraph_test EXCLUDE_FROM_ALL tests/pgraph_test.c)
target_compile_definitions(bruteforce_pgraph_test PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_pgraph_test PRIVATE
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel"
)
target_link_libraries(bruteforce_pgraph_test PRIVATE xboxrecomp)

add_executable(bruteforce_window_clip_test EXCLUDE_FROM_ALL tests/window_clip_test.c)
target_compile_definitions(bruteforce_window_clip_test PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_window_clip_test PRIVATE
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel"
)
target_link_libraries(bruteforce_window_clip_test PRIVATE xboxrecomp)

add_executable(bruteforce_frame_stats_test EXCLUDE_FROM_ALL tests/frame_stats_test.c)
target_compile_definitions(bruteforce_frame_stats_test PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_frame_stats_test PRIVATE
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel"
)
target_link_libraries(bruteforce_frame_stats_test PRIVATE xboxrecomp)

add_executable(bruteforce_exit_hook_test EXCLUDE_FROM_ALL tests/exit_hook_test.c)
target_include_directories(bruteforce_exit_hook_test PRIVATE
    "${XBOXRECOMP_DIR}/src/platform"
)
target_link_libraries(bruteforce_exit_hook_test PRIVATE recomp_exit_hook)

add_executable(bruteforce_apu_dsp_lifecycle_test EXCLUDE_FROM_ALL
    tests/apu_dsp_lifecycle_test.c)
target_compile_definitions(bruteforce_apu_dsp_lifecycle_test PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_apu_dsp_lifecycle_test PRIVATE
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/apu"
)
target_link_libraries(bruteforce_apu_dsp_lifecycle_test PRIVATE xboxrecomp)

add_executable(bruteforce_apu_xdsp_memory_test EXCLUDE_FROM_ALL
    tests/apu_xdsp_memory_test.c src/audio/recomp_apu_xdsp.c)
target_compile_definitions(bruteforce_apu_xdsp_memory_test PRIVATE
    RECOMP_XDSP_TESTING=1 WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_apu_xdsp_memory_test PRIVATE
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/apu"
    "${XBOXRECOMP_DIR}/src/kernel"
    "${XBOXRECOMP_DIR}/src/nv2a"
)
target_link_libraries(bruteforce_apu_xdsp_memory_test PRIVATE xboxrecomp recomp_xemu_dsp)

add_executable(bruteforce_gpu_audit_test EXCLUDE_FROM_ALL tests/gpu_audit_test.c)
target_compile_definitions(bruteforce_gpu_audit_test PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(bruteforce_gpu_audit_test PRIVATE
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel"
)
target_link_libraries(bruteforce_gpu_audit_test PRIVATE xboxrecomp)

add_executable(bruteforce_d3d11_test EXCLUDE_FROM_ALL tests/d3d11_test.c
    tests/d3d11_texture_test.c tests/d3d11_mip_test.c tests/shader_cache_test.c src/perf_counters.c
    src/gpu/null_backend.c ${BRUTEFORCE_GPU_SOURCES})
target_compile_definitions(bruteforce_d3d11_test PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS BRUTEFORCE_D3D11_TESTING)
target_include_directories(bruteforce_d3d11_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${BRUTEFORCE_VULKAN_HEADERS_DIR}/include"
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel"
)
target_link_libraries(bruteforce_d3d11_test PRIVATE xboxrecomp d3d11 d3dcompiler dbghelp bcrypt)

add_executable(bruteforce_renderer_startup_test EXCLUDE_FROM_ALL
    tests/renderer_startup_test.c src/gpu/renderer_startup.c)
target_include_directories(bruteforce_renderer_startup_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")

add_executable(bruteforce_surface_layout_test EXCLUDE_FROM_ALL
    tests/surface_layout_test.c src/gpu/surface_layout.c)
target_include_directories(bruteforce_surface_layout_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel")

add_executable(bruteforce_texture_layout_test EXCLUDE_FROM_ALL
    tests/texture_layout_test.c src/gpu/texture_layout.c)
target_include_directories(bruteforce_texture_layout_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel")
target_link_libraries(bruteforce_texture_layout_test PRIVATE xboxrecomp)

add_executable(bruteforce_vulkan_test EXCLUDE_FROM_ALL
    tests/vulkan_test.c tests/vulkan_filter_reference.c
    src/gpu/combiner_state.c src/gpu/guest_snapshot.c
    src/gpu/vulkan_backend.c src/gpu/vulkan_present.c src/perf_counters.c
    src/gpu/render_scale.c src/gpu/render_scale_d3d11.c
    src/gpu/renderer_startup.c src/gpu/surface_layout.c src/gpu/texture_filter.c
    src/gpu/texture_layout.c
    "${BRUTEFORCE_VULKAN_SHADERS}" "${BRUTEFORCE_FSR1_SOURCES}")
target_compile_definitions(bruteforce_vulkan_test PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS BRUTEFORCE_VULKAN_TESTING)
target_include_directories(bruteforce_vulkan_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${BRUTEFORCE_VULKAN_HEADERS_DIR}/include"
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/kernel")
# The filter fixture compares the presenter with the D3D11 resolve on WARP.
target_link_libraries(bruteforce_vulkan_test PRIVATE xboxrecomp d3d11 d3dcompiler)

add_executable(bruteforce_color_unpack_test EXCLUDE_FROM_ALL
    tests/color_unpack_test.c "${XBOXRECOMP_DIR}/src/kernel/nv2a_combiner.c")
target_include_directories(bruteforce_color_unpack_test PRIVATE
    "${XBOXRECOMP_DIR}/src/kernel")

add_executable(bruteforce_texture_math_test EXCLUDE_FROM_ALL tests/texture_math_test.c)
target_include_directories(bruteforce_texture_math_test PRIVATE
    "${XBOXRECOMP_DIR}/src/kernel")

if(MSVC)
    if(MSVC_VERSION LESS 1935)
        message(FATAL_ERROR "The generated memory fence requires MSVC 19.35 (Visual Studio 2022 17.5) or newer.")
    endif()
    target_compile_options(bruteforce PRIVATE
        /bigobj /experimental:c11atomics "/MP${BRUTEFORCE_COMPILE_JOBS}")
    target_compile_options(bruteforce_camera_trace_test PRIVATE /experimental:c11atomics)
    target_compile_options(bruteforce_interrupt_test PRIVATE /experimental:c11atomics)
    target_compile_options(bruteforce_mouse_look_test PRIVATE /experimental:c11atomics)
    target_link_options(bruteforce PRIVATE /LARGEADDRESSAWARE)
    # MSVC 19.50 and later (Visual Studio 2026; observed with 19.52) spends
    # more than 25 minutes of one core at /O2 in its SSA optimizer on the
    # generated body of sub_002F2240, the CRT long-double formatter
    # ($I10_OUTPUT), where 19.44 compiles the chunk in seconds. With
    # /d2SSAOptimizer- the whole chunk compiles in about 5 seconds. Only the
    # generated file that defines a listed function is affected; every other
    # file keeps the full optimizer. Set the list empty to disable this.
    set(BRUTEFORCE_SSA_STALL_FUNCTIONS "sub_002F2240" CACHE STRING
        "Generated functions whose file is compiled with /d2SSAOptimizer- on MSVC 19.50+")
    if(MSVC_VERSION GREATER_EQUAL 1950 AND BRUTEFORCE_SSA_STALL_FUNCTIONS)
        foreach(bruteforce_source IN LISTS RECOMP_SOURCES)
            foreach(bruteforce_function IN LISTS BRUTEFORCE_SSA_STALL_FUNCTIONS)
                file(STRINGS "${bruteforce_source}" bruteforce_definition
                     REGEX "^void ${bruteforce_function}\\(void\\)$" LIMIT_COUNT 1)
                if(bruteforce_definition)
                    set_property(SOURCE "${bruteforce_source}" APPEND PROPERTY
                                 COMPILE_OPTIONS /d2SSAOptimizer-)
                    message(STATUS "MSVC SSA optimizer off for ${bruteforce_source} "
                                   "(${bruteforce_function})")
                endif()
            endforeach()
        endforeach()
    endif()
    if(BRUTEFORCE_ENABLE_LTCG)
        include(CheckIPOSupported)
        check_ipo_supported(RESULT BRUTEFORCE_IPO_SUPPORTED
            OUTPUT BRUTEFORCE_IPO_ERROR LANGUAGES C)
        if(NOT BRUTEFORCE_IPO_SUPPORTED)
            message(FATAL_ERROR "Release LTCG is unavailable: ${BRUTEFORCE_IPO_ERROR}")
        endif()
        set_property(TARGET bruteforce PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    endif()
    if(BRUTEFORCE_ENABLE_AVX2)
        target_compile_options(bruteforce PRIVATE "$<$<CONFIG:Release>:/arch:AVX2>")
    endif()
    if(BRUTEFORCE_LINK_SYMBOLS)
        foreach(symbol_target IN ITEMS bruteforce bruteforce_crash_test
                xbox_kernel xbox_d3d8 xbox_dsound xbox_input xbox_input_map
                xbox_usb xbox_apu xbox_nv2a xbox_video host_time recomp_exit_hook)
            target_compile_options(${symbol_target} PRIVATE /Z7)
        endforeach()
        target_link_options(bruteforce PRIVATE /DEBUG:FULL /OPT:REF /OPT:ICF)
        target_link_options(bruteforce_crash_test PRIVATE /DEBUG:FULL /OPT:REF /OPT:ICF)
    endif()
endif()
