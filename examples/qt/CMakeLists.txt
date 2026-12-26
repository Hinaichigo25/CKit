# Starter CMakeLists.txt for an app that still uses Qt (copy into the project). New apps: C:\CKit\examples\CMakeLists.txt.
# Build with Qt's own MinGW 13.1 (C:\Qt\Tools\mingw1310_64\bin) whenever using Qt,
# never the system gcc 14 (see C:\CKit\SETUP.md).
cmake_minimum_required(VERSION 3.21)
project(MyApp LANGUAGES C CXX)

set(CMAKE_C_STANDARD 17) # Qt's gcc 13.1 only knows part of C23
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Shared libraries from C:\CKit (pyjson, ort, neonstyle).
set(CKIT_DIR "C:/CKit" CACHE PATH "Path to CKit")
set(CKIT_BUILD_NEONSTYLE ON CACHE BOOL "" FORCE)
add_subdirectory("${CKIT_DIR}" ckit_build)

# Real application binary inside build\release\, plus zero-DLL root launcher myapp.exe.
# Omit WIN32_EXECUTABLE on myapp_app if building a console app.
add_executable(myapp_app
    src/main.c
)
target_link_libraries(myapp_app PRIVATE
    ckit::neonstyle
    ckit::pyjson
    ckit::ort
)
set_target_properties(myapp_app PROPERTIES
    LINKER_LANGUAGE CXX
    WIN32_EXECUTABLE TRUE
)
ckit_add_root_launcher(myapp myapp_app)

# Keep tests/t_*.c auto-discovered for C:\CKit\tools\runtests.ps1.
file(GLOB TEST_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/t_*.c")
foreach(test_src ${TEST_FILES})
    get_filename_component(test_name "${test_src}" NAME_WE)
    add_executable(${test_name} "${test_src}")
    target_include_directories(${test_name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(${test_name} PRIVATE ckit::pyjson)
    set_target_properties(${test_name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests/bin"
    )
endforeach()
