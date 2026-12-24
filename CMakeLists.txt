cmake_minimum_required(VERSION 3.28)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_OSX_DEPLOYMENT_TARGET 11.0 CACHE STRING "Build for 10.14")
set(CMAKE_POSITION_INDEPENDENT_CODE ON)


project(six-sines VERSION 1.2.0 LANGUAGES C CXX)
set(PRODUCT_NAME "Six Sines")


option(USE_SANITIZER "Build and link with ASAN" FALSE)
option(COPY_AFTER_BUILD "Will copy after build" TRUE)
option(BUILD_SINGLE_ONLY "Only build the one plugin - no seven sines out" FALSE)
set(SIX_SINES_FORCE_ENGINE_RATE "" CACHE STRING "Ignore the patch engine rate and run at 2X or 1X the host rate")

if (CMAKE_SYSTEM_PROCESSOR MATCHES "^wasm")
    set(SIX_SINES_WASM TRUE)
else()
    set(SIX_SINES_WASM FALSE)
endif()
if (SIX_SINES_WASM)
    set(SIX_SINES_GUI_DEFAULT FALSE)
else()
    set(SIX_SINES_GUI_DEFAULT TRUE)
endif()
option(SIX_SINES_BUILD_GUI "Build the JUCE editor into the plugin" ${SIX_SINES_GUI_DEFAULT})
# MTS-ESP talks to a master through a shared library that doesn't exist in wasm
option(SIX_SINES_USE_MTS_ESP "Build with MTS-ESP microtuning support" ${SIX_SINES_GUI_DEFAULT})
if (SIX_SINES_BUILD_GUI AND NOT SIX_SINES_USE_MTS_ESP)
    message(FATAL_ERROR "The editor needs MTS-ESP; turn SIX_SINES_USE_MTS_ESP on")
endif()

include(cmake/compile-options.cmake)

if (SIX_SINES_WASM)
    # Applied to every target (libs included). The DSP uses try/catch (std::filesystem, preset and
    # settings parsing), so build with wasm exceptions in the standard (exnref) encoding; LLVM still
    # defaults to the legacy encoding, which Wasmtime rejects. No -ffast-math, no relaxed SIMD.
    # These go into CMAKE_<LANG>_FLAGS rather than add_compile_options so that configure checks
    # (sst-plugininfra's std::filesystem probe) build in the same exception mode and link the eh
    # variant of libc++; otherwise the probe fails on __cxa_throw and falls back to ghc::filesystem.
    string(APPEND CMAKE_C_FLAGS " -msimd128 -ffp-contract=off")
    string(APPEND CMAKE_CXX_FLAGS " -msimd128 -ffp-contract=off -fwasm-exceptions -mllvm -wasm-use-legacy-eh=false")
    # clang runs any wasm-opt it finds in PATH: the module must not depend on that
    string(APPEND CMAKE_EXE_LINKER_FLAGS " -fwasm-exceptions -lunwind --no-wasm-opt")
    add_compile_options(-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.)
    # DWARF for the debug copy of the module (six-sines_debug/module.wasm); -g doesn't change codegen,
    # and the bundle's module is stripped after the link.
    add_compile_options(-g)
    # simde picks _Float16 for any non-Emscripten clang target off x86 (simde-f16.h), which wasm32
    # doesn't support.
    add_compile_definitions(SIMDE_FLOAT16_API=SIMDE_FLOAT16_API_PORTABLE)
endif()

## New version
include(libs/sst/sst-plugininfra/cmake/git-version-functions.cmake)
version_from_versionfile_or_git()
message(STATUS "DISPLAY_VERSION=${GIT_IMPLIED_DISPLAY_VERSION}; COMMIT_HASH=${GIT_COMMIT_HASH}; BRANCH=${GIT_BRANCH}")


include(cmake/CmakeRC.cmake)
file(GLOB_RECURSE PATCHES  "resources/factory_patches/*.sxsnp")
if (NOT SIX_SINES_WASM)
    cmrc_add_resource_library(${PROJECT_NAME}-patches NAMESPACE sixsines_patches ${PATCHES})
endif()

