@echo off
setlocal

set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "APP_NAME=myapp"
set "QT_DIR=C:\Qt\6.8.3\mingw_64"
set "MINGW_DIR=C:\Qt\Tools\mingw1310_64\bin"
set "BUILD_DIR=%ROOT%\build\release"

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
powershell -NoProfile -ExecutionPolicy Bypass -File "C:\CKit\tools\runtests.ps1" -Root "%ROOT%" %TEST_ARGS%
exit /b %ERRORLEVEL%

:do_clean
if exist "%BUILD_DIR%" rmdir /s /q "%BUILD_DIR%"
goto do_build

:do_build
set "PATH=%QT_DIR%\bin;%MINGW_DIR%;%PATH%"

if exist "%BUILD_DIR%\CMakeCache.txt" goto build_step
cmake -S "%ROOT%" -B "%BUILD_DIR%" -G Ninja ^
    -DCMAKE_BUILD_TYPE=Release ^
    -DCMAKE_C_COMPILER="C:/Qt/Tools/mingw1310_64/bin/gcc.exe" ^
    -DCMAKE_CXX_COMPILER="C:/Qt/Tools/mingw1310_64/bin/g++.exe" ^
    -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/mingw_64"
if errorlevel 1 exit /b %ERRORLEVEL%

:build_step
cmake --build "%BUILD_DIR%" --target %APP_NAME% -j 8
exit /b %ERRORLEVEL%
