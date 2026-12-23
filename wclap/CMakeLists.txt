# The editor of the WCLAP build: ui/ui.js + ui.wasm, upstream's SixSinesEditor against an engine that never processes
# audio. module.wasm comes from the top-level CMakeLists.txt. Configure with emcmake.
cmake_minimum_required(VERSION 3.25)
project(six-sines-editor VERSION 1.2.0 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
get_filename_component(SIX "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(LIBS "${SIX}/libs")
set(CIRCUIT_FORGE "${SIX}/../circuit-forge" CACHE PATH "circuit-forge checkout")
set(CIRCUIT_FORGE_CLAP "${LIBS}/clap-libs/clap/include" CACHE PATH "CLAP include directory")
set(CIRCUIT_FORGE_JUCE_DEFINITIONS
    JucePlugin_Name="Six Sines" JucePlugin_Desc="Six Sines" JucePlugin_Manufacturer="BaconPaul"
    JucePlugin_VersionString="${PROJECT_VERSION}" JucePlugin_IsSynth=1 JucePlugin_WantsMidiInput=1
    JucePlugin_ProducesMidiOutput=0 JucePlugin_IsMidiEffect=0 JucePlugin_EditorRequiresKeyboardFocus=1)
include("${CIRCUIT_FORGE}/cmake/circuit-forge-juce.cmake")
if(NOT CIRCUIT_FORGE_VARIANT STREQUAL "editor")
    message(FATAL_ERROR "This builds the editor only: configure with emcmake")
endif()

execute_process(COMMAND git rev-parse --short HEAD WORKING_DIRECTORY "${SIX}"
    OUTPUT_VARIABLE COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE)

# --- resources, as upstream embeds them -------------------------------------------------------------------------
include("${SIX}/cmake/CmakeRC.cmake")
file(GLOB_RECURSE PATCHES "${SIX}/resources/factory_patches/*.sxsnp")
file(GLOB THEMES "${SIX}/resources/factory_themes/*.sixtheme")
file(GLOB FONTS "${SIX}/resources/fonts/Manrope/static/*.ttf" "${SIX}/resources/fonts/Anonymous_Pro/*.ttf")
file(GLOB GLYPHS "${LIBS}/sst/sst-jucegui/res/glyphs/*.svg")
cmrc_add_resource_library(six-sines-patches NAMESPACE sixsines_patches WHENCE "${SIX}" ${PATCHES})
cmrc_add_resource_library(six-sines-themes NAMESPACE sixsines_themes WHENCE "${SIX}" ${THEMES})
cmrc_add_resource_library(six-sines-fonts NAMESPACE sixsines_fonts WHENCE "${SIX}"
    ${FONTS} "${SIX}/resources/icon/SixSinesIcon.png" "${SIX}/doc/ack.md")
cmrc_add_resource_library(sst-jucegui-resources NAMESPACE sst::jucegui::resources
    WHENCE "${LIBS}/sst/sst-jucegui" ${GLYPHS})
set(RESOURCES six-sines-patches six-sines-themes six-sines-fonts sst-jucegui-resources)
foreach(target ${RESOURCES})
    target_compile_options(${target} PRIVATE ${CIRCUIT_FORGE_COMPILE_OPTIONS})
endforeach()
# JUCE's own widgets (menus, alerts)
circuit_forge_binary_data(WEB_FONTS WebFonts
    "${CIRCUIT_FORGE}/.toolchains/fonts/DejaVuSans.ttf" "${CIRCUIT_FORGE}/.toolchains/fonts/DejaVuSans-Bold.ttf")

# --- the editor -------------------------------------------------------------------------------------------------
set(INFRA "${LIBS}/sst/sst-plugininfra/libs")
file(GLOB ENGINE "${SIX}/src/dsp/*.cpp" "${SIX}/src/synth/*.cpp")
file(GLOB UI "${SIX}/src/ui/*.cpp" "${SIX}/src/presets/*.cpp")
file(GLOB_RECURSE JUCEGUI "${LIBS}/sst/sst-jucegui/src/*.cpp")
file(GLOB SAMPLERATE "${LIBS}/libsamplerate/src/*.c")
set_source_files_properties(${SAMPLERATE} PROPERTIES COMPILE_DEFINITIONS
    "HAVE_STDBOOL_H=1;PACKAGE=\"libsamplerate\";VERSION=\"0.2.2\";ENABLE_SINC_BEST_CONVERTER=1;ENABLE_SINC_MEDIUM_CONVERTER=1;ENABLE_SINC_FAST_CONVERTER=1")

add_executable(six_sines_editor editor.cpp version_information.cpp plugininfra_web.cpp ${WEB_FONTS}
    ${ENGINE} ${UI} ${JUCEGUI} ${SAMPLERATE}
    "${LIBS}/sst/sst-jucegui/src/sst/jucegui/markdown/md4c/md4c.c"
    "${LIBS}/sst/sst-clap-helpers/src/sst/clap_juce_shim/menu_helper.cpp"
    "${INFRA}/tinyxml/src/tinystr.cpp" "${INFRA}/tinyxml/src/tinyxml.cpp"
    "${INFRA}/tinyxml/src/tinyxmlerror.cpp" "${INFRA}/tinyxml/src/tinyxmlparser.cpp"
    "${INFRA}/strnatcmp/strnatcmp.cpp"
    "${INFRA}/miniz/miniz.c" "${INFRA}/miniz/miniz_tdef.c" "${INFRA}/miniz/miniz_tinfl.c" "${INFRA}/miniz/miniz_zip.c"
    "${LIBS}/pffft/pffft.c"
    "${LIBS}/MTS-ESP/Client/libMTSClient.cpp")
target_include_directories(six_sines_editor PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/shim" "${CMAKE_CURRENT_BINARY_DIR}/generated" "${SIX}/src"
    "${LIBS}/sst/sst-basic-blocks/include" "${LIBS}/sst/sst-cpputils/include" "${LIBS}/sst/sst-filters/include"
    "${LIBS}/sst/sst-voicemanager/include" "${LIBS}/sst/sst-plugininfra/include"
    "${LIBS}/sst/sst-jucegui/include" "${LIBS}/sst/sst-jucegui/src" "${LIBS}/sst/sst-clap-helpers/include"
    "${INFRA}/tinyxml/include" "${INFRA}/tinyxml/include/tinyxml" "${INFRA}/strnatcmp" "${INFRA}/miniz"
    "${INFRA}/filesystem/ghc-filesystem/include"
    "${LIBS}/clap-libs/clap-helpers/include" "${LIBS}/clap-libs/clap-wrapper/include" "${LIBS}/fmt/include" "${LIBS}/simde"
    "${LIBS}/libsamplerate/include" "${LIBS}/pffft" "${LIBS}/MTS-ESP/Client")
target_compile_definitions(six_sines_editor PRIVATE
    PRODUCT_NAME="Six Sines" SIXSINES_NO_THREADS=1 SIXSINES_WEB_COMMIT="${COMMIT}" SIX_SINES_HAS_GUI=1
    SIX_SINES_HAS_MTS_ESP=1 FMT_HEADER_ONLY=1 SIMDE_ENABLE_NATIVE_ALIASES=1
    SST_PLUGININFRA_HAS_VERSION_INFORMATION=1 SST_PLUGININFRA_PATCHBASE=1 TIXML_USE_STL=1 SST_COMMAND_CTRL_SAME_KEY=1)
target_compile_options(six_sines_editor PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-char8_t> -w
    "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include cstdlib>") # sst-jucegui uses std::atof without its header
target_link_libraries(six_sines_editor PRIVATE circuit_forge_juce ${RESOURCES})
circuit_forge_editor(six_sines_editor BUNDLE "${CMAKE_BINARY_DIR}/six-sines.wclap" PAGE "${CMAKE_CURRENT_LIST_DIR}/index.html")
