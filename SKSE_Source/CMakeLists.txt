cmake_minimum_required(VERSION 3.21)

project(FashionPolice VERSION 0.1.0 LANGUAGES CXX)

set(MOD_FOLDER_NAME "Fashion Police Dev")

if(DEFINED ENV{SKYRIM_MODS_FOLDER} AND IS_DIRECTORY "$ENV{SKYRIM_MODS_FOLDER}")
    set(OUTPUT_FOLDER "$ENV{SKYRIM_MODS_FOLDER}/${MOD_FOLDER_NAME}")
elseif(DEFINED SKYRIM_MODS_FOLDER AND IS_DIRECTORY "${SKYRIM_MODS_FOLDER}")
    set(OUTPUT_FOLDER "${SKYRIM_MODS_FOLDER}/${MOD_FOLDER_NAME}")
endif()

if(NOT DEFINED ENV{COMMONLIB_SSE_FOLDER} OR "$ENV{COMMONLIB_SSE_FOLDER}" STREQUAL "")
    message(FATAL_ERROR "Missing COMMONLIB_SSE_FOLDER environment variable (point to MIT FatelessAI/CommonLibVR)")
endif()
set(CommonLibPath "$ENV{COMMONLIB_SSE_FOLDER}")
if(EXISTS "${CommonLibPath}/COPYING.txt" OR EXISTS "${CommonLibPath}/COPYING")
    message(FATAL_ERROR "Refusing to link GPL CommonLib at '${CommonLibPath}'. Use MIT FatelessAI/CommonLibVR.")
endif()
set(CommonLibName "CommonLibSSE")
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)

add_subdirectory("${CommonLibPath}" ${CMAKE_CURRENT_BINARY_DIR}/_deps/clib-build EXCLUDE_FROM_ALL)
get_target_property(COMMONLIB_SRC_DIR CommonLibSSE SOURCE_DIR)
include("${COMMONLIB_SRC_DIR}/cmake/CommonLibSSE.cmake")
find_package(spdlog CONFIG REQUIRED)

# ============================================================================
# Dual-Mode FashionPolice-Core Integration
# (Private Source Dir vs. Prebuilt Opaque Static Library)
# ============================================================================
set(FASHION_POLICE_CORE_SOURCE_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/../../FashionPolice-Core"
    CACHE PATH "Optional path to private FashionPolice-Core repository"
)
option(FASHION_POLICE_FORCE_PREBUILT_CORE
    "Force linking prebuilt external/fashion_police_core static library even when FashionPolice-Core exists"
    OFF
)

if(NOT FASHION_POLICE_FORCE_PREBUILT_CORE AND EXISTS "${FASHION_POLICE_CORE_SOURCE_DIR}/CMakeLists.txt")
    message(STATUS "FashionPolice-Core: Building from private source at '${FASHION_POLICE_CORE_SOURCE_DIR}'")
    add_subdirectory(
        "${FASHION_POLICE_CORE_SOURCE_DIR}"
        "${CMAKE_CURRENT_BINARY_DIR}/_deps/fashion-police-core-build"
    )
else()
    set(_fp_prebuilt_core "${CMAKE_CURRENT_SOURCE_DIR}/external/fashion_police_core/lib/Release/fashion_police_core.lib")
    if(NOT EXISTS "${_fp_prebuilt_core}")
        message(FATAL_ERROR
            "FashionPolice-Core source not found at '${FASHION_POLICE_CORE_SOURCE_DIR}' and prebuilt static library missing at '${_fp_prebuilt_core}'."
        )
    endif()
    message(STATUS "FashionPolice-Core: Linking prebuilt static library 'external/fashion_police_core/lib/Release/fashion_police_core.lib'")

    add_library(fashion_police_core STATIC IMPORTED GLOBAL)
    set_target_properties(fashion_police_core PROPERTIES
        IMPORTED_LOCATION "${_fp_prebuilt_core}"
        INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/external/fashion_police_core/include"
    )
endif()

# ============================================================================
# SKSE runtime plugin DLL
# ============================================================================
file(GLOB PLUGIN_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/*.cpp"
)
set(SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/plugin.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/version.rc"
    ${PLUGIN_SOURCES}
)

add_commonlibsse_plugin(${PROJECT_NAME} SOURCES ${SOURCES})
target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_compile_options(${PROJECT_NAME} PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/arch:AVX2>
)
target_include_directories(${PROJECT_NAME} PRIVATE
    "${PROJECT_SOURCE_DIR}"
    "${PROJECT_SOURCE_DIR}/src"
    "${PROJECT_SOURCE_DIR}/include"
)
target_precompile_headers(${PROJECT_NAME} PRIVATE PCH.h)

target_link_libraries(${PROJECT_NAME} PRIVATE
    fashion_police_core
    CommonLibSSE::CommonLibSSE
    spdlog::spdlog
)

target_compile_definitions(${PROJECT_NAME} PRIVATE _SILENCE_STDEXT_ARR_ITERS_DEPRECATION_WARNING)

# Workaround for MSBuild 17.14 bug: create props file to override ATL_KeyFile
if(MSVC)
    set(PROPS_FILE "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.props")
    file(WRITE "${PROPS_FILE}" "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n")
    file(APPEND "${PROPS_FILE}" "<Project xmlns=\"http://schemas.microsoft.com/developer/msbuild/2003\">\n")
    file(APPEND "${PROPS_FILE}" "  <PropertyGroup>\n")
    file(APPEND "${PROPS_FILE}" "    <!-- Override ATL_KeyFile to empty to bypass MSBuild 17.14 bug -->\n")
    file(APPEND "${PROPS_FILE}" "    <ATL_KeyFile></ATL_KeyFile>\n")
    file(APPEND "${PROPS_FILE}" "  </PropertyGroup>\n")
    file(APPEND "${PROPS_FILE}" "</Project>\n")

    set_target_properties(${PROJECT_NAME} PROPERTIES VS_USER_PROPS "${PROJECT_NAME}.props")
endif()

if(MSVC)
    set_property(TARGET ${PROJECT_NAME} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

    if(TARGET ${CommonLibName})
        set_property(TARGET ${CommonLibName} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    endif()

    target_link_options(${PROJECT_NAME} PRIVATE
        /INCREMENTAL:NO
        /OPT:REF
        /OPT:ICF
        "/PDBALTPATH:%_PDB%"
    )
endif()

if(DEFINED OUTPUT_FOLDER)
    set(DLL_FOLDER "${OUTPUT_FOLDER}/SKSE/Plugins")
    message(STATUS "SKSE plugin output folder: ${DLL_FOLDER}")

    add_custom_command(
        TARGET "${PROJECT_NAME}"
        POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${DLL_FOLDER}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:${PROJECT_NAME}>" "${DLL_FOLDER}/$<TARGET_FILE_NAME:${PROJECT_NAME}>"
        VERBATIM
    )

    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        add_custom_command(
            TARGET "${PROJECT_NAME}"
            POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_PDB_FILE:${PROJECT_NAME}>"
                "${DLL_FOLDER}/$<TARGET_PDB_FILE_NAME:${PROJECT_NAME}>"
            VERBATIM
        )
    endif()
endif()