if (SIX_SINES_BUILD_GUI)
    file(GLOB THEMES "resources/factory_themes/*.sixtheme")
    cmrc_add_resource_library(${PROJECT_NAME}-themes NAMESPACE sixsines_themes ${THEMES})

    file(GLOB FONTS
            "resources/fonts/Manrope/static/*.ttf"
            "resources/fonts/Anonymous_Pro/*.ttf")
    # The fonts library also carries the about-screen assets (icon + acknowledgements)
    # so we don't need a separate cmrc target for two files.
    cmrc_add_resource_library(${PROJECT_NAME}-fonts NAMESPACE sixsines_fonts
            ${FONTS}
            resources/icon/SixSinesIcon.png
            doc/ack.md)
endif()

set(JUCE_PATH "${CMAKE_SOURCE_DIR}/libs/JUCE")
add_subdirectory(libs)
if (SIX_SINES_WASM)
    # The bundle is published: no folders, host name or time of the machine that built it
    set(VERSION_FILE "${CMAKE_BINARY_DIR}/geninclude/version_information.cpp")
    file(READ "${VERSION_FILE}" VERSION_TEXT)
    string(REGEX REPLACE "::(build_date|build_time|build_host|cmake_binary_dir|cmake_install_prefix){\"[^\"]*\"}"
        "::\\1{\"\"}" VERSION_TEXT "${VERSION_TEXT}")
    string(REGEX REPLACE "::cmake_source_dir{\"[^\"]*\"}" "::cmake_source_dir{\".\"}" VERSION_TEXT "${VERSION_TEXT}")
    file(WRITE "${VERSION_FILE}" "${VERSION_TEXT}")
endif()

if (SIX_SINES_WASM)
    # sst-plugininfra treats every non-Windows, non-Apple platform as Linux. Swap its Linux path and
    # platform sources (dladdr, backtrace, $HOME) for WASI versions and drop libdl.
    set_property(TARGET sst-plugininfra PROPERTY SOURCES
            ${CMAKE_BINARY_DIR}/gen/paths_subst.cpp
            ${CMAKE_SOURCE_DIR}/libs/sst/sst-plugininfra/src/cpufeatures.cpp
            ${CMAKE_SOURCE_DIR}/src/wasm/plugininfra-wasi.cpp)
    get_target_property(SSTPI_LINK sst-plugininfra INTERFACE_LINK_LIBRARIES)
    list(REMOVE_ITEM SSTPI_LINK dl)
    set_property(TARGET sst-plugininfra PROPERTY INTERFACE_LINK_LIBRARIES ${SSTPI_LINK})
    get_target_property(SSTPI_LINK sst-plugininfra LINK_LIBRARIES)
    list(REMOVE_ITEM SSTPI_LINK dl)
    set_property(TARGET sst-plugininfra PROPERTY LINK_LIBRARIES ${SSTPI_LINK})
endif()

add_library(${PROJECT_NAME}-impl STATIC
        src/clap/six-sines-clap.cpp
        src/clap/six-sines-clap-entry-impl.cpp
        src/clap/preset-discovery-impl.cpp

        src/presets/preset-manager.cpp

        src/dsp/sintable.cpp
        src/dsp/wavetable_build.cpp
        src/dsp/wavetable_io.cpp

        src/synth/synth.cpp
        src/synth/voice.cpp
        src/synth/patch.cpp
        src/synth/mod_matrix.cpp
        src/synth/macro_usage.cpp
)

if (SIX_SINES_BUILD_GUI)
    target_sources(${PROJECT_NAME}-impl PRIVATE
        src/ui/six-sines-editor.cpp
        src/ui/about-screen.cpp
        src/ui/spectrum-analyzer.cpp

        src/ui/clipboard.cpp
        src/ui/main-panel.cpp
        src/ui/main-sub-panel.cpp
        src/ui/matrix-panel.cpp
        src/ui/matrix-sub-panel.cpp
        src/ui/self-sub-panel.cpp
        src/ui/mixer-panel.cpp
        src/ui/mixer-sub-panel.cpp
        src/ui/source-panel.cpp
        src/ui/source-sub-panel.cpp
        src/ui/segmented-ratio-editor.cpp
        src/ui/macro-panel.cpp
        src/ui/macro-sub-panel.cpp
        src/ui/finetune-sub-panel.cpp
        src/ui/mainpan-sub-panel.cpp
        src/ui/playmode-sub-panel.cpp
        src/ui/settings-panel.cpp

        src/presets/ui-theme-manager.cpp
    )
    target_compile_definitions(${PROJECT_NAME}-impl PUBLIC SIX_SINES_HAS_GUI=1)
