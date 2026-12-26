@echo off
rem build.bat                 builds the app (build\release, and myapp.exe here)
rem build.bat clean           the same, from scratch
rem build.bat test [options]  builds and runs the tests: see C:\CKit\SETUP.md, "Tests"
rem
rem The compiler is GCC 16.2 in C:\mingw64-16.2\bin, for the app and for the tests.
setlocal

set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "APP_NAME=myapp"
set "GCC_DIR=C:\mingw64-16.2\bin"
set "BUILD_DIR=%ROOT%\build\release"

if not exist "%GCC_DIR%\gcc.exe" (
    echo GCC 16.2 is not in %GCC_DIR%. See C:\CKit\SETUP.md.
    exit /b 1
)

if /i "%~1"=="test" goto do_test
if /i "%~1"=="clean" goto do_clean
if /i "%~1"=="force" goto do_clean
goto do_build

:do_test
shift
set "TEST_ARGS="
:collect_test_args
if "%~1"=="" goto run_tests
set "TEST_ARGS=%TEST_ARGS% %1"
shift
goto collect_test_args

:run_tests
rem -NoQt: GCC 16.2 and no Qt, in build\fast-noqt
powershell -NoProfile -ExecutionPolicy Bypass -File "C:\CKit\tools\runtests.ps1" -Root "%ROOT%" -NoQt -SysMingwDir "%GCC_DIR%" %TEST_ARGS%
exit /b %ERRORLEVEL%

:do_clean
if exist "%BUILD_DIR%" rmdir /s /q "%BUILD_DIR%"
goto do_build

:do_build
set "PATH=%GCC_DIR%;%PATH%"

if exist "%BUILD_DIR%\CMakeCache.txt" goto build_step
cmake -S "%ROOT%" -B "%BUILD_DIR%" -G Ninja ^
    -DCMAKE_BUILD_TYPE=Release ^
    -DCMAKE_C_COMPILER="C:/mingw64-16.2/bin/gcc.exe"
if errorlevel 1 exit /b %ERRORLEVEL%

:build_step
cmake --build "%BUILD_DIR%" --target %APP_NAME% -j 8
exit /b %ERRORLEVEL%
