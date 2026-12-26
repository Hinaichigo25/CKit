# Starter CMakeLists.txt for a new C app on CKit: copy it and build.bat into the new project.
# Compiler: GCC 16.2 in C:\mingw64-16.2\bin (C:\CKit\SETUP.md). build.bat sets it; nothing here names it.
# For an old app that still uses Qt, see C:\CKit\examples\qt instead.
cmake_minimum_required(VERSION 3.21)
project(MyApp LANGUAGES C)

set(CMAKE_C_STANDARD 23) # GCC 16.2 knows all of it (C:\CKit\SETUP.md, "Build settings")
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_compile_definitions(__USE_MINGW_ANSI_STDIO=1) # printf as the C standard says (PITFALLS.md)
# Windows 10 and later. GCC 16.2's headers are for Windows 7 unless told, and then leave newer functions out.
add_compile_definitions(_WIN32_WINNT=0x0A00)
if(MINGW)
    add_compile_options(-Wall -Wextra)
endif()

# CKit's libraries (ckit::base, ckit::json, ckit::http, ...) and the UI (hina::imui). No Qt.
set(CKIT_DIR "C:/CKit" CACHE PATH "Path to CKit")
set(CKIT_BUILD_NEONSTYLE OFF CACHE BOOL "" FORCE)
add_subdirectory("${CKIT_DIR}" ckit_build)

# Everything but main(), so the tests can link it too.
add_library(myapp_core STATIC
    src/app.c
)
target_include_directories(myapp_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(myapp_core PUBLIC ckit::base hina::imui)

# The real program stays in build\release; myapp.exe in the project's root starts it.
# Leave WIN32_EXECUTABLE out for a program that runs in a console.
add_executable(myapp_app src/main.c)
target_link_libraries(myapp_app PRIVATE myapp_core)
target_link_options(myapp_app PRIVATE -static) # runs without any DLL of its own
set_target_properties(myapp_app PROPERTIES WIN32_EXECUTABLE TRUE)
hina_imui_files(myapp_app) # fonts, icons and themes into "ui", next to the exe
ckit_add_root_launcher(myapp myapp_app)

# Every tests/t_*.c is a suite for C:\CKit\tools\runtests.ps1 (build.bat test).
set(CKIT_TEST_BIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tests/bin" CACHE PATH "Output directory for test executables")
file(GLOB TEST_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/t_*.c")
foreach(test_src ${TEST_FILES})
    get_filename_component(test_name "${test_src}" NAME_WE)
    add_executable(${test_name} "${test_src}")
    target_link_libraries(${test_name} PRIVATE myapp_core)
    hina_imui_files(${test_name})
    set_target_properties(${test_name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CKIT_TEST_BIN_DIR}")
endforeach()
