# lib

Shared C libraries (C23 with GCC 16.2, C17 with Qt's gcc 13.1) and headers for CKit projects. See the "Shared code" section
of the top-level [README.md](../README.md) for details and future candidates.

Projects pull them in via CMake (`add_subdirectory("C:/CKit" ckit_build)`):

```cmake
target_link_libraries(myapp PRIVATE ckit::pyjson ckit::ort ckit::neonstyle)
```

- `ckit::base` — pure C (`base.h`, `base.c`): memory, text, UTF-8, files, fast number text;
  also `cksort.h`, `ckmap.h` (lookup table), `ckparallel.h` (threads), `ckpath.h` (paths, folders, deleting, the Recycle Bin), `ckrun.h`
  (other programs), `cklog.h`, `cktime.h` (dates, moments, `ck_sleep`), `ckhash.h` (SHA-1, SHA-256, Base64, secret random bytes), `ckthread.h` (threads, locks, a queue), `ckargs.h` (a program's arguments), `ckcsv.h` (tables as Excel reads them), `ckvec.h` (scoring rows of numbers and picking the closest), `cklinalg.h` (fast products of tables, eigenvectors, PCA), `ckmath.h` (all of `math.h`, lerp, averages, random numbers; `ckmath_tables.h` is made by `tools/ckmath_tables.py`), `cksay.h` (sizes, counts, durations and "5 minutes ago" as text), `ckjob.h` (background work with progress, pause and cancel), `ckpack.h` (gzip, zlib and zip, packing and unpacking), `ckconfig.h` (TOML and .ini files a person writes), `ckcache.h` (a folder of things that can be made again, with a size limit), `cksearch.h` (search that forgives accents and typing slips; `cksearch_tables.h` is made by `tools/cksearch_tables.py`), `ckwatch.h` (what changes in a folder), and `ckmemcheck.c` (memory mistakes, only in `-Mode memory` builds)
- `ckit::http` — pure C (`ckhttp.h`, `ckhttp.c`): web requests, answers read while they arrive, and downloads that go on where they stopped, through WinHTTP, which is part of Windows
- `ckit::chat` — pure C (`ckchat.h`, `ckchat.c`): a conversation with a language model (llama-server, Ollama, LM Studio, Claude), answered piece by piece
- `ckit::image` — pure C (`ckimage.h`, `ckimage.c`): pictures read, written, resized, turned, thumbnails; through WIC, which is part of Windows
- `ckit::audio` — pure C (`ckaudio.h`, `ckaudio.c`, and `ckaudio_out.c` for the speakers): sound read, written, converted, played and mixed; through Media Foundation and WASAPI, which are part of Windows
- `ckit::update` — pure C (`ckupdate.h`, `ckupdate.c`): a program that fetches and installs its own new versions from GitHub releases; brings `ckit::http`
- `ckit::secret` — pure C (`cksecret.h`, `cksecret.c`): keys and tokens in a file only this Windows account can read
- `ckit::crash` — pure C (`ckcrash.h`, `ckcrash.c`): a report and a dump when the program crashes
- `ckit::sql` — pure C (`cksql.h`, `cksql.c`): SQLite opened safely, with upgrades and backups; needs `CKIT_SQLITE_DIR` (SETUP.md)
- `ckit::settings` — pure C (`cksettings.h`, `cksettings.c`): an app's settings in one JSON file that several windows can share
- `ckit::serve` — pure C (`ckserve.h`, `ckserve.c`): a small web server only this PC can reach, and `ck_open_url`
- `ckit::tokens` — pure C (`cktokens.h`, `cktokens.c`, `cktokens_tables.c`): text as the numbers a BERT model reads
- `ckit::embed` — pure C (`ckembed.h`, `ckembed.c`): a text as the numbers that say what it means, through `ckit::tokens` and `ckit::ort`
- `ckit::json` — pure C (`ckjson.h`, `ckjson.c`): reads JSON into `pyjson` values
- `ckit::pyjson` — pure C (`pyjson.h`, `pyjson.c`)
- `ckit::ort` — pure C (`ort.h`, `ort.c`), dynamically loads `onnxruntime.dll`
- `ckit::gpu` — pure C (`ckgpu.h`, `ckgpu.c`): finds the DLLs ONNX Runtime needs for an NVIDIA card, and picks the card
- `ckit::neonstyle` — pure C API (`neonstyle.h`) backed by C++17 + `Qt6::Widgets`
- `ctest.h` — single-header unit test harness (`lib/ctest.h`)
- `winlaunch.c` — the small launcher `ckit_add_root_launcher()` builds in a project's root

Apps also get `hina::imui` this way, the UI without Qt: see [hina-imui](../hina-imui/README.md).
