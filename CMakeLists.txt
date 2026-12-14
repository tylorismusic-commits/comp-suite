cmake_minimum_required(VERSION 3.16)
# The wrappers take their bundle version from PROJECT_VERSION and the plug-in
# reports src/version.hpp, so read the header here and keep one source of
# truth.  A hard-coded project version left the AU/VST3 announcing the previous
# release after a bump, which is also what makes a host keep its cached copy.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/src/version.hpp" _suite_version_line
     REGEX "(kVersion[ \t]*=[ \t]*\"|_VERSION[ \t]+\")")
string(REGEX MATCH "([0-9]+)\\.([0-9]+)\\.([0-9]+)" _suite_version
       "${_suite_version_line}")
if(NOT _suite_version)
  message(FATAL_ERROR "could not read the version from src/version.hpp")
endif()
project(comp_suite VERSION ${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3} LANGUAGES CXX)


set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
include(GNUInstallDirs)

# Shared header-only DSP (ADAA, biquad, envelope, oversampling, dynamics).
set(HEARTH_DSP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/hearth-dsp"
    CACHE PATH "Path to the hearth-dsp checkout")
if(NOT EXISTS "${HEARTH_DSP_DIR}/include/hdsp/hdsp.hpp")
  message(FATAL_ERROR "hearth-dsp not found at ${HEARTH_DSP_DIR}")
endif()
include_directories("${HEARTH_DSP_DIR}/include")

enable_testing()

set(CLAP_DIR "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}/clap"
    CACHE PATH "Directory where CLAP bundles are installed")
# The LV2 default search path does not include ~/.local/lib/lv2, so the
# prefix-relative default is only correct for system installs.  For a
# per-user install pass -DLV2_DIR=~/.lv2.
set(LV2_DIR "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}/lv2"
    CACHE PATH "Directory where the LV2 bundle is installed")

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)

# Hosts load every plug-in with global scope; without hidden visibility the
# dynamic linker can bind this plug-in's symbols to another Suite plug-in's.
function(suite_hide_symbols target)
  set_target_properties(${target} PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES)
endfunction()
if(NOT APPLE)
  pkg_check_modules(LV2 REQUIRED IMPORTED_TARGET lv2)
endif()
pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
pkg_check_modules(FREETYPE REQUIRED IMPORTED_TARGET freetype2)
# The editor hosts are X11 today.  macOS builds the portable subset (DSP,
# panel, tests, tools) until a Cocoa view lands, so X11 stays optional.
option(SUITE_NO_X11 "Skip X11 editor targets (portable subset)" OFF)
if(APPLE OR SUITE_NO_X11)
  set(SUITE_X11 OFF)
else()
  pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11)
  set(SUITE_X11 ON)
endif()

set(COMP_UI_SOURCES src/ui/panel.cpp)

set(COMP_RESOURCE_FILES
  "${CMAKE_SOURCE_DIR}/assets/fonts/Jost-ExtraBold.ttf"
  "${CMAKE_SOURCE_DIR}/assets/fonts/OFL.txt")

# ---------------------------------------------------------------------------
# CLAP plugin: six models, one cairo editor (X11 on Linux, Cocoa on macOS).
# ---------------------------------------------------------------------------
if(APPLE)
enable_language(OBJCXX)
add_library(comp_suite MODULE
  src/clap/comp_suite_clap.cpp
  ${COMP_UI_SOURCES}
  src/ui/cocoa_view.mm)
target_include_directories(comp_suite PRIVATE
  "${CMAKE_SOURCE_DIR}/src"
  "${CMAKE_SOURCE_DIR}/third_party/clap/include"
  ${CAIRO_INCLUDE_DIRS})
target_compile_definitions(comp_suite PRIVATE SUITE_MACOS_COCOA=1)
target_compile_options(comp_suite PRIVATE -fobjc-arc)
target_link_libraries(comp_suite PRIVATE
  PkgConfig::CAIRO PkgConfig::FREETYPE
  "-framework Cocoa" "-framework CoreGraphics" "-framework QuartzCore"
  Threads::Threads ${CMAKE_DL_LIBS})
