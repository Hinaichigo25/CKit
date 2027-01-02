cmake_minimum_required(VERSION 3.21)
project(CKit LANGUAGES C CXX)

include(CheckIncludeFile)

# C23 with GCC 16.2, which every app without Qt uses. Qt's gcc 13.1 (and older GCC/Clang) only knows part of C23,
# so there it is C17: the code keeps to what both read the same way.
if((CMAKE_C_COMPILER_ID STREQUAL "GNU" AND CMAKE_C_COMPILER_VERSION VERSION_LESS 15) OR
   (CMAKE_C_COMPILER_ID STREQUAL "AppleClang" AND CMAKE_C_COMPILER_VERSION VERSION_LESS 16) OR
   (CMAKE_C_COMPILER_ID STREQUAL "Clang" AND CMAKE_C_COMPILER_VERSION VERSION_LESS 18))
    set(CMAKE_C_STANDARD 17)
else()
    set(CMAKE_C_STANDARD 23)
endif()
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(PROJECT_IS_TOP_LEVEL)
    set(_ckit_top_default ON)
else()
    set(_ckit_top_default OFF)
endif()

if(WIN32)
    set(_ckit_neonstyle_default ON)
else()
    set(_ckit_neonstyle_default OFF)
endif()

option(CKIT_BUILD_NEONSTYLE "Build the Qt 6 neonstyle C library" ${_ckit_neonstyle_default})
option(CKIT_BUILD_EXAMPLES "Build CKit example programs" ${_ckit_top_default})
option(CKIT_BUILD_TESTS "Build CKit unit tests" ${_ckit_top_default})

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra)
endif()
if(MINGW AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    # MinGW GCC cannot align 32-byte AVX stack spills (GCC bug 54412).
    add_compile_options(-Wa,-muse-unaligned-vector-move)
endif()

# ---- ckit::base (pure C): memory, text, UTF-8, files, numbers, sorting, lookup tables, threads, dates, hashes ----
add_library(ckit_base STATIC
    "${CMAKE_CURRENT_LIST_DIR}/lib/base.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/base.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cksort.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cksort.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckmap.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckmap.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckparallel.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckparallel.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckpath.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckpath.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cklog.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cklog.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckmath.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckmath.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckmath_tables.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cktime.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cktime.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckhash.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckhash.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckthread.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckthread.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckcsv.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckcsv.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cklinalg.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cklinalg.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckvec.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckvec.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckargs.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckargs.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cksay.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cksay.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckjob.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckjob.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckpack.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckpack.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cksearch.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cksearch.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cksearch_tables.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckconfig.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckconfig.h"
)
if(WIN32)
    target_sources(ckit_base PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckrecycle.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckrun.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckrun.h"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckwatch.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckwatch.h"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckcache.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckcache.h"
    )
endif()
# The second one: MinGW can crash in 32-byte code without it when it builds without optimizing (GCC bug 54412).
# Without -ffp-contract=off, ckmath would round differently on PCs with FMA instructions, and the steps that make it exact would break.
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    set(_ckit_fp_flags -ffp-contract=off)
    if(MINGW)
        list(APPEND _ckit_fp_flags -Wa,-muse-unaligned-vector-move)
    endif()
    set_source_files_properties(
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckmath.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckvec.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/cklinalg.c"
        PROPERTIES COMPILE_OPTIONS "${_ckit_fp_flags}"
    )
endif()
add_library(ckit::base ALIAS ckit_base)
target_include_directories(ckit_base PUBLIC "${CMAKE_CURRENT_LIST_DIR}/lib")
if(WIN32)
    # Windows 10 and later. Each MinGW has its own default (gcc 13.1: Windows 10, gcc 16.2: Windows 7), and with the older one
    # its headers leave out functions the libraries call.
    target_compile_definitions(ckit_base PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(ckit_base PUBLIC ole32 uuid bcrypt) # for ck_recycle and ckhash; a program that calls neither loads none of them
else()
    find_package(Threads REQUIRED)
    if(APPLE)
        target_compile_definitions(ckit_base PRIVATE _DARWIN_C_SOURCE)
    else()
        target_compile_definitions(ckit_base PRIVATE _POSIX_C_SOURCE=200809L _DEFAULT_SOURCE)
    endif()
    target_link_libraries(ckit_base PUBLIC Threads::Threads m)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    # A forgotten #include stops the build, also in the apps: without the header C guesses that a function returns an
    # int, and a bool from it can then be wrong. Newer compilers do this by themselves.
    target_compile_options(ckit_base PUBLIC "$<$<COMPILE_LANGUAGE:C>:-Werror=implicit-function-declaration>")
endif()

# Test builds that report memory mistakes (runtests.ps1 -Mode memory / runtests.sh --mode memory).
# On MinGW every malloc/free goes through lib/ckmemcheck.c (--wrap is GNU ld only); on POSIX GCC/Clang
# this falls back to AddressSanitizer + UndefinedBehaviorSanitizer. Never for a program people use.
option(CKIT_CHECK_MEMORY "Report memory never freed, freed twice or written past its end" OFF)
if(CKIT_CHECK_MEMORY)
    if(MINGW)
        target_sources(ckit_base PRIVATE "${CMAKE_CURRENT_LIST_DIR}/lib/ckmemcheck.c")
        target_compile_definitions(ckit_base PUBLIC CKIT_CHECK_MEMORY PRIVATE CKIT_ADDR2LINE="${CMAKE_ADDR2LINE}")
        target_compile_options(ckit_base PUBLIC -g -fno-optimize-sibling-calls)
        foreach(_f malloc calloc realloc free strdup wcsdup _strdup _wcsdup __imp__strdup __imp__wcsdup)
            target_link_options(ckit_base INTERFACE "LINKER:--wrap=${_f}")
        endforeach()
        target_link_options(ckit_base INTERFACE "LINKER:-u,__wrap_malloc")
    elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_definitions(ckit_base PUBLIC CKIT_CHECK_MEMORY)
        target_compile_options(ckit_base PUBLIC -g -fno-omit-frame-pointer -fsanitize=address,undefined)
        target_link_options(ckit_base INTERFACE -fsanitize=address,undefined)
    else()
        message(WARNING "CKIT_CHECK_MEMORY is not supported with this toolchain; ignoring")
    endif()
endif()

# ---- ckit::pyjson (pure C) ----
add_library(ckit_pyjson STATIC
    "${CMAKE_CURRENT_LIST_DIR}/lib/pyjson.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/pyjson.h"
)
add_library(ckit::pyjson ALIAS ckit_pyjson)
target_include_directories(ckit_pyjson PUBLIC "${CMAKE_CURRENT_LIST_DIR}/lib")
if(NOT MSVC)
    target_link_libraries(ckit_pyjson PRIVATE m)
endif()

# ---- ckit::json (pure C): reads JSON into pyjson's values ----
add_library(ckit_json STATIC
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckjson.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckjson.h"
)
add_library(ckit::json ALIAS ckit_json)
target_link_libraries(ckit_json PUBLIC ckit_base ckit_pyjson)

# ---- ckit::settings (pure C): an app's settings in one JSON file ----
add_library(ckit_settings STATIC
    "${CMAKE_CURRENT_LIST_DIR}/lib/cksettings.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cksettings.h"
)
add_library(ckit::settings ALIAS ckit_settings)
target_link_libraries(ckit_settings PUBLIC ckit_base PRIVATE ckit_json)
if(NOT WIN32)
    if(APPLE)
        target_compile_definitions(ckit_settings PRIVATE _DARWIN_C_SOURCE)
    else()
        target_compile_definitions(ckit_settings PRIVATE _POSIX_C_SOURCE=200809L _DEFAULT_SOURCE)
    endif()
endif()

# ---- ckit::sql (pure C): a database in one file. SQLite itself is not kept here: point CKIT_SQLITE_DIR at the
#      folder with its sqlite3.c and sqlite3.h (an app's third_party/sqlite). Without them the target does not exist. ----
set(CKIT_SQLITE_DIR "${CMAKE_CURRENT_LIST_DIR}/native/sqlite" CACHE PATH "Folder with SQLite's sqlite3.c and sqlite3.h")
if(EXISTS "${CKIT_SQLITE_DIR}/sqlite3.c")
    add_library(ckit_sqlite STATIC "${CKIT_SQLITE_DIR}/sqlite3.c")
    target_include_directories(ckit_sqlite PUBLIC "${CKIT_SQLITE_DIR}")
    target_compile_definitions(ckit_sqlite PUBLIC
        SQLITE_ENABLE_FTS5
        SQLITE_THREADSAFE=1
        SQLITE_DEFAULT_WAL_SYNCHRONOUS=1
        SQLITE_DQS=0
        SQLITE_OMIT_DEPRECATED
    )
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(ckit_sqlite PRIVATE -w -O2) # not our code: its warnings are not ours to fix
    endif()
    if(NOT WIN32)
        target_link_libraries(ckit_sqlite PUBLIC ${CMAKE_DL_LIBS})
    endif()
    add_library(ckit_sql STATIC
        "${CMAKE_CURRENT_LIST_DIR}/lib/cksql.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/cksql.h"
    )
    add_library(ckit::sql ALIAS ckit_sql)
    target_link_libraries(ckit_sql PUBLIC ckit_base ckit_sqlite)
else()
    message(STATUS "ckit::sql is left out: no sqlite3.c in ${CKIT_SQLITE_DIR}")
endif()

# ---- ckit::tokens (pure C): text as the numbers a BERT model reads ----
add_library(ckit_tokens STATIC
    "${CMAKE_CURRENT_LIST_DIR}/lib/cktokens.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cktokens.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/cktokens_tables.c"
)
add_library(ckit::tokens ALIAS ckit_tokens)
target_link_libraries(ckit_tokens PUBLIC ckit_base PRIVATE ckit_json)

# ---- ckit::game (pure C23, cross-platform): renderer-agnostic 2D/3D game utilities toolbox ----
add_library(ckit_game STATIC
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame/ckg_math.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame/ckg_math.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame/ckg_col.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame/ckg_col.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame/ckg_time.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame/ckg_time.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame/ckg_input.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame/ckg_input.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame/ckg_data.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame/ckg_data.c"
)
add_library(ckit::game ALIAS ckit_game)
target_link_libraries(ckit_game PUBLIC ckit_base)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame/ckg_math.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckgame/ckg_data.c"
        PROPERTIES COMPILE_OPTIONS "${_ckit_fp_flags}"
    )
endif()

# ---- Windows-only modules (WinHTTP, DPAPI, WIC, Media Foundation, WASAPI, WinSock, DbgHelp, ONNX DLL, Qt neonstyle) ----
if(WIN32)
    # ---- ckit::serve (pure C): a web server only this PC can reach, for a page of the app or a sign-in's answer ----
    add_library(ckit_serve STATIC
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckserve.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckserve.h"
    )
    add_library(ckit::serve ALIAS ckit_serve)
    target_link_libraries(ckit_serve PUBLIC ckit_base ws2_32 shell32)
    target_compile_definitions(ckit_serve PRIVATE _WIN32_WINNT=0x0A00)

    # ---- ckit::http (pure C): web requests through WinHTTP, which is part of Windows ----
    add_library(ckit_http STATIC
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckhttp.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckhttp.h"
    )
    add_library(ckit::http ALIAS ckit_http)
    target_link_libraries(ckit_http PUBLIC ckit_base winhttp)
    target_compile_definitions(ckit_http PRIVATE _WIN32_WINNT=0x0A00)

    # ---- ckit::secret (pure C): keys and tokens, encrypted by Windows for the person logged in ----
    add_library(ckit_secret STATIC
        "${CMAKE_CURRENT_LIST_DIR}/lib/cksecret.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/cksecret.h"
    )
    add_library(ckit::secret ALIAS ckit_secret)
    target_link_libraries(ckit_secret PUBLIC ckit_base crypt32)

    # ---- ckit::crash (pure C): a report and a dump when the program crashes ----
    add_library(ckit_crash STATIC
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckcrash.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckcrash.h"
    )
    add_library(ckit::crash ALIAS ckit_crash)
    target_link_libraries(ckit_crash PUBLIC ckit_base dbghelp)
    target_compile_definitions(ckit_crash PRIVATE _WIN32_WINNT=0x0A00)

    # ---- ckit::image (pure C): pictures read and written by Windows' own codecs, resized by ours ----
    add_library(ckit_image STATIC
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckimage.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckimage.h"
    )
    add_library(ckit::image ALIAS ckit_image)
    target_link_libraries(ckit_image PUBLIC ckit_base windowscodecs ole32 oleaut32 uuid)
    target_compile_definitions(ckit_image PRIVATE _WIN32_WINNT=0x0A00)

    # ---- ckit::audio (pure C): sound files decoded by Windows, mixed by us, played through Windows ----
    add_library(ckit_audio STATIC
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckaudio.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckaudio.h"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckaudio_out.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckaudio_out.h"
    )
    add_library(ckit::audio ALIAS ckit_audio)
    target_link_libraries(ckit_audio PUBLIC ckit_base mfplat mfreadwrite mfuuid ole32 shell32 shlwapi uuid)
    target_compile_definitions(ckit_audio PRIVATE _WIN32_WINNT=0x0A00)

    # ---- ckit::chat (pure C): talking with a language model, on this PC or at a service ----
    add_library(ckit_chat STATIC
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckchat.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckchat.h"
    )
    add_library(ckit::chat ALIAS ckit_chat)
    target_link_libraries(ckit_chat PUBLIC ckit_http PRIVATE ckit_json)

    # ---- ckit::update (pure C): a program that fetches and installs its own new versions from GitHub releases ----
    add_library(ckit_update STATIC
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckupdate.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckupdate.h"
    )
    add_library(ckit::update ALIAS ckit_update)
    target_link_libraries(ckit_update PUBLIC ckit_http PRIVATE ckit_json)

    # ---- ckit::ort (pure C, dynamically loads onnxruntime.dll) ----
    add_library(ckit_ort STATIC
        "${CMAKE_CURRENT_LIST_DIR}/lib/ort.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ort.h"
    )
    add_library(ckit::ort ALIAS ckit_ort)
    target_include_directories(ckit_ort
        PUBLIC  "${CMAKE_CURRENT_LIST_DIR}/lib"
        PRIVATE "${CMAKE_CURRENT_LIST_DIR}/native/onnxruntime/include"
    )
    target_link_libraries(ckit_ort PRIVATE ckit_base)

    # ---- ckit::gpu (pure C): the DLLs ONNX Runtime needs for an NVIDIA card found, and the card chosen ----
    add_library(ckit_gpu STATIC
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckgpu.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckgpu.h"
    )
    add_library(ckit::gpu ALIAS ckit_gpu)
    target_link_libraries(ckit_gpu PUBLIC ckit_base PRIVATE ckit_ort)
    target_compile_definitions(ckit_gpu PRIVATE _WIN32_WINNT=0x0A00 CKIT_NATIVE_DIR="${CMAKE_CURRENT_LIST_DIR}/native")

    # ---- ckit::embed (pure C): a text as numbers that say what it means, through ckit::tokens and ckit::ort ----
    add_library(ckit_embed STATIC
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckembed.c"
        "${CMAKE_CURRENT_LIST_DIR}/lib/ckembed.h"
    )
    add_library(ckit::embed ALIAS ckit_embed)
    target_link_libraries(ckit_embed PUBLIC ckit_base PRIVATE ckit_tokens ckit_ort)

    # ---- ckit::neonstyle (C++17 + Qt6::Widgets behind a pure C API) ----
    if(CKIT_BUILD_NEONSTYLE)
        find_package(Qt6 REQUIRED COMPONENTS Widgets)
        add_library(ckit_neonstyle STATIC
            "${CMAKE_CURRENT_LIST_DIR}/lib/neonstyle.h"
            "${CMAKE_CURRENT_LIST_DIR}/lib/neonstyle/neonstyle_priv.h"
            "${CMAKE_CURRENT_LIST_DIR}/lib/neonstyle/theme.cpp"
            "${CMAKE_CURRENT_LIST_DIR}/lib/neonstyle/neonbutton.cpp"
            "${CMAKE_CURRENT_LIST_DIR}/lib/neonstyle/widgets.cpp"
        )
        add_library(ckit::neonstyle ALIAS ckit_neonstyle)
        target_include_directories(ckit_neonstyle PUBLIC "${CMAKE_CURRENT_LIST_DIR}/lib")
        target_link_libraries(ckit_neonstyle PRIVATE Qt6::Widgets)
    endif()
endif()

set(_CKIT_ROOT_DIR "${CMAKE_CURRENT_LIST_DIR}" CACHE INTERNAL "Root directory of CKit")

# ckit_add_root_launcher(sgi sgi_app [ICON res/app.rc] [DIST dist/sgi_app.exe] [KEEP_PATH] [EXTRA_PATH "C:/a;C:/b"])
#   DIST: start this one instead when it exists and isn't older than the build's. A path in the project's folder.
#   KEEP_PATH: leave PATH alone, for an app that is linked with -static and doesn't use Qt.
#   On macOS/Linux, creates a symlink in the project root pointing at the built executable.
function(ckit_add_root_launcher launcher_name app_target)
    cmake_parse_arguments(ARG "KEEP_PATH" "EXTRA_PATH;ICON;DIST" "" ${ARGN})
    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "ckit_add_root_launcher: unknown ${ARG_UNPARSED_ARGUMENTS}")
    endif()
    if(ARG_KEEP_PATH AND ARG_EXTRA_PATH)
        message(FATAL_ERROR "ckit_add_root_launcher: KEEP_PATH and EXTRA_PATH can't go together")
    endif()
    if(NOT WIN32)
        add_custom_target(${launcher_name} ALL
            COMMAND "${CMAKE_COMMAND}" -E rm -f "${CMAKE_CURRENT_SOURCE_DIR}/${launcher_name}"
            COMMAND "${CMAKE_COMMAND}" -E create_symlink "$<TARGET_FILE:${app_target}>" "${CMAKE_CURRENT_SOURCE_DIR}/${launcher_name}"
            DEPENDS ${app_target}
            COMMENT "Linking root launcher ${launcher_name}"
            VERBATIM
        )
        return()
    endif()
    # The launcher puts the compiler's own folder on the app's PATH, for its runtime DLLs: the one this build uses.
    get_filename_component(_ckit_compiler_bin "${CMAKE_C_COMPILER}" DIRECTORY)
    file(RELATIVE_PATH _rel_build "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
    if(_rel_build STREQUAL "" OR _rel_build STREQUAL ".")
        set(_target_rel "${app_target}.exe")
    else()
        set(_target_rel "${_rel_build}/${app_target}.exe")
    endif()
    set(_launcher_srcs "${_CKIT_ROOT_DIR}/lib/winlaunch.c")
    if(ARG_ICON)
        get_filename_component(_rc_dir "${ARG_ICON}" DIRECTORY)
        get_filename_component(_rc_name "${ARG_ICON}" NAME)
        get_filename_component(_rc_stem "${ARG_ICON}" NAME_WE)
        set(_rc_obj "${CMAKE_CURRENT_BINARY_DIR}/${launcher_name}_icon.obj")
        set(_rc_deps "${ARG_ICON}")
        if(EXISTS "${_rc_dir}/${_rc_stem}.ico")
            list(APPEND _rc_deps "${_rc_dir}/${_rc_stem}.ico")
        endif()
        find_program(_ckit_windres NAMES windres HINTS "${_ckit_compiler_bin}" "C:/Qt/Tools/mingw1310_64/bin" REQUIRED)
        add_custom_command(
            OUTPUT "${_rc_obj}"
            COMMAND "${_ckit_windres}" -O coff -i "${_rc_name}" -o "${_rc_obj}"
            WORKING_DIRECTORY "${_rc_dir}"
            DEPENDS ${_rc_deps}
            COMMENT "Compiling icon resource ${_rc_name}"
            VERBATIM
        )
        add_custom_target(${launcher_name}_icon_rc DEPENDS "${_rc_obj}")
        set_source_files_properties("${_rc_obj}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
        target_sources(${app_target} PRIVATE "${_rc_obj}")
        add_dependencies(${app_target} ${launcher_name}_icon_rc)
        list(APPEND _launcher_srcs "${_rc_obj}")
    endif()
    add_executable(${launcher_name} ${_launcher_srcs})
    add_dependencies(${launcher_name} ${app_target})
    if(ARG_ICON)
        add_dependencies(${launcher_name} ${launcher_name}_icon_rc)
    endif()
    set_target_properties(${launcher_name} PROPERTIES
        WIN32_EXECUTABLE TRUE
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    if(MINGW)
        target_link_options(${launcher_name} PRIVATE -static-libgcc)
    endif()
    target_compile_definitions(${launcher_name} PRIVATE
        CKIT_LAUNCH_TARGET="${_target_rel}"
        CKIT_LAUNCH_QT_BIN="C:/Qt/6.8.3/mingw_64/bin"
        CKIT_LAUNCH_MINGW_BIN="${_ckit_compiler_bin}"
    )
    if(ARG_EXTRA_PATH)
        target_compile_definitions(${launcher_name} PRIVATE
            CKIT_LAUNCH_EXTRA_PATH="${ARG_EXTRA_PATH}"
        )
    endif()
    if(ARG_DIST)
        target_compile_definitions(${launcher_name} PRIVATE CKIT_LAUNCH_DIST="${ARG_DIST}")
    endif()
    if(ARG_KEEP_PATH)
        target_compile_definitions(${launcher_name} PRIVATE CKIT_LAUNCH_KEEP_PATH)
    endif()
endfunction()

# ---- Examples ----
if(WIN32 AND CKIT_BUILD_EXAMPLES AND CKIT_BUILD_NEONSTYLE)
    add_executable(neondemo "${CMAKE_CURRENT_LIST_DIR}/examples/neondemo.c")
    target_link_libraries(neondemo PRIVATE ckit::neonstyle)
    set_target_properties(neondemo PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/examples/bin"
        LINKER_LANGUAGE CXX
    )
endif()

# ---- hina::imui: our own UI on Direct2D, pure C, no Qt. Its own repository, in hina-imui/ ----
# Built only when an app links to it; `hina_imui_files(app)` puts its fonts, icons and themes next to the exe.
if(WIN32 AND EXISTS "${CMAKE_CURRENT_LIST_DIR}/hina-imui/CMakeLists.txt" AND NOT TARGET hina_imui)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/hina-imui" hina_imui_build EXCLUDE_FROM_ALL)
endif()

# ---- Tests ----
if(CKIT_BUILD_TESTS)
    if(PROJECT_IS_TOP_LEVEL)
        enable_testing()
    endif()
    set(CKIT_TEST_BIN_DIR "${CMAKE_CURRENT_LIST_DIR}/tests/bin" CACHE PATH "Output directory for test executables")

    function(_ckit_register_test name)
        set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CKIT_TEST_BIN_DIR}")
        if(NOT WIN32)
            if(APPLE)
                target_compile_definitions(${name} PRIVATE _DARWIN_C_SOURCE)
            else()
                target_compile_definitions(${name} PRIVATE _POSIX_C_SOURCE=200809L _DEFAULT_SOURCE)
            endif()
        endif()
        if(PROJECT_IS_TOP_LEVEL)
            add_test(NAME ${name} COMMAND ${name} WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}")
        endif()
    endfunction()

    add_executable(t_base "${CMAKE_CURRENT_LIST_DIR}/tests/t_base.c")
    target_link_libraries(t_base PRIVATE ckit::base)
    _ckit_register_test(t_base)

    foreach(_t t_cksort t_ckmap t_ckparallel t_ckpath t_cklog t_cktime t_ckhash t_ckthread t_ckcsv t_ckvec t_ckargs t_cksay t_ckjob t_ckpack t_cksearch t_ckconfig t_cklinalg)
        add_executable(${_t} "${CMAKE_CURRENT_LIST_DIR}/tests/${_t}.c")
        target_link_libraries(${_t} PRIVATE ckit::base)
        _ckit_register_test(${_t})
    endforeach()

    if(MINGW)
        set(_ckit_has_quadmath TRUE)
    elseif(CMAKE_C_COMPILER_ID STREQUAL "GNU")
        check_include_file("quadmath.h" _ckit_has_quadmath)
    else()
        set(_ckit_has_quadmath FALSE)
    endif()
    if(_ckit_has_quadmath)
        add_executable(t_ckmath "${CMAKE_CURRENT_LIST_DIR}/tests/t_ckmath.c")
        if(MINGW)
            target_link_libraries(t_ckmath PRIVATE ckit::base -static-libgcc -Wl,-Bstatic -lquadmath -Wl,-Bdynamic) # self-contained without libquadmath DLL
        else()
            target_link_libraries(t_ckmath PRIVATE ckit::base quadmath) # gcc's 128-bit numbers, for the exact answers
        endif()
        _ckit_register_test(t_ckmath)
    endif()

    add_executable(t_ckjson "${CMAKE_CURRENT_LIST_DIR}/tests/t_ckjson.c")
    target_link_libraries(t_ckjson PRIVATE ckit::json)
    _ckit_register_test(t_ckjson)

    add_executable(t_cksettings "${CMAKE_CURRENT_LIST_DIR}/tests/t_cksettings.c")
    target_link_libraries(t_cksettings PRIVATE ckit::settings)
    _ckit_register_test(t_cksettings)

    add_executable(t_pyjson "${CMAKE_CURRENT_LIST_DIR}/tests/t_pyjson.c")
    target_link_libraries(t_pyjson PRIVATE ckit::pyjson)
    _ckit_register_test(t_pyjson)

    foreach(_t t_ckgame_math t_ckgame_col t_ckgame_time t_ckgame_input t_ckgame_data)
        add_executable(${_t} "${CMAKE_CURRENT_LIST_DIR}/tests/${_t}.c")
        target_link_libraries(${_t} PRIVATE ckit::game)
        _ckit_register_test(${_t})
    endforeach()

    if(TARGET ckit_sql)
        add_executable(t_cksql "${CMAKE_CURRENT_LIST_DIR}/tests/t_cksql.c")
        target_link_libraries(t_cksql PRIVATE ckit::sql)
        _ckit_register_test(t_cksql)
    endif()

    if(WIN32)
        foreach(_t t_ckrun t_ckwatch t_ckcache)
            add_executable(${_t} "${CMAKE_CURRENT_LIST_DIR}/tests/${_t}.c")
            target_link_libraries(${_t} PRIVATE ckit::base)
            _ckit_register_test(${_t})
        endforeach()

        add_executable(t_ckmemcheck "${CMAKE_CURRENT_LIST_DIR}/tests/t_ckmemcheck.c")
        target_link_libraries(t_ckmemcheck PRIVATE ckit::base)
        _ckit_register_test(t_ckmemcheck)
        if(CKIT_CHECK_MEMORY AND MINGW) # a program that makes every mistake, for t_ckmemcheck to run
            add_executable(memory_mistakes "${CMAKE_CURRENT_LIST_DIR}/tests/memory_mistakes.c")
            target_link_libraries(memory_mistakes PRIVATE ckit::base)
            target_compile_options(memory_mistakes PRIVATE -w) # its mistakes are on purpose
            set_target_properties(memory_mistakes PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CKIT_TEST_BIN_DIR}")
            add_dependencies(t_ckmemcheck memory_mistakes)
        endif()

        add_executable(t_ckhttp "${CMAKE_CURRENT_LIST_DIR}/tests/t_ckhttp.c")
        target_link_libraries(t_ckhttp PRIVATE ckit::http ws2_32) # ws2_32: only for the test's own small server
        _ckit_register_test(t_ckhttp)

        add_executable(t_cktokens "${CMAKE_CURRENT_LIST_DIR}/tests/t_cktokens.c")
        target_link_libraries(t_cktokens PRIVATE ckit::embed ckit::tokens ckit::json)
        _ckit_register_test(t_cktokens)

        add_executable(t_cksecret "${CMAKE_CURRENT_LIST_DIR}/tests/t_cksecret.c")
        target_link_libraries(t_cksecret PRIVATE ckit::secret)
        _ckit_register_test(t_cksecret)

        add_executable(t_ckimage "${CMAKE_CURRENT_LIST_DIR}/tests/t_ckimage.c")
        target_link_libraries(t_ckimage PRIVATE ckit::image)
        _ckit_register_test(t_ckimage)

        add_executable(t_ckaudio "${CMAKE_CURRENT_LIST_DIR}/tests/t_ckaudio.c")
        target_link_libraries(t_ckaudio PRIVATE ckit::audio)
        _ckit_register_test(t_ckaudio)

        add_executable(t_ckcrash "${CMAKE_CURRENT_LIST_DIR}/tests/t_ckcrash.c")
        target_link_libraries(t_ckcrash PRIVATE ckit::crash)
        _ckit_register_test(t_ckcrash)

        add_executable(t_ckupdate "${CMAKE_CURRENT_LIST_DIR}/tests/t_ckupdate.c")
        target_link_libraries(t_ckupdate PRIVATE ckit::update ckit::serve)
        _ckit_register_test(t_ckupdate)

        add_executable(t_ckchat "${CMAKE_CURRENT_LIST_DIR}/tests/t_ckchat.c")
        target_link_libraries(t_ckchat PRIVATE ckit::chat ckit::serve ckit::json)
        _ckit_register_test(t_ckchat)

        add_executable(t_ckserve "${CMAKE_CURRENT_LIST_DIR}/tests/t_ckserve.c")
        target_link_libraries(t_ckserve PRIVATE ckit::serve ckit::http)
        _ckit_register_test(t_ckserve)

        add_executable(t_ort "${CMAKE_CURRENT_LIST_DIR}/tests/t_ort.c")
        target_link_libraries(t_ort PRIVATE ckit::ort ckit::base)
        target_compile_definitions(t_ort PRIVATE
            CKIT_ORT_DLL_DIR="${CMAKE_CURRENT_LIST_DIR}/native/onnxruntime/lib"
        )
        _ckit_register_test(t_ort)

        add_executable(t_ckgpu "${CMAKE_CURRENT_LIST_DIR}/tests/t_ckgpu.c")
        target_link_libraries(t_ckgpu PRIVATE ckit::gpu ckit::ort)
        _ckit_register_test(t_ckgpu)

        if(CKIT_BUILD_NEONSTYLE)
            add_executable(t_neonstyle "${CMAKE_CURRENT_LIST_DIR}/tests/t_neonstyle.c")
            target_link_libraries(t_neonstyle PRIVATE ckit::neonstyle)
            target_compile_definitions(t_neonstyle PRIVATE
                CKIT_TEST_LOG_DIR="${CKIT_TEST_BIN_DIR}/logs"
            )
            set_target_properties(t_neonstyle PROPERTIES LINKER_LANGUAGE CXX)
            _ckit_register_test(t_neonstyle)
        endif()
    endif()
endif()