else()
    target_compile_definitions(${PROJECT_NAME}-impl PUBLIC SIX_SINES_HAS_GUI=0)
endif()
target_include_directories(${PROJECT_NAME}-impl PUBLIC src)
target_compile_definitions(${PROJECT_NAME}-impl PRIVATE
        PRODUCT_NAME="${PRODUCT_NAME}"
)

if (${BUILD_SINGLE_ONLY})
    message(STATUS "Building single plugin version only")
    target_compile_definitions(${PROJECT_NAME}-impl PRIVATE
            CLAP_PLUGIN_COUNT=1
    )
endif()

if (SIX_SINES_FORCE_ENGINE_RATE STREQUAL "2X")
    message(STATUS "Forcing the engine rate to 2x the host rate")
    target_compile_definitions(${PROJECT_NAME}-impl PUBLIC SIX_SINES_FORCE_ENGINE_RATE_2X=1)
elseif (SIX_SINES_FORCE_ENGINE_RATE STREQUAL "1X")
    message(STATUS "Forcing the engine rate to 1x the host rate")
    target_compile_definitions(${PROJECT_NAME}-impl PUBLIC SIX_SINES_FORCE_ENGINE_RATE_1X=1)
elseif (NOT SIX_SINES_FORCE_ENGINE_RATE STREQUAL "")
    message(FATAL_ERROR "SIX_SINES_FORCE_ENGINE_RATE must be empty, 2X or 1X")
endif()

if (WIN32)
    message(STATUS "Activating wchar presets")
    target_compile_definitions(${PROJECT_NAME}-impl PUBLIC USE_WCHAR_PRESET=1)
endif()

target_link_libraries(${PROJECT_NAME}-impl PUBLIC
        clap
)
target_link_libraries(${PROJECT_NAME}-impl PUBLIC  # PW change to public since we now have tests
        simde
        clap-helpers clap-wrapper-extensions
        fmt-header-only
        sst-basic-blocks sst-voicemanager sst-cpputils
        sst-plugininfra
        sst-plugininfra::filesystem
        sst-plugininfra::tinyxml
        sst-plugininfra::strnatcmp
        sst-plugininfra::patchbase
        sst-plugininfra::miniz
        pffft
        sst-plugininfra::version_information
        sst-filters
        samplerate
)
if (NOT SIX_SINES_WASM)
    target_link_libraries(${PROJECT_NAME}-impl PUBLIC ${PROJECT_NAME}-patches)
endif()

if (SIX_SINES_USE_MTS_ESP)
    target_link_libraries(${PROJECT_NAME}-impl PUBLIC mts-esp-client)
    target_compile_definitions(${PROJECT_NAME}-impl PUBLIC SIX_SINES_HAS_MTS_ESP=1)
else()
    target_compile_definitions(${PROJECT_NAME}-impl PUBLIC SIX_SINES_HAS_MTS_ESP=0)
endif()

if (SIX_SINES_BUILD_GUI)
    target_link_libraries(${PROJECT_NAME}-impl PUBLIC
            sst-jucegui
            sst::clap_juce_shim sst::clap_juce_shim_headers
            juce::juce_dsp
            ${PROJECT_NAME}-themes
            ${PROJECT_NAME}-fonts
    )
else()
    # The preset manager uses the header-only, JUCE-free sst::jucegui::data types
    target_include_directories(${PROJECT_NAME}-impl PUBLIC libs/sst/sst-jucegui/include)
endif()

target_compile_definitions(clap-wrapper-compile-options-public INTERFACE CLAP_WRAPPER_LOGLEVEL=0)

