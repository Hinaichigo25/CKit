# Moving an app over to `ckit::base`

Read this, then the notes for your app: [OverReactionTrader](OverReactionTrader.md). AudioSimSearch and HinaViewer have moved
over, and their notes are gone. Written 2026-12-19, and added to the same day: deleting folders, the Recycle Bin, searching without capitals, `ck_map_get`, `started`, `ck_show_file`, `ck_read_file_max`, `ck_reason`. Added 2026-12-22: text helpers, `CK_FMT`, `cktime.h`, `ckhash.h`, `ckthread.h`, `ckhttp.h`. Added 2026-12-23: `cksay.h`, `ckjob.h`, `ckunpack.h`, `cksearch.h`, `ckwatch.h`, streams and downloads in `ckhttp.h`, `ckchat.h`, `cksecret.h`, `ckcrash.h`, `cksql.h`. Added 2026-12-24: `ckunpack.h` became `ckpack.h` and packs too; `ckconfig.h`, `ckcache.h`, `ck_http_cached`, `ckimage.h`, `ckaudio.h`, `ckupdate.h`. Added 2026-12-25: `ck_memory_now`, `ck_file_uncache`, `ck_percentile`, `DIST` and `KEEP_PATH` for the root launcher; `cklinalg.h`, `ckgpu.h`, `optimized_dir` and `optimize` in `ort.h` (`cache` in `ckembed.h`), `stop` in `ck_http_how`, `ck_settings_list_add` and `_remove`, `ck_say_day_ago`, `ck_say_ago_short`, `ck_copy_tree`, `ck_worker`, `ck_map_find_n` and `_add_n`, `ck_utf8_next_n`, `pyj_dumps_utf8`, `pyj_object_del`, `ck_sql_text_len` and the value kinds `t` and `v` in `cksql.h`; packing gives NULL instead of ending the program when memory runs out. The apps were only read, so check that a named line still exists.

## What it is

`ckit::base` and `ckit::json` are our own small standard library. Each header in [lib](../lib) explains itself:

| Header | For |
| --- | --- |
| `base.h` | memory, growing text, UTF-8, files, reasons for failures, strict and fast numbers |
| `ckjson.h` | reading JSON |
| `cksort.h`, `ckmap.h`, `ckparallel.h` | sorting, lookup tables, threads |
| `ckpath.h` | paths, listing and deleting folders, the Recycle Bin, texts without regard to capitals, the settings and temp folders |
| `ckrun.h` | running other programs, `ck_args` |
| `cklog.h` | a log file |
| `ckmath.h` | all of `math.h`, lerp and clamp, averages, random numbers |
| `cktime.h` | dates as day numbers, UTC and local time, time stamps as text both ways, `ck_sleep` |
| `ckhash.h` | SHA-1, SHA-256, hex, Base64, secret random bytes and text |
| `ckthread.h` | threads, locks, waiting and waking, a queue between threads |
| `ckhttp.h` (target `ckit::http`) | web requests and downloads |
| `ckargs.h` | a program's arguments: plain words, flags, options with a value |
| `cksay.h` | sizes, counts, percents, durations and "5 minutes ago" as text |
| `ckjob.h` | background work with progress, a status line, pause and cancel; a line that runs a few at a time |
| `ckpack.h` | gzip, zlib and zip files, packed and unpacked; CRC-32 (was `ckunpack.h`) |
| `ckconfig.h` | TOML and `.ini` files a person writes, with fallbacks and a list of what is wrong |
| `ckcache.h` | a folder of things that can be made again, with size and age limits |
| `ckimage.h` (target `ckit::image`) | pictures: read, write, resize, crop, turn, animation frames, thumbnails |
| `ckaudio.h` (target `ckit::audio`) | sound: read, write, convert, play and mix, files played as they are read |
| `ckupdate.h` (target `ckit::update`) | new versions from GitHub releases, installed while running, with a way back |
| `cksearch.h` | search that forgives capitals, accents, word order and typing slips |
| `ckwatch.h` | what was added, changed, removed or moved in a folder |
| `ckchat.h` (target `ckit::chat`) | a conversation with a language model, answered piece by piece |
| `cksecret.h` (target `ckit::secret`) | keys and tokens in a file only this Windows account can read |
| `ckcrash.h` (target `ckit::crash`) | a report and a dump when the program crashes |
| `cksql.h` (target `ckit::sql`) | SQLite: safe opening, kept statements, upgrades with a backup |
| `ckcsv.h` | tables as Excel and Python's `csv` read and write them |
| `ckvec.h` | scoring rows of numbers against a question, the best few, float16 rows |
| `cklinalg.h` | fast products of tables, eigenvectors, PCA |
| `ckgpu.h` (target `ckit::gpu`) | the DLLs ONNX Runtime needs for an NVIDIA card, and which card |
| `cksettings.h` (target `ckit::settings`) | an app's settings in one JSON file |
| `ckserve.h` (target `ckit::serve`) | a small web server only this PC can reach, `ck_open_url` |
| `cktokens.h`, `ckembed.h` (targets `ckit::tokens`, `ckit::embed`) | BERT tokens, and texts as numbers that say what they mean |

