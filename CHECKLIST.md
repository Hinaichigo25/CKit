# Conversion checklist

The order of work for a Python → C conversion. Each phase ends in a commit.

## 1. Set up
- [ ] Make a branch (for example `c-rewrite`).
- [ ] `git mv` the Python code into `python/`. The C version goes at the repo root (`src/`, `tests/`).
- [ ] Fix the Python version's paths so it still runs from `python/` against the
      root-level data, for side-by-side comparison.
- [ ] Add `CMakeLists.txt` and `build.bat` from `C:\CKit\examples\` (C23, `ckit::*`, `ckit_add_root_launcher` for a clean zero-DLL root `.exe`, and `build.bat test` calling `C:\CKit\tools\runtests.ps1`).
      They build with **GCC 16.2 in `C:\mingw64-16.2\bin`**: use that compiler for everything in the app (SETUP.md).
- [ ] If there is a UI, build a small smoke window first that exercises every widget/API
      the app will need. The UI is `hina::imui`, not Qt (SETUP.md, "UI without Qt").

## 2. Survey and reference results
- [ ] List every module, data format, setting key and UI behaviour in the Python version.
- [ ] Write a Python script that saves reference results ("golden fixtures") to
      `tests/fixtures/`: tokenizer output, embeddings, query strings, scores, any file or
      JSON the program writes.
- [ ] Export ML models to ONNX once, checking each against PyTorch on real inputs.

## 3. Core (no UI)
- [ ] Port storage first: database schema, file formats, path keys. They must read
      the existing data unchanged.
- [ ] Port one Python test file to one C test file (`tests/t_*.c`, using `ctest.h`).
- [ ] Parity tests compare against the reference results.
- [ ] Open a **copy** of the real data read-only: same row counts, nothing flagged stale.

## 4. Models, processing, search, everything else
- [ ] Port in dependency order, each with tests (and run under AddressSanitizer / Dr. Memory / gdb if needed).
- [ ] Note any place the output can't match exactly (different library, different RNG).

## 5. UI
- [ ] Port each window and panel; keep the same shortcuts and settings keys (or a new
      settings key, so both versions can be installed side by side).
- [ ] Take offscreen screenshots with a throwaway data folder, not the user's data.
- [ ] Verify loops creating buttons/callbacks pass distinct per-item userdata (never a pointer to a mutated loop variable).

## 6. Finish
- [ ] `build.bat`: configures/builds `build\release\<App>_app.exe` and the clean zero-DLL root launcher `<App>.exe` (no Qt DLLs or plugin folders in the root).
- [ ] Compare speed and memory against the Python version.
- [ ] Data migrations (if the new version changes a format): a backup first, a
      read-only `--counts` style command to check before and after, and a guard so it
      can't run twice.
- [ ] Merge, then retire `python/`.
- [ ] Add what you learned to PITFALLS.md, and move any module a second project now
      needs into `lib/`.
