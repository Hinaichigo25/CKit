# Toolchain setup

This is the setup that works on this machine (Windows 11, RTX 5080). The versions
are the ones in use; newer ones may work but have not been tried.

## The compiler: GCC 16.2

**Every new app is built with GCC 16.2.0, which is in `C:\mingw64-16.2\bin`** (`gcc.exe`; WinLibs build, UCRT, with
MinGW-w64 14.0.0, gdb 18.1 and binutils 2.47). No Qt, and no other compiler.

To start an app, copy [examples/CMakeLists.txt](examples/CMakeLists.txt) and [examples/build.bat](examples/build.bat)
into it and change `myapp` to its name. They are already set up for this compiler:

| Command | What it does |
| --- | --- |
| `.\build.bat` | builds the app with `C:\mingw64-16.2\bin\gcc.exe` into `build\release`, and its launcher in the project's root |
| `.\build.bat test` | builds and runs the tests with the same compiler (`runtests.ps1 -NoQt`), in `build\fast-noqt` |

By hand, it is:

```powershell
$env:PATH = "C:\mingw64-16.2\bin;$env:PATH"
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER="C:/mingw64-16.2/bin/gcc.exe"
cmake --build build/release -j 8
```

What to know about it:

- A program it builds needs no MinGW DLL at all: only Windows' own.
- Its headers are for Windows 7 unless told otherwise, and then leave newer functions out. The starter sets
  `_WIN32_WINNT=0x0A00` (Windows 10), and CKit's libraries set it for themselves (PITFALLS.md).
- It has no `zlib.h` or `libz.a`. None is needed: `ckpack.h` packs and unpacks gzip, zlib and zip files.
- A build folder keeps the compiler it was made with. The test runner notices another one and starts that folder over;
  for `build\release`, run `build.bat clean` after changing compilers.
- `ckit_add_root_launcher` puts the folder of the compiler in use on the app's PATH, or leaves PATH alone with `KEEP_PATH`.

The other compilers on this PC, and what they are still for:

| Compiler | Where | Only for |
| --- | --- | --- |
| Qt's MinGW-w64 GCC 13.1.0 | `C:\Qt\Tools\mingw1310_64\bin` | An app that still uses Qt (`ckit::neonstyle`, [examples/qt](examples/qt)). Build **everything** in such a project with it: Qt's DLLs load their own `libstdc++-6.dll`, and a process can hold only one. Mixing compiles and links fine, then corrupts memory or crashes when it runs. Also apps that have not moved to 16.2 yet |
| WinLibs GCC 14.2.0 | `C:\mingw64\bin` | Checking that code agrees between compilers: `runtests.ps1 -NoQt -SysMingwDir C:\mingw64\bin` |
| Visual Studio Build Tools 2022, 2026 | see DEPENDENCIES.md | Checking that hina-imui builds with Microsoft's compiler, as GitHub does |

CKit's own tests pass with all three gcc versions.

## Build settings

- **Language standard: C23** (`set(CMAKE_C_STANDARD 23)`, `CMAKE_C_EXTENSIONS OFF`) for every app built with GCC 16.2.
  `examples\CMakeLists.txt` sets it. Only an app that still uses Qt stays at C17, because Qt's gcc 13.1 knows only part of C23
  (`examples\qt\CMakeLists.txt`). CKit builds as C23 with GCC 16.2 and as C17 with gcc 13.1, so its code keeps to what both
  read the same way; an app is free to use all of C23. hina-imui stays C17, since it is public and other compilers build it.
  What is different from C17 when moving an app over:
  - `bool`, `true`, `false`, `nullptr`, `static_assert`, `alignas`, `thread_local`, `constexpr` and `typeof` are words of
    the language: a variable or `#define` of that name no longer compiles.
  - `void f()` means "takes nothing", as `void f(void)` does. Calling it with arguments is an error, and so is a function
    pointer written `void (*fn)()` that is given a function with arguments.
  - New and worth using: `nullptr`, `constexpr` for constants, `#embed "file"` to build a file into the exe, `typeof`,
    `1'000'000`, `0b1010`, `[[nodiscard]]` and `[[maybe_unused]]`, and `= {}` for "all zero".
- **Build system:** CMake 3.31.5 + Ninja 1.12.1 (`cmake -G Ninja`).
- **Compiler flags:**
  - `-Wall -Wextra` during development.
  - **No `-ffast-math`:** parity tests compare against Python/NumPy.
  - **Debug / `-O0` / `-Og` with AVX2:** add `-Wa,-muse-unaligned-vector-move` on MinGW GCC
    (GCC bug 54412: stack alignment for `__m256` spills; see PITFALLS.md).
  - **Release builds:** `-DCMAKE_BUILD_TYPE=Release` (`-O3`), optionally `-flto=<N>` where `N`
    matches core count (never `-flto=auto` on MinGW; see PITFALLS.md).