if (SIX_SINES_WASM)
    # clap-wrapper's shared_prologue sets ANY_WASM_TOOLCHAIN with PARENT_SCOPE, which only reaches
    # libs/, not this directory where make_clapfirst_plugins runs.
    set(ANY_WASM_TOOLCHAIN 1)
    set(SIX_SINES_FORMATS WCLAP)
    set(SIX_SINES_OUTPUT_NAME "${PROJECT_NAME}")

    # Files copied next to module.wasm in the .wclap bundle. clap-wrapper only makes the
    # <name>.wclap/ folder (and a .tar.gz of it) when a RESOURCE_DIRECTORY is given; without one it
    # writes a flat <name>.wclap.wasm.
    set(SIX_SINES_WCLAP_RESOURCES ${CMAKE_BINARY_DIR}/wclap-resources)
    configure_file(LICENSE.md ${SIX_SINES_WCLAP_RESOURCES}/LICENSE.md COPYONLY)
    configure_file(resources/LICENSE_GPL3 ${SIX_SINES_WCLAP_RESOURCES}/LICENSE_GPL3 COPYONLY)
    # The factory patches (11 MB of XML) ship as files in the bundle instead of being compiled into
    # module.wasm with cmrc; the preset manager reads them from the bundle preopen.
    file(REMOVE_RECURSE ${SIX_SINES_WCLAP_RESOURCES}/factory_patches)
    file(COPY resources/factory_patches DESTINATION ${SIX_SINES_WCLAP_RESOURCES}
            FILES_MATCHING PATTERN "*.sxsnp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PATCHES})
    target_compile_definitions(${PROJECT_NAME}-impl PRIVATE
            SIX_SINES_FACTORY_PATCHES_DIR="/plugin.wclap/factory_patches")

    # The editor runs in the page: wclap/ builds it (ui.wasm), src/wasm/web-editor.h connects it to the engine
    set(CIRCUIT_FORGE "${CMAKE_SOURCE_DIR}/../circuit-forge" CACHE PATH "circuit-forge checkout, for the web editor")
    if (EXISTS "${CIRCUIT_FORGE}/modules/wclap_juce/protocol.h")
        target_include_directories(${PROJECT_NAME}-impl PRIVATE "${CIRCUIT_FORGE}/modules")
        target_compile_definitions(${PROJECT_NAME}-impl PRIVATE SIX_SINES_WEB_EDITOR=1)
    else()
        message(WARNING "No circuit-forge at ${CIRCUIT_FORGE}: building without the editor")
    endif()
    set(SIX_SINES_EXTRA_C1ST_ARGS RESOURCE_DIRECTORY ${SIX_SINES_WCLAP_RESOURCES})
else()
    set(SIX_SINES_FORMATS CLAP VST3 AUV2)
    set(SIX_SINES_OUTPUT_NAME "${PRODUCT_NAME}")
    set(SIX_SINES_EXTRA_C1ST_ARGS "")
endif()

make_clapfirst_plugins(
        TARGET_NAME ${PROJECT_NAME}
        IMPL_TARGET ${PROJECT_NAME}-impl

        OUTPUT_NAME "${SIX_SINES_OUTPUT_NAME}"

        ENTRY_SOURCE src/clap/six-sines-clap-entry.cpp

        BUNDLE_IDENTIFER "org.baconpaul.six-sines"
        BUNDLE_VERSION ${PROJECT_VERSION}

        COPY_AFTER_BUILD ${COPY_AFTER_BUILD}

        PLUGIN_FORMATS ${SIX_SINES_FORMATS}
        ${SIX_SINES_EXTRA_C1ST_ARGS}

        ASSET_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${PROJECT_NAME}_assets

        WINDOWS_FOLDER_VST3 TRUE

        # You can add a target-per-standalone you want. Syntax here is
        #   target-postfix output-name clap-id
        # This allows you to make multiple standalones from a multi-plugin clap
        STANDALONE_CONFIGURATIONS
            standalone "${PRODUCT_NAME}" "org.baconpaul.six-sines"

        STANDALONE_MACOS_ICON "${CMAKE_SOURCE_DIR}/resources/installer_mac/SixSinesIcon.icns"
        STANDALONE_WINDOWS_ICON "${CMAKE_SOURCE_DIR}/resources/icon/SixSinesIcon.ico"
)

if (SIX_SINES_WASM)
    # clap-wrapper's wasi-sdk path forces -fno-exceptions (PUBLIC) on the impl and wclap targets;
    # we build with wasm exceptions instead, so take it back out.
    foreach(tgt ${PROJECT_NAME}-impl ${PROJECT_NAME}_wclap)
        foreach(prop COMPILE_OPTIONS INTERFACE_COMPILE_OPTIONS)
            get_target_property(opts ${tgt} ${prop})
            if (opts)
                list(REMOVE_ITEM opts -fno-exceptions)
                set_property(TARGET ${tgt} PROPERTY ${prop} ${opts})
            endif()
        endforeach()
    endforeach()

    # clap-wrapper exports malloc and clap_entry but not free, and leaves the main stack at
    # wasm-ld's 64 KiB default (pthread stacks default to the same size). Memory import/export
    # and -pthread come from cmake/wasi-sdk-threads.cmake; max memory, the growable exported
    # table and the reactor model come from clap-wrapper.
    # With ASSET_OUTPUT_DIRECTORY clap-wrapper sets the output directory to <assets>/<name>.wclap
    # and the suffix to .wclap/module.wasm, which nests the bundle twice. Put it at
    # <assets>/six-sines.wclap/module.wasm.
    set_target_properties(${PROJECT_NAME}_wclap PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${PROJECT_NAME}_assets)

    # The thread-attach shim (threaded build only): lets a host run process() on its own instance, never waiting
    # for main-thread calls. The single-threaded build (cmake/wasi-sdk-single.cmake) has no shared memory to attach to.
    if (CMAKE_CXX_COMPILER_TARGET MATCHES "threads")
        enable_language(ASM)
        target_sources(${PROJECT_NAME}_wclap PRIVATE
                ${CMAKE_SOURCE_DIR}/src/wasm/thread-shim/thread-shim.c
                ${CMAKE_SOURCE_DIR}/src/wasm/thread-shim/attach.s)
    endif()

    # Release module without DWARF; the unstripped module goes to <build>/six-sines_debug/module.wasm.
    # clap-wrapper's own POST_BUILD packs the bundle before this runs, so pack it again (with the
    # stripped module, and six-sines.wclap/ as the top folder).
    find_program(SIX_SINES_LLVM_STRIP llvm-strip HINTS ${WASI_SDK_PREFIX}/bin NO_DEFAULT_PATH REQUIRED)
    set(SIX_SINES_ASSETS ${CMAKE_BINARY_DIR}/${PROJECT_NAME}_assets)
    add_custom_command(TARGET ${PROJECT_NAME}_wclap POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/${PROJECT_NAME}_debug
            COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:${PROJECT_NAME}_wclap>
                    ${CMAKE_BINARY_DIR}/${PROJECT_NAME}_debug/module.wasm
            COMMAND ${SIX_SINES_LLVM_STRIP} --strip-debug $<TARGET_FILE:${PROJECT_NAME}_wclap>
            COMMAND ${CMAKE_COMMAND} -E chdir ${SIX_SINES_ASSETS}
                    ${CMAKE_COMMAND} -E tar cz ${PROJECT_NAME}.wclap.tar.gz ${PROJECT_NAME}.wclap
            VERBATIM)

    target_link_options(${PROJECT_NAME}_wclap PRIVATE
            -Wl,--export=free
            -Wl,-z,stack-size=1048576
            -Wl,--max-memory=2147483648
    )
    return()
endif()

include(cmake/basic_installer_clapfirst.cmake)
set(SIXSINES_EXTRA_ZIP_NAME "" CACHE STRING "Appended to the installer zip name, e.g. -ubuntu24.04-arm64")

add_clapfirst_installer(
        INSTALLER_TARGET ${PROJECT_NAME}-installer
        ASSET_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${PROJECT_NAME}_assets
        INSTALLER_PREFIX "six-sines"
        EXTRA_ZIP_NAME "${SIXSINES_EXTRA_ZIP_NAME}"
        PRODUCT_NAME "${PRODUCT_NAME}"
        TARGETS
        ${PROJECT_NAME}_clap
        ${PROJECT_NAME}_vst3
        ${PROJECT_NAME}_auv2
        ${PROJECT_NAME}_standalone
)

add_subdirectory(tests EXCLUDE_FROM_ALL)





