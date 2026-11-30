cmake_minimum_required (VERSION 3.31)

set (target_name procrustestimbre)
set (target_version "0.1.0")

project (ProcrustesTimbre VERSION ${target_version} LANGUAGES C CXX)
if (APPLE)
    enable_language (OBJC OBJCXX)
endif ()

# No C++20 modules here, and scanning for them needs clang-scan-deps on Linux
set (CMAKE_CXX_SCAN_FOR_MODULES OFF)

# Off for release packaging, so building never touches the installed plugins
option (PROCRUSTES_INSTALL_PLUGINS "Install the plugins into the user's plugin folders after each build" ON)
option (PROCRUSTES_BUILD_TESTS "Build procrustes_tests, the math and DSP unit tests" ON)

# ==== YUP. The submodule next to this file, unless YUP_DIR names another
# checkout, for trying a newer YUP before bumping the submodule:
#   cmake -S . -B build-yup -DYUP_DIR=$HOME/Documents/yup
set (YUP_DIR "${CMAKE_CURRENT_LIST_DIR}/yup" CACHE PATH "YUP source tree; the submodule by default")
file (REAL_PATH "${YUP_DIR}" yup_dir EXPAND_TILDE)
file (REAL_PATH "${CMAKE_CURRENT_LIST_DIR}/yup" yup_submodule_dir)
if (NOT EXISTS "${yup_dir}/CMakeLists.txt")
    message (FATAL_ERROR "No YUP at ${yup_dir}. For the submodule, run: git submodule update --init --recursive")
endif ()
if (NOT yup_dir STREQUAL yup_submodule_dir)
    message (WARNING "Building against the YUP at ${yup_dir}, not the submodule")
