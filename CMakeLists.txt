# libcad: CAD as a library. Root is MIT; kernel/ is Apache-2.0 (SMLib-derived).
# Works standalone and via add_subdirectory().
cmake_minimum_required(VERSION 3.20)
project(libcad LANGUAGES C CXX)

set(LC_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
set(LC_KERNEL "${LC_ROOT}/kernel")

option(LC_REACH "Reachability build: -O0 + line tables, plus kernel_check_nogc (see docs/kernel-reachability.md)" OFF)
option(LC_UNITY "Unity (jumbo) build of the kernel" ON)
set(LC_UNITY_BATCH 8 CACHE STRING "Files per unity TU")

if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(LC_MSVC_LIKE ON)
else()
    set(LC_MSVC_LIKE OFF)
endif()

file(GLOB LC_SMLIB_SRC CONFIGURE_DEPENDS "${LC_KERNEL}/SMLib/src/*.cpp")
file(GLOB LC_SMAPI_SRC CONFIGURE_DEPENDS "${LC_KERNEL}/SM_API/src/*.cpp")

add_library(lc_kernel STATIC ${LC_SMLIB_SRC} ${LC_SMAPI_SRC})
target_include_directories(lc_kernel PUBLIC
    "${LC_KERNEL}/SMLib/inc" "${LC_KERNEL}/SM_API/inc"
    PRIVATE "${LC_KERNEL}/SMLib/src" "${LC_KERNEL}/SM_API/src")
target_compile_features(lc_kernel PUBLIC cxx_std_17)

# LC_STATIC: no dllexport and no per-TU explicit SmTArray<> instantiation (see kernel/README.md).
# NOMINMAX: windows.h min/max clash. NDEBUG: SMLib has debug-only code paths we never want.
target_compile_definitions(lc_kernel PUBLIC LC_STATIC NDEBUG NOMINMAX NOGDI WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)

if(LC_MSVC_LIKE)
    # /EHsc: kernel uses exceptions. /Gy: function-level COMDATs so lld/link /OPT:REF can strip.
    # -ffp-contract=off: keep results bit-stable across compilers (golden values in checks/).
    target_compile_options(lc_kernel PUBLIC /utf-8 /EHsc /bigobj /Gy /wd4244 /wd4305 /wd4267
        -D_SCL_SECURE_NO_WARNINGS /clang:-ffp-contract=off -w)
else()
    target_compile_options(lc_kernel PUBLIC -fexceptions -ffp-contract=off -ffunction-sections -fdata-sections -Wno-everything)
endif()

if(LC_REACH)
    # No inlining so the linker sees the real reference graph; line tables map kept code back to source lines.
    target_compile_options(lc_kernel PUBLIC -O0 -gline-tables-only)
endif()

if(LC_UNITY)
    set_target_properties(lc_kernel PROPERTIES UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE ${LC_UNITY_BATCH})
    # Files whose file-local statics clash with another file in the same batch.
    foreach(f SmNurbsSrf SmFilletGeom SmSurfaceTracer)
    file(GLOB LC_NLIB_SRC "${LC_KERNEL}/SMLib/src/*NLib.cpp")
    set_source_files_properties(${LC_NLIB_SRC} PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
        set_source_files_properties("${LC_KERNEL}/SMLib/src/${f}.cpp" PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
    endforeach()
endif()

# libcad: the plain-C API (include/libcad.h) over the kernel.
add_library(libcad STATIC src/lc_shape.cpp)
target_include_directories(libcad PUBLIC "${LC_ROOT}/include")
target_link_libraries(libcad PUBLIC lc_kernel)

# Sketch solver: pure C11, no kernel dependency (only libc/libm).
add_library(lc_sketch STATIC "${LC_ROOT}/src/sketch/sketch.c" "${LC_ROOT}/src/sketch/solve.c")
target_include_directories(lc_sketch PUBLIC "${LC_ROOT}/include" PRIVATE "${LC_ROOT}/src")
target_compile_features(lc_sketch PUBLIC c_std_11)
if(UNIX AND NOT EMSCRIPTEN)
    target_link_libraries(lc_sketch PUBLIC m)
endif()

if(PROJECT_IS_TOP_LEVEL)
    add_executable(lc_api_check checks/lc_api_check.c)
    target_link_libraries(lc_api_check PRIVATE libcad)
    set_target_properties(lc_api_check PROPERTIES C_STANDARD 11 LINKER_LANGUAGE CXX)
    if(EMSCRIPTEN)
        target_link_options(lc_api_check PRIVATE -fexceptions -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=5MB
            -sENVIRONMENT=node -sNODERAWFS=1)
    endif()
    add_executable(sketch_check "${LC_ROOT}/checks/sketch_check.c")
    target_link_libraries(sketch_check PRIVATE lc_sketch)
    if(EMSCRIPTEN)
        target_link_options(sketch_check PRIVATE -sENVIRONMENT=node -sNODERAWFS=1)
    endif()

    file(GLOB LC_CHECKS CONFIGURE_DEPENDS "${LC_ROOT}/checks/*.cpp")
    foreach(src ${LC_CHECKS})
        get_filename_component(name "${src}" NAME_WE)
        add_executable(${name} "${src}")
        target_link_libraries(${name} PRIVATE lc_kernel)
        if(EMSCRIPTEN)
            target_link_options(${name} PRIVATE -fexceptions -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=5MB
                -sENVIRONMENT=node -sNODERAWFS=1)
            if(LC_REACH)
                target_link_options(${name} PRIVATE -gline-tables-only -Wl,--gc-sections,--print-gc-sections)
                add_executable(${name}_nogc "${src}")
                target_link_libraries(${name}_nogc PRIVATE lc_kernel)
                target_link_options(${name}_nogc PRIVATE -fexceptions -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=5MB
                    -sENVIRONMENT=node -sNODERAWFS=1 -gline-tables-only -Wl,--no-gc-sections
                    "-Wl,--whole-archive,$<TARGET_FILE:lc_kernel>,--no-whole-archive")
            endif()
        endif()
    endforeach()
endif()