- **HTTPS on Windows:** prefer WinHTTP (`-lwinhttp`) over OpenSSL: it uses the Windows certificate
  store automatically and adds no DLLs. If you use OpenSSL 1.1 (`C:\Qt\Tools\mingw1310_64\opt\bin`),
  ship `libssl-1_1-x64.dll`, `libcrypto-1_1-x64.dll`, and a `cacert.pem` bundle.

## Qt 6.8.3 and `neonstyle` (old apps only)

New apps use [hina-imui](#ui-without-qt-hina-imui) and GCC 16.2, not this. For an app that still uses Qt, the
`CMakeLists.txt` and `build.bat` to start from are in [examples/qt](examples/qt).
`ckit::neonstyle` wraps Qt 6.8.3 Widgets in a pure C API (`lib/neonstyle.h`), so application
code stays pure C and CMake handles Qt's headers/libraries directly via `find_package(Qt6)`
(no `pkg-config` shim required).

- **Qt 6.8.3 for MinGW** at `C:\Qt\6.8.3\mingw_64`, installed with `aqtinstall`.
- **Configure with CMake + Ninja:**

  ```powershell
  $env:PATH = "C:\Qt\6.8.3\mingw_64\bin;C:\Qt\Tools\mingw1310_64\bin;$env:PATH"
  cmake -S . -B build/release -G Ninja `
    -DCMAKE_BUILD_TYPE=Release `
    -DCMAKE_C_COMPILER="C:/Qt/Tools/mingw1310_64/bin/gcc.exe" `
    -DCMAKE_CXX_COMPILER="C:/Qt/Tools/mingw1310_64/bin/g++.exe" `
    -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/mingw_64"
  cmake --build build/release -j 8
  ```

- **Note on `LINKER_LANGUAGE CXX`:** `ckit::neonstyle` contains C++17 sources linking `Qt6::Widgets`.
  For an executable whose own sources are all `.c` files, set
  `set_target_properties(myapp PROPERTIES LINKER_LANGUAGE CXX)` so CMake links with `g++` (pulling in `libstdc++`).
- **Root launcher & keeping the project root clean:** Start from [examples/qt/CMakeLists.txt](examples/qt/CMakeLists.txt) and [examples/qt/build.bat](examples/qt/build.bat). `ckit_add_root_launcher(<App> <App>_app)` keeps the real Qt binary inside `build\release\<App>_app.exe` and builds a tiny pure-Win32 launcher `<App>.exe` directly in the project root (zero Qt/MinGW DLL imports, no DLLs or plugin folders copied into the root) that prepends `C:\Qt\6.8.3\mingw_64\bin` and `C:\Qt\Tools\mingw1310_64\bin` to `PATH` before launching `<App>_app.exe`. If you ever need a standalone portable bundle later, run `windeployqt --release --no-translations` into a separate `dist\` folder.
- **Headless runs and screenshots** (tests, CI): set `QT_QPA_PLATFORM=offscreen` and
  `QT_QPA_FONTDIR=C:/Windows/Fonts`. Without the font folder, text renders as boxes.

## UI without Qt (hina-imui)

`hina-imui` in this folder is a Git repository of its own. `hina-imui\build.bat` builds its widget demo with GCC 16.2
and starts it, `build.bat only` just builds, `build.bat test` runs its tests, `build.bat docs` also draws the pictures in its docs again (CTest; they are not part of CKit's
runner). An app that already adds `C:/CKit` only needs `target_link_libraries(app PRIVATE hina::imui)` and
`hina_imui_files(app)`. On another PC, clone https://github.com/Hinaichigo25/hina-imui into `C:\CKit\hina-imui`.

**Icons come first** in every app that uses it. A button is an icon with its name on hover; if none fits, draw an SVG rather
than adding a word or a label beside it. `im_button_text` is only for the rare button whose icon cannot say it all. See
"The look" in [DESIGN.md](hina-imui/DESIGN.md).

To build and test it with gcc 16.2, in a folder of its own:
`cmake -S . -B build\gcc16 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=C:/mingw64-16.2/bin/gcc.exe`, then
`cmake --build build\gcc16` and `ctest --test-dir build\gcc16` (with `C:\mingw64-16.2\bin` first on PATH).

It also builds with gcc 14.2 and 16.2 and with Visual Studio 2022 and 2026 (the Build Tools are enough); its README has the
commands. GitHub builds and tests every push with Visual Studio and gcc, and a pushed version tag (`v0.2.0`) also puts the
demo on its Releases page. CKit's own libraries are only used with MinGW.

## Native libraries (GPU and media)

Shared native libraries live in `C:\CKit\native\` (git-ignored):

- `native\onnxruntime\include` and `native\onnxruntime\lib` (`onnxruntime.dll`,
  `onnxruntime_providers_shared.dll`, `onnxruntime_providers_cuda.dll`): `lib/ort.c`
  compiles against this header and loads `onnxruntime.dll` at runtime via `ort_set_dll_dir()`.
- `native\cudnn\bin`: the cuDNN 9 DLLs, for ONNX Runtime's CUDA provider.
- `ckit::gpu` (`ck_gpu_setup`) looks for all of these and for CUDA 12, beside the program first, so an app needs no search of
  its own. An app given to others ships the DLLs beside its exe, or in `onnxruntime\`, `cudnn\` and `cuda\` there.
- The CUDA 12 runtime stays in the CUDA Toolkit (`C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v12.9\bin`).

Models are exported once from Python to ONNX (checking that ONNX output matches PyTorch,
cosine > 0.9999), and whisper uses ggml model files.

## SQLite for `ckit::sql`

CKit does not keep SQLite. `ckit::sql` is built when `CKIT_SQLITE_DIR` names a folder with `sqlite3.c` and `sqlite3.h`;
an app sets it before it pulls CKit in, and then has no SQLite target of its own:

```cmake
set(CKIT_SQLITE_DIR "${CMAKE_SOURCE_DIR}/third_party/sqlite" CACHE PATH "" FORCE)
add_subdirectory("C:/CKit" ckit_build)
target_link_libraries(myapp PRIVATE ckit::sql)   # brings sqlite3.h along
```

Without it CKit looks in `C:\CKit\native\sqlite` (git-ignored; SQLite 3.55.0 is there for CKit's own tests), and leaves
the target and `t_cksql` out if nothing is there. SQLite takes about two minutes to compile, once per build folder.

## Tests

Run them with `.\build.bat test`, which forwards to the shared runner
`C:\CKit\tools\runtests.ps1` (`Get-Help C:\CKit\tools\runtests.ps1 -Detailed` explains every option):

| Command | When | What it does |
| --- | --- | --- |
| `.\build.bat test` | after each edit | builds incrementally with Ninja; runs only the suites whose exe rebuilt since the last passing run |
| `.\build.bat test pyjson, ort` | to pick suites | builds and runs only these; the `t_` prefix is optional; wildcards work |
| `.\build.bat test -Mode full` | before a commit | builds and runs every suite, 8 at once (`-Jobs` sets how many) |
| `.\build.bat test -Mode debug -Suites x` | a crash to step through | configures `build\debug` (`-DCMAKE_BUILD_TYPE=Debug`, `-Wa,-muse-unaligned-vector-move`) and prints the `gdb.exe --args` command |
| `.\build.bat test -Mode check` | after a big refactor | builds with `ninja -k 0` to report every compile error across all suites without running tests |
| `.\build.bat test -Mode memory` | before a commit | builds `build\memory` with `-DCKIT_CHECK_MEMORY=ON`; suites that link `ckit::base` also fail (exit 86) for memory never freed, freed twice or written past its end, and say where |
| `-NoQt` | pure-C repos without Qt | builds with system MinGW and `-DCKIT_BUILD_NEONSTYLE=OFF` into `build\fast-noqt` |
| `-Force` | after changing CMake files or env | deletes the build folder and reconfigures from scratch |

The runner sets `PATH` (Qt, MinGW, OpenSSL), `CMAKE_PREFIX_PATH`, `QT_QPA_PLATFORM=offscreen`
and `QT_QPA_FONTDIR`, runs each suite from the project root, writes stdout to
`tests\bin\logs\<suite>.log` and stderr to `<suite>.err.log`, and prints failures at the end.
Compiler warnings come right before the last line, and again after every run until that file compiles without them. A forgotten
`#include` stops the build of everything that links `ckit::base` (`-Werror=implicit-function-declaration`).
A suite listed in `-PrivateSuites` shows only its `[FAILED]` test names, and with `-Mode memory` the `memory:` lines, which
hold sizes, function names and line numbers, never content.

`t_cktokens` runs the embedding model only when `CKIT_EMBED_DIR` names a folder that holds `arctic_embed.onnx`, `vocab.txt` and
`onnxruntime.dll` (an app's `models` folder); otherwise that one test is skipped.

`t_ckmath` also checks that `ckmath.h` gives the same answers everywhere, with one number made from many results. After changing a method on
purpose, put the new number it prints into the test, and check that a gcc 13 build and a gcc 16 build (`-NoQt`) agree on it. Change the
tables only through `python -I tools/ckmath_tables.py`.

Adopting it in a new project:
- copy [examples/CMakeLists.txt](examples/CMakeLists.txt) so `ckit_add_root_launcher` places the clean `.exe` launcher in the root (with the real app in `build\release\`) and `tests/t_*.c` targets output to `tests\bin`;
- copy [examples/build.bat](examples/build.bat) (updating `APP_NAME`) to build the root launcher + app and run tests via `build.bat test`.
  Both use GCC 16.2 in `C:\mingw64-16.2\bin`.