endif ()
set (YUP_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set (YUP_BUILD_PLUGINS OFF CACHE BOOL "" FORCE)
set (YUP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory ("${yup_dir}" yup)

# ==== Identity. The AU codes are OSTypes: exactly four characters, and the
# manufacturer code needs at least one upper case letter.
set (plugin_name "ProcrustesTimbre")
set (plugin_description "Maps the timbre of a live instrument onto a target synth with closed-form Procrustes alignment.")
set (plugin_vendor "sousastep")
set (plugin_bundle_namespace "quest.sousastep")
set (plugin_email "")
set (plugin_url "https://github.com/jbaylies/ProcrustesTimbre")
set (plugin_au_manufacturer "Sous")
set (plugin_au_subtype "PrTm")
set (plugin_copyright "MIT License. Copyright (c) 2026 ProcrustesTimbre contributors.")

yup_audio_plugin (
    TARGET_NAME ${target_name}
    TARGET_VERSION ${target_version}
    TARGET_APP_ID "${plugin_bundle_namespace}.${plugin_name}"
    TARGET_APP_NAMESPACE "${plugin_bundle_namespace}"
    TARGET_CXX_STANDARD 20
    TARGET_IDE_GROUP "ProcrustesTimbre"
    PLUGIN_ID "${plugin_bundle_namespace}.${plugin_name}"
    PLUGIN_NAME "${plugin_name}"
    PLUGIN_VENDOR "${plugin_vendor}"
    PLUGIN_EMAIL "${plugin_email}"
    PLUGIN_VERSION "${target_version}"
    PLUGIN_DESCRIPTION "${plugin_description}"
    PLUGIN_URL "${plugin_url}"
    PLUGIN_MICROPHONE_USAGE "ProcrustesTimbre analyses your audio input in real time."
    PLUGIN_IS_SYNTH OFF
    PLUGIN_IS_MONO OFF
    PLUGIN_CREATE_CLAP ON
    PLUGIN_CREATE_VST3 ON
    PLUGIN_CREATE_AU ON
    PLUGIN_CREATE_AUv3 OFF
    PLUGIN_CREATE_LV2 OFF
    PLUGIN_CREATE_AAX OFF
    PLUGIN_CREATE_STANDALONE ON
    PLUGIN_CLAP_FEATURES audio-effect analyzer stereo
    PLUGIN_VST3_CATEGORIES Fx Analyzer
    PLUGIN_AU_MANUFACTURER "${plugin_au_manufacturer}"
    PLUGIN_AU_SUBTYPE "${plugin_au_subtype}"
    PLUGIN_COPY_AFTER_BUILD ${PROCRUSTES_INSTALL_PLUGINS}
    MODULES
        yup::yup_gui
        yup::yup_audio_processors
        yup::eigen_library)

# ==== The standalone app's copyright, which YUP's Info.plist leaves to the
# target. YUP files the app under Music and puts PLUGIN_MICROPHONE_USAGE in it.
if (TARGET ${target_name}_standalone_plugin)
    set_target_properties (${target_name}_standalone_plugin PROPERTIES
        MACOSX_BUNDLE_COPYRIGHT "${plugin_copyright}")
endif()

# ==== Install real copies of the VST3 and CLAP bundles. YUP symlinks them into
# ~/Library/Audio/Plug-Ins, and a link into a privacy-protected folder such as
# ~/Documents is silently skipped by hosts without access to it (Ableton Live).
# The copy is signed again, ad hoc, since the bundle changes after linking.
if (NOT PROCRUSTES_INSTALL_PLUGINS)
    # nothing to install
elseif (APPLE)
    foreach (format vst3 clap)
        set (format_target ${target_name}_${format}_plugin)
        if (NOT TARGET ${format_target})
            continue()
        endif()

        string (TOUPPER "${format}" format_folder)
        set (install_dir "$ENV{HOME}/Library/Audio/Plug-Ins/${format_folder}")
        add_custom_command (TARGET ${format_target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${install_dir}/${format_target}.${format}" "${install_dir}/${plugin_name}.${format}"
            COMMAND ${CMAKE_COMMAND} -E copy_directory "$<TARGET_BUNDLE_DIR:${format_target}>" "${install_dir}/${plugin_name}.${format}"
            COMMAND codesign --force --sign - "${install_dir}/${plugin_name}.${format}"
            COMMENT "Copying ${format_folder} plugin to ${install_dir}/${plugin_name}.${format}"
            VERBATIM)
    endforeach()
elseif (WIN32)
    # YUP installs nothing on Windows. The per-user folders from the VST3 and
    # CLAP specs need no administrator rights. YUP names the VST3 bundle and
    # its inner binary after the plugin, as the VST3 SDK requires.
    set (user_plugins "$ENV{LOCALAPPDATA}/Programs/Common")
    if (TARGET ${target_name}_vst3_plugin)
        set (vst3_bundle "${user_plugins}/VST3/${plugin_name}.vst3")
        add_custom_command (TARGET ${target_name}_vst3_plugin POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${vst3_bundle}"
            COMMAND ${CMAKE_COMMAND} -E copy_directory "$<TARGET_FILE_DIR:${target_name}_vst3_plugin>/../.." "${vst3_bundle}"
            COMMENT "Copying VST3 plugin to ${vst3_bundle}"
            VERBATIM)
    endif()
    if (TARGET ${target_name}_clap_plugin)
        add_custom_command (TARGET ${target_name}_clap_plugin POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${user_plugins}/CLAP"
            COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:${target_name}_clap_plugin>" "${user_plugins}/CLAP/${plugin_name}.clap"
            COMMENT "Copying CLAP plugin to ${user_plugins}/CLAP/${plugin_name}.clap"
            VERBATIM)
    endif()
elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # YUP installs nothing on Linux. These are the per-user folders from the
    # VST3 and CLAP specs, which every Linux host scans.
    if (TARGET ${target_name}_vst3_plugin)
        set (vst3_bundle "$ENV{HOME}/.vst3/${plugin_name}.vst3")
        add_custom_command (TARGET ${target_name}_vst3_plugin POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${vst3_bundle}"
            COMMAND ${CMAKE_COMMAND} -E copy_directory "$<TARGET_FILE_DIR:${target_name}_vst3_plugin>/../.." "${vst3_bundle}"
            COMMENT "Copying VST3 plugin to ${vst3_bundle}"
            VERBATIM)
    endif()
    if (TARGET ${target_name}_clap_plugin)
        add_custom_command (TARGET ${target_name}_clap_plugin POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$ENV{HOME}/.clap"
            COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:${target_name}_clap_plugin>" "$ENV{HOME}/.clap/${plugin_name}.clap"
            COMMENT "Copying CLAP plugin to $ENV{HOME}/.clap/${plugin_name}.clap"
            VERBATIM)
    endif()
endif()

# ==== Strict warnings on our own files only. YUP, Eigen and doctest are read
# as system headers here (quoted includes inside them inherit that).
if (MSVC)
    set (strict_warnings "/W4;/external:anglebrackets;/external:W0")
else()
    set (strict_warnings "-Wall;-Wextra;-Wpedantic;-Wshadow;-Wconversion;-Wsign-conversion;-Wfloat-conversion;-Wdouble-promotion")
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        list (PREPEND strict_warnings "--system-header-prefix=yup_;--system-header-prefix=xsimd/;--system-header-prefix=Eigen/;--system-header-prefix=doctest/")
    endif()
endif()

# Eigen, from YUP's eigen_library module (header only). The tests use the
# same headers, without the rest of YUP.
set (eigen_include_dir "${CMAKE_BINARY_DIR}/externals/eigen_library")
if (NOT EXISTS "${eigen_include_dir}/Eigen/Dense")
    message (FATAL_ERROR "YUP didn't fetch Eigen into ${eigen_include_dir}")
endif()

# ==== DSP and math: plain C++ and Eigen, no YUP, shared by the plugin and the tests
file (GLOB_RECURSE dsp_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/source/dsp/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/dsp/*.h")

# ==== Plugin, I/O and UI, compiled once into the core every format links
file (GLOB_RECURSE plugin_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/source/plugin/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/plugin/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/source/io/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/io/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/source/ui/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/ui/*.h")

set (all_sources ${dsp_sources} ${plugin_sources})
source_group (TREE ${CMAKE_CURRENT_LIST_DIR}/source FILES ${all_sources})
target_sources (${target_name}_shared PRIVATE ${all_sources})
target_include_directories (${target_name}_shared PRIVATE "${CMAKE_CURRENT_LIST_DIR}/source")
target_include_directories (${target_name}_shared SYSTEM PRIVATE "${eigen_include_dir}")
set_source_files_properties (${all_sources} PROPERTIES COMPILE_OPTIONS "${strict_warnings}")

# ==== Unit tests: the Procrustes math, the smoother and the feature extractor.
# doctest is a single header, fetched like YUP's own dependencies.
if (PROCRUSTES_BUILD_TESTS)
    include (FetchContent)
    FetchContent_Declare (doctest
        URL https://github.com/doctest/doctest/archive/refs/tags/v2.4.11.tar.gz
        URL_HASH SHA256=632ed2c05a7f53fa961381497bf8069093f0d6628c5f26286161fbd32a560186
        DOWNLOAD_EXTRACT_TIMESTAMP ON
        SOURCE_DIR "${CMAKE_BINARY_DIR}/externals/doctest"
        SOURCE_SUBDIR do-not-build)
    FetchContent_MakeAvailable (doctest)

    add_executable (procrustes_tests
        ${dsp_sources}
        "${CMAKE_CURRENT_LIST_DIR}/tests/ProcrustesMathTests.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/tests/FeatureTests.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/tests/main.cpp")
    target_include_directories (procrustes_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/source")
    target_include_directories (procrustes_tests SYSTEM PRIVATE "${eigen_include_dir}" "${CMAKE_BINARY_DIR}/externals/doctest")
    target_compile_features (procrustes_tests PRIVATE cxx_std_20)
    target_compile_options (procrustes_tests PRIVATE ${strict_warnings})
    find_package (Threads REQUIRED)
    target_link_libraries (procrustes_tests PRIVATE Threads::Threads)
    set_target_properties (procrustes_tests PROPERTIES FOLDER "ProcrustesTimbre")
endif()