## How to move over

1. Run `build.bat test -Mode full` first and keep the result. Save the app's real output too, to compare with later.
2. Link `ckit::base` (and `ckit::json`) in `CMakeLists.txt`. Every name starts with `ck_`, so old and new live side by side.
3. Move one group at a time (files, then sorts, then JSON, ...) and run the tests after each. Delete the old helper once
   nothing uses it.
4. Run `build.bat test -Mode memory`. It reports memory never freed, freed twice or written past its end, with the lines.
   Expect it to find old mistakes too, not only new ones.
5. Compare the app's output with what you saved.

Don't change behaviour and helpers in one step: a difference should have one possible cause.

## What behaves differently

- **A forgotten `#include` is now an error**, not a warning, in everything that links `ckit::base`. `build.bat test` also shows the
  compiler's warnings until they are fixed.
- **In a small message, show `ck_reason()`**: "another program is using it", without the path that `ck_error()` starts with.
- **Failures have a reason.** After `false`, `NULL` or -1, show `ck_error()`. `ck_missing()` tells "no such file" from the rest.
- **Paths are UTF-8** and may be longer than 260 characters. Code that used the `...A` Windows functions or plain `fopen`
  read names in the old Windows code page.
- **`ck_replace_file` waits for the disk**, so a save survives a power cut. That is slower: don't use it for hundreds of small files.
- **`ck_list_folder` gives everything or fails.** The order is Windows' own, as before.
- **`ck_parse_num` and `ck_parse_int` refuse what `atof` and `atoi` let through.** The app has to decide what an empty or broken
  value means. `ck_strtod` is the drop-in replacement, with exactly the old results.
- **Sorts keep the order of equal items.** `qsort` doesn't, so ties can come out in another order than before.
- **`ckmath.h` can differ from `math.h` in the last digit.** Where results are stored or compared exactly, swap one function at a
  time and compare. It gives the same answer on every PC, so after the move results agree between machines. `ck_mean`, `ck_stddev` and
  `ck_median` of nothing are "not a number" (`isnan`). Don't swap functions just to swap them: it pays where a loop calls them often.
- **`CK_FMT` and `CK_COPY` say when text did not fit**, where `snprintf` and `strcpy` cut it or write past the end. They only take
  an array: for a pointer and a size, call `ck_fmt` and `ck_copy`. The app has to decide what a cut means; for a path it is a failure.
- **`ck_http` is true only for an answer from 200 to 299.** For a 404 that means "not there", look at `status`. Its time limit
  holds (WinHTTP's own does not), a request with a token follows no redirect, and messages leave out what follows a `?`.
- **A `ck_lock` taken twice by the same thread waits forever**, where a `CRITICAL_SECTION` allowed it. Take it once, at the
  outermost level.
- **`ck_wait` can return without a wake**: ask in a loop whether what you wait for is there.
- **`ck_sleep(0.001)` really waits a millisecond.** `Sleep(1)` waited about 15, so a loop that relied on that runs faster now.
- **A text without a time zone is UTC for `ck_parse_stamp`** and this PC's clock for `ck_parse_local`. Weekdays count from Monday as 0.
- **`ck_vec_scores` adds up in `ck_dotf`'s order**, which is the same on every PC but not the order of a kernel with FMA: scores
  can differ from the old ones in the last digits. Compare ranks, not bits, when moving a search over. `ck_mat_mul_t` has FMA.
- **`ck_gpu_use` has to come before the first model**, and its card is then device 0. Any `device_id` an app worked out itself goes.
- **`ck_rand` is its own sequence.** Where saved results depend on the old numbers (a seeded shuffle, a sample), keep the old
  generator or accept new results once.
- **`ck_csv` makes every row as wide as the widest line** and skips empty lines.
- **`ck_settings_save` writes only what was set to a new value**, so setting everything in every frame is fine. A text from
  `ck_settings_text` is gone after the next change or save: copy it.
- **`ck_sql_open` turns on the log beside the file (WAL) and foreign keys.** A database made without them changes how it is
  kept on the first open, and rows that point nowhere are refused from then on. Open with `.as_it_is = true` to leave both alone,
  and run `ck_sql_check` once to see whether old rows would be refused. `ck_sql_run` wants exactly one value per `?`.
- **`ck_sql_upgrade` counts in SQLite's `user_version`.** An app that kept its version in a table of its own sets
  `ck_sql_set_version` once from that table, and keeps writing the table for as long as old versions of the app may open the file.
- **A `ck_secret` file is the same bytes DPAPI gave before**, so files written by an app's own DPAPI code still load.
- **`ck_watch_next` gathers a save into one change** and tells it a quarter second after the file was last touched.
- **`ck_crash_watch` takes the place of an app's own `SetUnhandledExceptionFilter`.** What the old handler logged goes into
  `ck_crash_note` beforehand ("reading D:\a.png"), since nothing of the app runs once it has crashed.
- **Crash reports and `.dmp` files hold file names and pieces of memory**: as private as the data.
- **Memory from `ck_` functions is freed with `free`**, except pieces of an arena, a `ck_json` or a `ck_files`.
