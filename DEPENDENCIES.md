# Dependencies

Everything the C conversions use or have used, whether or not it is copied into
this folder. Most of it lives elsewhere on this machine. The **Where** column says where.

## Compiler and build tools

| Name | Version | Where | How to get it | Notes |
| --- | --- | --- | --- | --- |
| MinGW-w64 gcc (Qt's) | 13.1.0 | `C:\Qt\Tools\mingw1310_64\bin` | `aqt install-tool windows desktop tools_mingw1310` | Only for an app that still links Qt 6.8.3 (`ckit::neonstyle`). Never mix with system gcc 14. |
| MinGW-w64 gcc (WinLibs, UCRT) | 16.2.0 (MinGW-w64 14.0.0, binutils 2.47, gdb 18.1) | `C:\mingw64-16.2\bin` | Brecht Sanders WinLibs, release 3 | **The compiler for every new app** (`examples\build.bat`, `runtests.ps1 -NoQt`). Its programs need no MinGW DLL. No zlib headers. Do **not** mix with Qt 6.8.3. |
| System MinGW-w64 gcc / Clang | gcc 14.2.0 / clang 19.1.7 | `C:\mingw64\bin` | Brecht Sanders WinLibs | The earlier compiler for pure-C projects; still passes every test (`-NoQt -SysMingwDir C:\mingw64\bin`). Do **not** mix with Qt 6.8.3. |
| Visual Studio Build Tools | 2022 (cl 19.44), 2026 (cl 19.50) | `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools`, `...\18\BuildTools` | Microsoft | Only to check that hina-imui builds with it; needs a Windows SDK (10.0.26100 here) |
| CMake | 3.31.5 | on PATH (also `C:\Qt\Tools\CMake_64`) | | Generator `-G Ninja` |
| Ninja | 1.12.1 | on PATH (also `C:\Qt\Tools\Ninja`) | | Parallel incremental builds |
| mpmath | any recent | Python (pip) | `pip install mpmath` | Only to make `lib/ckmath_tables.h` again with `tools/ckmath_tables.py` |
| libquadmath | with gcc | both MinGWs | comes with gcc | 128-bit numbers, only for `tests/t_ckmath.c` to compare with; no app links it |
| aqtinstall | 3.3.0 | Python 3.13 (pip) | `pip install aqtinstall` | Installs Qt and its MinGW |
| runtests | — | `C:\CKit\tools\runtests.ps1` | in this repo | Shared CMake+Ninja test runner; a project's `build.bat test` wraps it (SETUP.md, "Tests") |
| neonstyle | — | `C:\CKit\lib\neonstyle.h`, `lib/neonstyle/` | in this repo | Dark neon Qt 6 widgets behind a pure C API (`ckit::neonstyle`) |
| pyjson | — | `C:\CKit\lib\pyjson.h`, `lib/pyjson.c` | in this repo | Python-compatible `json.dumps`, `repr(float)`, `round`, `format(g)` (`ckit::pyjson`) |
| ort | — | `C:\CKit\lib\ort.h`, `lib/ort.c` | in this repo | ONNX Runtime C API bindings (`ckit::ort`, CUDA + CPU fallback); compiles against `native\onnxruntime\include` |
| ctest.h | — | `C:\CKit\lib\ctest.h` | in this repo | Single-header C unit test harness |
| CUDA Toolkit | 12.9 used (11.0, 12.6, 12.8, 13.0 also installed) | `C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA` | NVIDIA | To build `whisper.cpp` with CUDA and supply v12.9 runtime DLLs |
| Python | 3.13.12 | on PATH | | One-time model export and golden reference fixtures only; not at runtime |

## C / C++ libraries (replacing runtime dependencies)

| Concern | C library / API | Where / How | Notes |
| --- | --- | --- | --- |
| GUI & dark neon widgets | Qt 6.8.3 + `ckit::neonstyle` | `C:\Qt\6.8.3\mingw_64`, `C:\CKit\lib` | Pure C API in `neonstyle.h`; C++17 impl in `lib/neonstyle/` |
| GUI without Qt (`hina::imui`) | Win32 + Direct2D + DirectWrite | Built into Windows; code in `hina-imui` (own repository), 0.5.5 | Links `d2d1 dwrite ole32 uuid windowscodecs imm32 dwmapi shell32`; ships no DLLs. See [hina-imui](hina-imui/README.md) |
| JSON & Python float text | `ckit::pyjson` | `C:\CKit\lib\pyjson.h` | Byte-for-byte `json.dumps` / `repr(float)` |
| ONNX inference | `ckit::ort` | `C:\CKit\lib\ort.h` | Runtime `LoadLibraryW` of `onnxruntime.dll` |
| NVIDIA card for ONNX Runtime | `ckit::gpu` (`ckgpu.h`), over `nvml.dll` | `C:\CKit\lib`; `nvml.dll` comes with NVIDIA's driver | Finds ONNX Runtime, cuDNN 9 and CUDA 12 at runtime; links none of them |
| SQLite + FTS5 | SQLite amalgamation (`sqlite3.c`, `sqlite3.h`), used through `ckit::sql` (`cksql.h`) | The two files stay in the app's `third_party\sqlite\`; `CKIT_SQLITE_DIR` points CKit at them (SETUP.md). CKit's own tests use a copy in `C:\CKit\native\sqlite` (3.55.0, git-ignored) | CKit compiles it with FTS5, `THREADSAFE=1`, `DEFAULT_WAL_SYNCHRONOUS=1`, `DQS=0`, `OMIT_DEPRECATED` |
| Language models | `ckit::chat` (`ckchat.h`), over `ckit::http` | `C:\CKit\lib` | OpenAI-style servers (llama-server, Ollama, LM Studio) and Claude's Messages API (`anthropic-version: 2026-10-21`) |
| Keys and tokens kept on disk | `ckit::secret` (`cksecret.h`), over Windows DPAPI (`crypt32.lib`) | `C:\CKit\lib`; DPAPI is built into Windows | Readable only by the same Windows account on the same PC |
| Crash reports | `ckit::crash` (`ckcrash.h`), over `dbghelp.dll` | `C:\CKit\lib`; `dbghelp.dll` is part of Windows | Writes a `.txt` and a `.dmp`; `addr2line` (beside gcc) turns its addresses into lines |
| gzip, zlib, zip | `ckpack.h` in `ckit::base` | `C:\CKit\lib` | Packs and unpacks; own deflate and inflate, no zlib to ship |
| Images (PNG, JPEG, GIF, BMP, TIFF, WebP; HEIC and AVIF where Windows has the extension) | `ckit::image` (`ckimage.h`), over WIC | `C:\CKit\lib`; WIC is built into Windows | Links `windowscodecs ole32 oleaut32 uuid`. Writes PNG, JPEG, BMP, TIFF |
| Audio files and playback | `ckit::audio` (`ckaudio.h`), over Media Foundation (decoding, FLAC and AAC writing) and WASAPI (speakers) | `C:\CKit\lib`; both are built into Windows | Links `mfplat mfreadwrite mfuuid ole32 shell32 shlwapi uuid`. WAV is read and written by our own code. No ffmpeg needed for MP3, FLAC, M4A, WMA |
| Updates from GitHub releases | `ckit::update` (`ckupdate.h`), over `ckit::http` | `C:\CKit\lib` | A release is a zip of the program's folder; GitHub's `digest` (SHA-256) is checked |
| A cache folder | `ckcache.h` in `ckit::base` | `C:\CKit\lib` | |
| Search as people type | `cksearch.h` in `ckit::base` | `C:\CKit\lib` | `cksearch_tables.h` comes from Python's `unicodedata` (Unicode 15.1.0) through `tools\cksearch_tables.py` |
| Watching a folder | `ckwatch.h` in `ckit::base`, over `ReadDirectoryChangesW` | `C:\CKit\lib` | |
| HTTP / HTTPS | `ckit::http` (`ckhttp.h`), over WinHTTP (`winhttp.lib`) | `C:\CKit\lib`; WinHTTP is built into Windows | Uses the Windows trust store and proxy, so no `cacert.pem` and no DLL. OpenSSL 1.1 (`C:\Qt\Tools\mingw1310_64\opt\bin`) only if a server needs something WinHTTP lacks |
| Threads & locks | `ckthread.h` in `ckit::base` (threads, `ck_lock`, `ck_wait`, `ck_queue`), `ckparallel.h` for loops | `C:\CKit\lib`; Win32 underneath (`_beginthreadex`, `SRWLOCK`, `CONDITION_VARIABLE`) | A `ck_lock` is not reentrant: take it once, at the outermost level. `<stdatomic.h>` stays the standard one |
| SIMD (AVX2) | `<immintrin.h>` | Built into GCC/Clang (`-mavx2 -mfma` or target attribute) | Compile Debug with `-Wa,-muse-unaligned-vector-move` (GCC bug 54412) |
| Hashing (SHA-1 / SHA-256) | `ckhash.h` in `ckit::base`, over Windows CNG (`bcrypt.lib`) | `C:\CKit\lib`; CNG is built into Windows | Also Base64, hex and secret random bytes. Only programs that call it load `bcrypt.dll` |
| Settings an app saves | `ckit::settings` (`cksettings.h`) | `C:\CKit\lib` | One JSON file, safe for several windows of one app |
| TOML / INI config a person writes | `ckconfig.h` in `ckit::base` | `C:\CKit\lib` | Own TOML 1.0 reader; replaces `tomlc99` |
| CSV | `ckcsv.h` in `ckit::base` | `C:\CKit\lib` | Reads and writes what Excel and Python's `csv` do |
| Command-line arguments | `ckargs.h` in `ckit::base` (`ck_args` in `ckrun.h` gives them in UTF-8) | `C:\CKit\lib` | |
| A page of the app in the browser, a sign-in's answer | `ckit::serve` (`ckserve.h`), over Winsock (`ws2_32.lib`) | `C:\CKit\lib`; Winsock is built into Windows | 127.0.0.1 only, http |
| Text tokens and embeddings (BERT) | `ckit::tokens`, `ckit::embed` | `C:\CKit\lib` | The model (`arctic_embed.onnx`), its `vocab.txt` and `onnxruntime.dll` stay with the app. `tests\fixtures\tokens\vocab.txt` is the word list of Snowflake/snowflake-arctic-embed-m-v1.5 (Apache 2.0), for the tests |
| Vector search | `ckvec.h` in `ckit::base` | `C:\CKit\lib` | float32 or float16 rows; AVX and F16C when the processor has them, the same results without |
| Matrix products, eigenvectors, PCA | `cklinalg.h` in `ckit::base` | `C:\CKit\lib` | AVX2 and FMA when the processor has them; the last digits differ without |

## Qt

| Name | Version | Where | Notes |
| --- | --- | --- | --- |
| Qt for MinGW | 6.8.3 | `C:\Qt\6.8.3\mingw_64` | Installed with aqtinstall / MaintenanceTool |
| Modules commonly used | | | `Core`, `Gui`, `Widgets`, `Multimedia`, `Svg` |
| windeployqt | 6.8.3 | `C:\Qt\6.8.3\mingw_64\bin` | Copies Qt DLLs beside a release `.exe` |
| MinGW runtime DLLs | 13.1 | `C:\Qt\6.8.3\mingw_64\bin` | `libstdc++-6.dll`, `libgcc_s_seh-1.dll`, `libwinpthread-1.dll`: ship with the exe |

## Native libraries (loaded at runtime)

Shared native binaries live in `C:\CKit\native\<name>` (git-ignored):

- `native\onnxruntime\include` and `native\onnxruntime\lib` (`onnxruntime.dll`, `onnxruntime_providers_shared.dll`, `onnxruntime_providers_cuda.dll`; v1.32.0): `lib/ort.c` compiles against this header and loads `onnxruntime.dll` at runtime.
- `native\cudnn\bin`: cuDNN 9 DLLs (`cudnn64_9.dll` etc.), needed by ONNX Runtime's CUDA execution provider.
- CUDA runtime DLLs (12.9): `C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v12.9\bin`.

Other per-project native libraries (kept in a project's `third_party\` until a second project needs them):

| Name | Version | How to get it | Notes |
| --- | --- | --- | --- |
| whisper.cpp | 1.9.x, built from source | `git clone` + CMake with `-DGGML_CUDA=ON -DCMAKE_CUDA_ARCHITECTURES=86;120` | `whisper.dll`, `ggml*.dll` (incl. `ggml-cuda.dll`); arch 86 = RTX 3060, 120 = RTX 5080 |
| FFmpeg (shared) | 8.1.4 (`avcodec-62`, `avformat-62`, `avutil-60`, `swresample-6`) | gyan.dev / BtbN shared build | Shared DLLs + `include/` for C bindings |
| SQLite amalgamation | 3.x | sqlite.org | Compile `sqlite3.c` with `-DSQLITE_ENABLE_FTS5` |

## Fonts

In `hina-imui\ui\fonts`, each with its licence file (SIL Open Font License 1.1: free to ship with an app, licence included).

| Name | Used for | From |
| --- | --- | --- |
| Departure Mono 1.500 | All UI text in hina-imui | departuremono.com; the `.otf` converted to `.ttf` with fontTools |
| BIZ UDPGothic | Japanese in hina-imui | Google Fonts (`ofl/bizudpgothic`) |

Fonts that come with Windows (Yu Gothic UI, MS Gothic) are Microsoft's: never copy them here or ship them with an app.

## Python (one-time tools only)

Needed only to export ONNX models and generate golden reference fixtures in `tests/fixtures/`,
never at runtime (pytorch, transformers, numpy, soundfile, scikit-learn, etc.).

## Hardware assumed

- RTX 5080 (compute 12.0), plus an RTX 3060 (8.6) in the same machine.
- AVX2 CPU.