target_compile_features(comp_suite PRIVATE cxx_std_17)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(comp_suite PRIVATE -Wall -Wextra -fvisibility=hidden)
endif()
set_target_properties(comp_suite PROPERTIES
  PREFIX ""
  OUTPUT_NAME "CompSuite"
  SUFFIX ".dylib"
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/macos")

set(COMP_CLAP_BUNDLE "${CMAKE_BINARY_DIR}/clap/CompSuite.clap")
find_program(DYLIBBUNDLER dylibbundler)
add_custom_target(comp_suite_bundle ALL
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${COMP_CLAP_BUNDLE}"
  COMMAND ${CMAKE_COMMAND} -E make_directory
          "${COMP_CLAP_BUNDLE}/Contents/MacOS"
  COMMAND ${CMAKE_COMMAND} -E copy
          "$<TARGET_FILE:comp_suite>"
          "${COMP_CLAP_BUNDLE}/Contents/MacOS/CompSuite"
  COMMAND ${CMAKE_COMMAND} -E copy
          "${CMAKE_SOURCE_DIR}/packaging/macos/Info.plist"
          "${COMP_CLAP_BUNDLE}/Contents/Info.plist"
  COMMAND ${CMAKE_COMMAND} -E make_directory
          "${COMP_CLAP_BUNDLE}/Contents/Resources/CompSuite.resources"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${COMP_RESOURCE_FILES}
          "${COMP_CLAP_BUNDLE}/Contents/Resources/CompSuite.resources/"
  DEPENDS comp_suite ${COMP_RESOURCE_FILES})
if(DYLIBBUNDLER)
  add_custom_command(TARGET comp_suite_bundle POST_BUILD
    COMMAND "${DYLIBBUNDLER}" -od -b
            -x "${COMP_CLAP_BUNDLE}/Contents/MacOS/CompSuite"
            -d "${COMP_CLAP_BUNDLE}/Contents/Frameworks"
            -p "@loader_path/../Frameworks")
endif()
# ---------------------------------------------------------------------------
# VST3 and AUv2 projections of the same CLAP (clap-wrapper)
#
# Both wrappers load the .clap we just built from their own Contents/PlugIns,
# so the bundles stay self-contained: no copy of the plug-in has to be
# installed for the wrapper to work.
# ---------------------------------------------------------------------------
set(CLAP_WRAPPER_DOWNLOAD_DEPENDENCIES ON)
add_subdirectory(third_party/clap-wrapper EXCLUDE_FROM_ALL)

set(COMP_VST3_BUNDLE "${CMAKE_BINARY_DIR}/vst3/CompSuite.vst3")
set(COMP_AUV2_BUNDLE "${CMAKE_BINARY_DIR}/au/CompSuite.component")

add_library(comp_suite_vst3 MODULE)
add_dependencies(comp_suite_vst3 comp_suite_bundle)
target_add_vst3_wrapper(TARGET comp_suite_vst3
  OUTPUT_NAME "CompSuite"
  BUNDLE_IDENTIFIER "com.tylorismusic.compsuite"
  BUNDLE_VERSION "${PROJECT_VERSION}"
  ASSET_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/vst3"
  MACOS_EMBEDDED_CLAP_LOCATION "${COMP_CLAP_BUNDLE}")

add_library(comp_suite_auv2 MODULE)
add_dependencies(comp_suite_auv2 comp_suite_bundle)
target_add_auv2_wrapper(TARGET comp_suite_auv2
  OUTPUT_NAME "CompSuite"
  BUNDLE_IDENTIFIER "com.tylorismusic.compsuite"
  BUNDLE_VERSION "${PROJECT_VERSION}"
  MANUFACTURER_NAME "tylorismusic"
  MANUFACTURER_CODE "Tylr"
  SUBTYPE_CODE "CsSu"
  INSTRUMENT_TYPE "aufx"
  MACOS_EMBEDDED_CLAP_LOCATION "${COMP_CLAP_BUNDLE}")
# The AUv2 build helper loads the CLAP bundle to read its metadata, and
# clap-wrapper only orders it after the CLAP library -- not after our bundle
# target, whose POST_BUILD runs dylibbundler over the same bundle.  Without
# this the helper can dlopen a bundle that is being rewritten (SIGSEGV).
add_dependencies(comp_suite_auv2-build-helper comp_suite_bundle)
set_target_properties(comp_suite_auv2 PROPERTIES
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/au")

# The wrapper generates Contents/Info.plist with its AudioComponents entry at
# build time and copies it PRE_BUILD, but CMake writes its own default bundle
# plist when the wrapper links -- and only then.  A build where the CLAP
# changed but the wrapper did not relink kept whatever plist happened to be
# there, which is how a component ends up registered nowhere.  An always-run
# target installs the generated plist after every build; the signing targets
# depend on it, so the signature covers it.
add_custom_target(comp_suite_auv2_plist ALL
  COMMAND ${CMAKE_COMMAND} -E copy
          "${CMAKE_BINARY_DIR}/comp_suite_auv2-build-helper-output/auv2_Info.plist"
          "$<TARGET_BUNDLE_DIR:comp_suite_auv2>/Contents/Info.plist"
  COMMENT "Installing the generated AUv2 Info.plist"
  DEPENDS comp_suite_auv2)

# Embedding the CLAP happens PRE_BUILD, which invalidates any signature the
# wrapper had, so re-sign the finished bundles.
find_program(CODESIGN codesign)
if(CODESIGN)
  add_custom_target(comp_suite_vst3_sign ALL
    COMMAND "${CODESIGN}" --force --deep --sign - "${COMP_VST3_BUNDLE}"
    COMMENT "Ad-hoc signing ${COMP_VST3_BUNDLE}"
    DEPENDS comp_suite_vst3
    VERBATIM)
  add_custom_target(comp_suite_auv2_sign ALL
    COMMAND "${CODESIGN}" --force --deep --sign - "${COMP_AUV2_BUNDLE}"
    COMMENT "Ad-hoc signing ${COMP_AUV2_BUNDLE}"
    DEPENDS comp_suite_auv2
    VERBATIM)
  add_dependencies(comp_suite_auv2_sign comp_suite_auv2_plist)

# clap-wrapper embeds the CLAP and reads its metadata in PRE_BUILD steps, and
# add_dependencies only *orders* the build -- it does not re-link the wrapper
# when the CLAP changes.  A build that changed only the CLAP therefore kept the
# previously embedded copy: the .clap was new but the AU/VST3 still loaded the
# old plug-in (and reported the old version).  Touching a source that both
# wrappers compile forces a re-link, which re-runs the embed and the metadata
# helper.  The cost is one small compile and link per build.
file(WRITE "${CMAKE_BINARY_DIR}/wrapper_stamp.cpp" "// wrapper build stamp\n")
add_custom_target(comp_suite_wrapper_stamp ALL
  COMMAND ${CMAKE_COMMAND} -E touch "${CMAKE_BINARY_DIR}/wrapper_stamp.cpp"
  COMMENT "Stamping the wrapper rebuild")
foreach(_wrapper comp_suite_vst3 comp_suite_auv2)
  target_sources(${_wrapper} PRIVATE "${CMAKE_BINARY_DIR}/wrapper_stamp.cpp")
  add_dependencies(${_wrapper} comp_suite_wrapper_stamp)
endforeach()
endif()

install(DIRECTORY "${COMP_CLAP_BUNDLE}" DESTINATION "${CLAP_DIR}")
elseif(SUITE_X11)
add_library(comp_suite MODULE
  src/clap/comp_suite_clap.cpp
  ${COMP_UI_SOURCES})
target_include_directories(comp_suite PRIVATE
  "${CMAKE_SOURCE_DIR}/src"
  "${CMAKE_SOURCE_DIR}/third_party/clap/include")
target_link_libraries(comp_suite PRIVATE
  PkgConfig::CAIRO PkgConfig::FREETYPE PkgConfig::X11
  Threads::Threads ${CMAKE_DL_LIBS})
target_compile_features(comp_suite PRIVATE cxx_std_17)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(comp_suite PRIVATE -Wall -Wextra -fvisibility=hidden)
endif()
set_target_properties(comp_suite PROPERTIES
  PREFIX ""
  OUTPUT_NAME "CompSuite"
  SUFFIX ".clap"
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/clap")

add_custom_target(comp_suite_bundle ALL
  COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/clap/CompSuite.resources"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${COMP_RESOURCE_FILES}
          "${CMAKE_BINARY_DIR}/clap/CompSuite.resources/"
  DEPENDS comp_suite ${COMP_RESOURCE_FILES})

install(TARGETS comp_suite LIBRARY DESTINATION "${CLAP_DIR}")
install(FILES ${COMP_RESOURCE_FILES}
        DESTINATION "${CLAP_DIR}/CompSuite.resources")
endif()  # APPLE / SUITE_X11

# ---------------------------------------------------------------------------
# Tests and tools
# ---------------------------------------------------------------------------
add_executable(comp_dsp_test test/test_dsp.cpp)
target_include_directories(comp_dsp_test PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_compile_features(comp_dsp_test PRIVATE cxx_std_17)
add_test(NAME comp_dsp COMMAND comp_dsp_test)

add_executable(comp_panel_test test/test_panel.cpp ${COMP_UI_SOURCES})
target_include_directories(comp_panel_test PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(comp_panel_test PRIVATE PkgConfig::CAIRO PkgConfig::FREETYPE)
target_compile_features(comp_panel_test PRIVATE cxx_std_17)
add_test(NAME comp_panel COMMAND comp_panel_test)

add_executable(comp_geometry_test test/test_geometry.cpp)
target_include_directories(comp_geometry_test PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(comp_geometry_test PRIVATE PkgConfig::CAIRO)
target_compile_features(comp_geometry_test PRIVATE cxx_std_17)
add_test(NAME comp_geometry COMMAND comp_geometry_test)

add_executable(comp_layout_test test/test_layout.cpp ${COMP_UI_SOURCES})
target_include_directories(comp_layout_test PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(comp_layout_test PRIVATE PkgConfig::CAIRO PkgConfig::FREETYPE)
target_compile_features(comp_layout_test PRIVATE cxx_std_17)
add_test(NAME comp_layout COMMAND comp_layout_test)

add_executable(comp_ui_preview test/ui_preview.cpp ${COMP_UI_SOURCES})
target_include_directories(comp_ui_preview PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(comp_ui_preview PRIVATE PkgConfig::CAIRO PkgConfig::FREETYPE)
target_compile_features(comp_ui_preview PRIVATE cxx_std_17)

if(SUITE_X11)
find_library(XTST_LIBRARY Xtst)
find_program(XVFB_RUN xvfb-run)
add_executable(comp_clap_host_test test/clap_host_test.cpp)
target_include_directories(comp_clap_host_test PRIVATE
  "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/third_party/clap/include")
target_link_libraries(comp_clap_host_test PRIVATE PkgConfig::X11 ${CMAKE_DL_LIBS})
if(XTST_LIBRARY)
  target_link_libraries(comp_clap_host_test PRIVATE ${XTST_LIBRARY})
else()
  message(WARNING "libXtst not found: the UI drag test will be skipped")
endif()
add_dependencies(comp_clap_host_test comp_suite_bundle)

# Insert peer (protocol v3): what Suite Control sees and can control.
add_executable(comp_peer_insert_test test/peer_insert_test.cpp)
target_include_directories(comp_peer_insert_test PRIVATE
  "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/third_party/clap/include")
target_link_libraries(comp_peer_insert_test PRIVATE ${CMAKE_DL_LIBS})
target_compile_features(comp_peer_insert_test PRIVATE cxx_std_17)
add_dependencies(comp_peer_insert_test comp_suite_bundle)
# The peer bus is a Linux shared-memory feature; on macOS the client is a
# no-op, so the test has nothing to map.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_test(NAME comp_peer_insert
    COMMAND comp_peer_insert_test "${CMAKE_BINARY_DIR}/clap/CompSuite.clap")
endif()
if(XVFB_RUN)
  add_test(NAME comp_clap_host
    COMMAND "${XVFB_RUN}" -a -s "-screen 0 1600x1000x24"
      "$<TARGET_FILE:comp_clap_host_test>" "${CMAKE_BINARY_DIR}/clap/CompSuite.clap")
else()
  add_test(NAME comp_clap_host
    COMMAND comp_clap_host_test "${CMAKE_BINARY_DIR}/clap/CompSuite.clap")
endif()
endif()  # SUITE_X11

add_executable(comp_offline_render tools/offline_render.cpp)
target_include_directories(comp_offline_render PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_compile_features(comp_offline_render PRIVATE cxx_std_17)

# ---------------------------------------------------------------------------
# Metadata generator: emits lv2/*.ttl from src/params.hpp and src/presets.hpp.
# The test fails if the committed TTL files are stale.
# ---------------------------------------------------------------------------
add_executable(comp_ttl_gen tools/gen_ttl.cpp)
target_include_directories(comp_ttl_gen PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_compile_features(comp_ttl_gen PRIVATE cxx_std_17)
add_test(NAME comp_ttl
  COMMAND comp_ttl_gen --check --root "${CMAKE_SOURCE_DIR}")

# Measures the factory presets and suggests drive values that hit their
# category's target gain reduction.  Development aid, not shipped.
add_executable(comp_retune_presets tools/retune_presets.cpp)
target_include_directories(comp_retune_presets PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_compile_features(comp_retune_presets PRIVATE cxx_std_17)

# ---------------------------------------------------------------------------
# LV2 build: same DSP and panel as the CLAP, exposed as an LV2 plugin + X11 UI.
# ---------------------------------------------------------------------------
pkg_check_modules(LILV QUIET IMPORTED_TARGET lilv-0)

set(LV2_BUNDLE_DIR "${CMAKE_BINARY_DIR}/lv2/comp-suite.lv2")

if(NOT APPLE)
add_library(comp_suite_lv2 MODULE src/comp_suite_lv2.cpp)
target_include_directories(comp_suite_lv2 PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(comp_suite_lv2 PRIVATE PkgConfig::LV2)
target_compile_features(comp_suite_lv2 PRIVATE cxx_std_17)
set_target_properties(comp_suite_lv2 PROPERTIES
  PREFIX ""
  OUTPUT_NAME "comp_suite"
  LIBRARY_OUTPUT_DIRECTORY "${LV2_BUNDLE_DIR}")
endif()

if(SUITE_X11)
add_library(comp_suite_lv2_ui MODULE src/ui/lv2_ui.cpp ${COMP_UI_SOURCES})
target_include_directories(comp_suite_lv2_ui PRIVATE
  "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/third_party/clap/include")
target_link_libraries(comp_suite_lv2_ui PRIVATE
  PkgConfig::CAIRO PkgConfig::FREETYPE PkgConfig::X11
  PkgConfig::LV2 Threads::Threads)
target_compile_features(comp_suite_lv2_ui PRIVATE cxx_std_17)
set_target_properties(comp_suite_lv2_ui PROPERTIES
  PREFIX ""
  OUTPUT_NAME "comp_suite_ui"
  LIBRARY_OUTPUT_DIRECTORY "${LV2_BUNDLE_DIR}")

add_custom_target(comp_suite_lv2_bundle ALL
  COMMAND ${CMAKE_COMMAND} -E make_directory "${LV2_BUNDLE_DIR}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_SOURCE_DIR}/lv2/manifest.ttl"
          "${CMAKE_SOURCE_DIR}/lv2/comp_suite.ttl"
          "${CMAKE_SOURCE_DIR}/lv2/presets.ttl"
          "${CMAKE_SOURCE_DIR}/assets/fonts/Jost-ExtraBold.ttf"
          "${CMAKE_SOURCE_DIR}/assets/fonts/OFL.txt"
          "${LV2_BUNDLE_DIR}/"
  DEPENDS comp_suite_lv2 comp_suite_lv2_ui)
endif()  # SUITE_X11

# Release tarball: both bundles, ready to drop into ~/.lv2 and ~/.clap.
if(SUITE_X11)
add_custom_target(dist
  COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/dist"
  COMMAND ${CMAKE_COMMAND} -E tar czf
          "${CMAKE_BINARY_DIR}/dist/comp-suite-${PROJECT_VERSION}-linux-x86_64.tar.gz"
          lv2/comp-suite.lv2 clap/CompSuite.clap clap/CompSuite.resources
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
  DEPENDS comp_suite_lv2_bundle comp_suite_bundle
  COMMENT "Packing comp-suite-${PROJECT_VERSION}")
endif()  # SUITE_X11

if(NOT APPLE)
  install(TARGETS comp_suite_lv2 LIBRARY DESTINATION "${LV2_DIR}/comp-suite.lv2")
endif()
if(SUITE_X11)
  install(TARGETS comp_suite_lv2_ui
          LIBRARY DESTINATION "${LV2_DIR}/comp-suite.lv2")
endif()
install(FILES
  lv2/manifest.ttl
  lv2/comp_suite.ttl
  lv2/presets.ttl
  assets/fonts/Jost-ExtraBold.ttf
  assets/fonts/OFL.txt
  DESTINATION "${LV2_DIR}/comp-suite.lv2")

if(LILV_FOUND AND SUITE_X11)
  add_executable(comp_lv2_host_test test/lv2_host_test.cpp)
  target_include_directories(comp_lv2_host_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src" ${PKG_CONFIG_LV2_INCLUDE_DIRS})
  target_link_libraries(comp_lv2_host_test PRIVATE PkgConfig::LILV)
  add_dependencies(comp_lv2_host_test comp_suite_lv2_bundle)
  add_test(NAME comp_lv2_host
    COMMAND comp_lv2_host_test "${LV2_BUNDLE_DIR}")
endif()

# The UI is loaded directly (no suil) so the test can drive the idle
# interface and the resize handshake itself.
if(SUITE_X11)
add_executable(comp_lv2_ui_host_test test/lv2_ui_host_test.cpp)
target_include_directories(comp_lv2_ui_host_test PRIVATE
  "${CMAKE_SOURCE_DIR}/src" ${PKG_CONFIG_LV2_INCLUDE_DIRS})
target_link_libraries(comp_lv2_ui_host_test PRIVATE
  PkgConfig::X11 ${CMAKE_DL_LIBS})
target_compile_features(comp_lv2_ui_host_test PRIVATE cxx_std_17)
add_dependencies(comp_lv2_ui_host_test comp_suite_lv2_bundle)
if(XVFB_RUN)
  add_test(NAME comp_lv2_ui_host
    COMMAND "${XVFB_RUN}" -a -s "-screen 0 1600x1000x24"
      "$<TARGET_FILE:comp_lv2_ui_host_test>" "${LV2_BUNDLE_DIR}")
else()
  add_test(NAME comp_lv2_ui_host
    COMMAND comp_lv2_ui_host_test "${LV2_BUNDLE_DIR}")
endif()
endif()  # SUITE_X11

# The LV2 targets are X11-only; asking for them on macOS is a configure error.
if(TARGET comp_suite)
  suite_hide_symbols(comp_suite)
endif()
if(TARGET comp_suite_lv2)
  suite_hide_symbols(comp_suite_lv2)
endif()
if(TARGET comp_suite_lv2_ui)
  suite_hide_symbols(comp_suite_lv2_ui)
endif()
