# CKit

Shared notes, tools and C libraries for converting Python programs to C.

The conventions here grew out of earlier Windows/Qt/ONNX conversions (AudioSimSearch,
overreaction, Rec Room Painter, SteamGameIndex), adapted for C23 + CMake + Ninja.

## What is here

| Path | What it is |
| --- | --- |
| [DEPENDENCIES.md](DEPENDENCIES.md) | Every dependency in use: version, where it is installed, how to get it |
| [SETUP.md](SETUP.md) | The toolchain that works: GCC 16.2 in `C:\mingw64-16.2\bin` for every new app, CMake, Ninja, CUDA libraries, build settings; Qt 6.8.3 for old apps |
| [PITFALLS.md](PITFALLS.md) | Mistakes already made once, with the fix for each |
| [CHECKLIST.md](CHECKLIST.md) | The order of work for a conversion |
| [hina-imui](hina-imui/README.md) | Our own UI without Qt. A separate Git repository in this folder ([on GitHub](https://github.com/Hinaichigo25/hina-imui)), so it is not part of CKit's history |
| [tools/runtests.ps1](tools/runtests.ps1) | The shared test runner: builds and runs a project's `tests\t_*.c` suites via CMake + Ninja, skips unchanged ones, and has fast, full, debug, check and memory modes (see SETUP.md, "Tests") |
| [lib](lib) | Shared C libraries and headers (see below) |
| [examples](examples) | Starter `CMakeLists.txt` and `build.bat` for a new app (GCC 16.2, `hina::imui`, `ckit_add_root_launcher`, `build.bat test`); `qt/` has the starters for an app that still uses Qt, and `neondemo.c` shows the neon Qt style |
| [CMakeLists.txt](CMakeLists.txt) | Builds `ckit::base`, `ckit::json`, `ckit::pyjson`, `ckit::ort`, `ckit::gpu`, `ckit::neonstyle`, `hina::imui` (if its folder is there), `neondemo`, and CKit's own `tests/` |
| [handoff](handoff) | What each app can replace with `ckit::base`, for whoever works on that app |
| [CLAUDE.md](CLAUDE.md) | Instructions for Claude sessions working on a conversion |

## Shared code (`lib/`)

`lib/` holds modules that more than one project uses, or that every app should share
(like the style). Otherwise a module moves in here when a **second** project needs it,
not before. Until then it stays in the project it was written for. Copying a module in
early tends to add options no project uses.

### In `lib/` now

**`neonstyle`** (`lib/neonstyle.h` + `lib/neonstyle/`): the 1991 CyberMac Platinum retro cyberpunk look for Qt 6 apps behind
a pure C API (`ckit::neonstyle`). C++17 implementation against `Qt6::Widgets`; C callers
only include `neonstyle.h`.

| File / group | What it is |
| --- | --- |
| `neonstyle.h` | Pure C public API: colour macros (`NS_*`), `ns_rating_*`, `ns_app_*`, `ns_widget_*`, `ns_box_*`, `ns_titlebar_*`, `ns_button_*`, `ns_facet_list_*`, `ns_chip_flow_*`, `ns_seek_track_*`, `ns_hint_line_*`, `ns_post_wakeup` |
| `neonstyle/theme.cpp` | Solid dark purple background, `Candara` / `JetBrains Mono` font setup, Fusion palette and Platinum stylesheet (`ns_apply_theme()`), app/window/layout wrappers, `ns_post_wakeup` |
| `neonstyle/neonbutton.cpp` | Platinum beveled buttons (`NS_BK_PINK` default outer ring, yellow `NS_BK_GOLD`, sculpted 3D plastic keycaps) and sunken-active `-3..+3` rating tiles with hearts/sparkles |
| `neonstyle/widgets.cpp` | Painted widgets: `PlatinumTitleBar` (pinstripe header), `FacetList` (sunken cobalt listbox, blue selection, Mac striped scrollbar), `ChipFlow` (green pills with yellow keys), `SeekTrack` (segmented rainbow + grooved gold thumb), `HintLine` |

- Call `ns_apply_theme()` once after `ns_app_create(&argc, argv)`.
- The look is set by colour defines in `neonstyle.h` and the styles in `theme.cpp` / `neonbutton.cpp` / `widgets.cpp`.
  **Changing them changes every app that uses the style.**
- [examples/neondemo.png](examples/neondemo.png) shows what it looks like.

**`base`** (`lib/base.h`, `lib/base.c`, target `ckit::base`): what C's standard library lacks or does slowly. Every name
starts with `ck_`, so an app can move over one file at a time. Paths and text are UTF-8; growing types start empty with `{0}`.

| Group | What it does |
| --- | --- |
| `ck_alloc`, `ck_strdup`, `CK_PUSH` | Memory that never returns NULL, and appending to any array |
| `ck_arena` | Many small pieces freed together, about 8 times faster than `malloc` and `free` |
| `ck_text`, `ck_format`, `ck_list` | Growing text, text made like `printf`, a list of texts |
| `ck_split`, `ck_split_lines`, `ck_join_list`, `ck_trim`, `ck_replace` | Text into pieces and back, without the spaces around it, with one part swapped for another |
| `CK_FMT`, `CK_COPY` | Text into a fixed buffer, in place of `snprintf` and `strcpy`: false with the reason when it was cut, and never half a character |
| `ck_seconds` | A precise clock for measuring how long something takes |
| `ck_memory_now`, `ck_file_uncache` | The memory this program uses, now and at most; and making Windows forget a file, to time a cold start |
| `ck_utf8_*`, `ck_wide`, `ck_narrow` | UTF-8 characters, and UTF-16 for Windows |
| `ck_read_file`, `ck_replace_file`, `ck_make_dirs`, ... | Files with any name, also past 260 characters; saving that never leaves half a file |
| `ck_error`, `ck_missing`, `ck_fail` | Why the last call failed, in words: "Can't write D:\a.txt: the disk is full" |
| `ck_parse_num`, `ck_parse_int` | Reading numbers strictly: "", "n/a" and "12,5" are refused, where `atof` and `atoi` give 0 or 12 |
| `ck_strtod`, `ck_int_text`, `ck_fixed_text` | `strtod`, `"%lld"` and `"%.*f"` with exactly the same results, faster |

Median ms for a million items (9 runs, gcc 13.1 `-O3`, MinGW's own number functions as the standard ones):

| | Standard | `base` |
| --- | --- | --- |
| Read prices (`123.45`) | 239 | 9.2 |
| Read 17-digit numbers | 387 | 25 |
| Write with 2 decimals | 310 | 14 |
| Write whole numbers | 34 | 12 |
| Small memory pieces, then free | 71 | 8.7 |

The same target has more, each with a header of its own:

| Header | What it does |
| --- | --- |
| `cksort.h` | `CK_SORT_FN(name, type, a->x < b->x)` makes a sort with the comparison built in; `ck_sort` takes what `qsort` takes; `ck_sort_doubles`, `ck_sort_texts`. All stable: equal items keep their order |
| `ckmap.h` | `ck_map`: a lookup table from texts to whole numbers that remembers the order keys were added in; `ck_map_get` looks one up in one step, `ck_map_find_n` and `ck_map_add_n` take keys by their length |
| `ckparallel.h` | `ck_parallel` splits number work over the cores; `ck_each` runs jobs that mostly wait, so many at a time; `ck_worker` numbers the threads, for scratch space without a lock |
| `ckpath.h` | Pieces of a path, comparing names like Windows does, `ck_list_folder` (all of a folder or a failure, never half), `ck_move`, `ck_find_nocase` and `ck_lower` in any alphabet, `ck_copy_tree`, `ck_remove_tree` (never follows a link), `ck_recycle` (never deletes for good), `ck_show_file` (in Explorer, selected), the program's, settings and temp folders |
| `ckrun.h` | `ck_run`: another program to its end, with exact arguments, its input and outputs, a time limit, and nothing left running; `started` and `timed_out` tell why there is no exit code; `ck_args`: our own arguments in UTF-8; `ck_first_copy` for "only one copy runs", and `ck_program_lock`: a lock that several programs share for a file they all change |
| `ckargs.h` | `ck_cmd`: the words after a program's name as plain words, flags and options with a value (`--price 2.47` or `--price=2.47`), with unknown options and missing values refused in words |
| `ckcsv.h` | `ck_csv`: tables as Excel and Python's `csv` read and write them (quotes, line ends inside a cell, the UTF-8 mark, `;` or tabs if asked), every row filled up to the same width; `ck_csv_row` writes |
| `ckvec.h` | Searching by closeness: `ck_vec_scores` scores many rows of numbers against questions (also rows kept as half-size float16, converted on the way), `ck_vec_top` picks the best few, `ck_vec_unit`, `ck_half_to_float` and back. The same bits on every PC; 200,000 rows of 768 take 9 ms as float16 and 18 ms as float32, which is as fast as the memory delivers them |
| `cklinalg.h` | Products of large tables (`ck_mat_add`, `ck_mat_mul_t`, about twice as fast as `ck_vec_scores` for rows of 1024, but not the same last digits on every processor), the same in tiles for a table too large to keep (`ck_panels_dot`), eigenvectors (`ck_eigen`, `ck_eigen_tridiag`, `ck_eigen_top`) and the main directions of many rows (`ck_pca_fit`, `ck_pca_apply`) |
| `cktime.h` | Dates as day numbers (`ck_day`, `ck_weekday`, `ck_date_ok`), moments in UTC and on this PC's clock, `2026-12-22T20:05:13Z` both ways (`ck_stamp`, `ck_parse_stamp`), and `ck_sleep`, which waits a millisecond where `Sleep(1)` waits 15 |
| `ckhash.h` | `ck_sha1`, `ck_sha256` (also in pieces, and of a file), `ck_hex`, `ck_base64` both ways, `ck_secret_bytes` and `ck_secret_text` for keys nobody can guess |
| `ckthread.h` | `ck_thread_start` and `ck_thread_join`, `ck_lock`, `ck_wait` and `ck_wake`, and `ck_queue`: pointers from some threads to others, which can make a fast producer wait |
| `cklog.h` | `ck_log`: one log for all threads that keeps the last line before a crash and stays under 8 MB |
| `cksay.h` | Numbers as people read them: `ck_say_size` ("12.3 MB"), `ck_say_count` ("1,234,567"), `ck_say_things` ("no files", "1 file"), `ck_say_percent`, `ck_say_duration` ("2 min 5 s"), `ck_say_ago` ("yesterday", "in 3 days"), `ck_say_ago_short` ("5 min", "3 d"), `ck_say_day_ago` for days without a time |
| `ckjob.h` | `ck_job`: long work on a thread of its own with progress, a status line, pause and cancel, and `ck_job_text` for the screen ("42%, 1 min 20 s left"); `ck_jobs_open` is a line that runs a few at a time. The app asks, nothing calls back. A progress call costs 7 ns |
| `ckpack.h` | Packing and unpacking in one: `ck_pack_gzip`, `ck_pack_zlib`, `ck_pack_file` and `ck_unpack`; zip files read (`ck_zip_open`, `ck_zip_read`, `ck_zip_unpack`; zip64, names in any alphabet, names that lead out of the folder are refused) and written (`ck_zip_begin`, `ck_zip_add`, `ck_zip_add_folder`, `ck_zip_end`, or `ck_zip_folder` for a whole folder); `ck_crc32`. What it writes, Python and 7-Zip read. No zlib needed |
| `ckconfig.h` | A settings file a person writes: TOML (`ck_config_load`) or `.ini`. `ck_config_int(c, "window.width", 800)` gives the value or the fallback; `_int_in` keeps it in a range, `ck_config_choice` picks one of a few words. `ck_config_problems` lists what is wrong in plain words, with the line: wrong kinds, numbers out of range, and settings nobody asked for ("Did you mean `width`?"). `ck_config_changed` says when the file was saved again |
| `ckcache.h` | A folder of things worth keeping but possible to make again (thumbnails, downloads, results): `ck_cache_put`, `ck_cache_get`, a size limit that throws out what was used longest ago, an age limit, per-entry lifetimes. Safe from several threads and several programs at once |
| `cksearch.h` | Search as people type: `ck_search_find` gives the best few of many texts, without regard to capitals and accents in any alphabet, words in any order, and with a typing slip or two in longer words. 3 to 10 ms for 100,000 names |
| `ckwatch.h` | `ck_watch_open`, `ck_watch_next`: what was added, changed, removed or moved in a folder, as it happens and without scanning. A save in several steps comes out as one change |
| `ckmath.h` | All of `math.h` (`ck_sin`, `ck_powf`, ...; `log` is `ck_ln`) with the same answers on every PC, then `ck_lerp`, `ck_clamp`, `ck_remap`, easing, angles, whole numbers, numbers to color bytes, sums and averages, `ck_median` and `ck_percentile`, `ck_corr` and `ck_rank_corr` (how much two lists go up and down together), random numbers (seeded, with `ck_rand_shuffle`, `ck_rand_order`, `ck_rand_some`) |

**`game`** (`lib/ckgame.h` + `lib/ckgame/`, target `ckit::game`): a pure-C23, cross-platform, renderer-agnostic toolbox for
2D and 3D games built on `ckit::base`. Include `ckgame.h` for everything or individual headers under `ckgame/`:
`ckg_math.h` (`ck_v2`/`v3`/`v4`, `ck_iv2`/`iv3`, column-major `ck_m4`, `ck_quat`, `ck_color` with HSV/HSL/sRGB/hex),
`ckg_col.h` (2D/3D shapes, overlap & MTV, raycasts, swept 2D AABB, 2D spatial hash grid),
`ckg_time.h` (fixed-timestep `ck_loop` with hitstop, `ck_timer`, 30 Penner easings, damped springs, 2D & 3D cameras with
trauma shake), `ckg_input.h` (button edges, coyote time, action buffer, stick deadzones, virtual axes), and `ckg_data.h`
(generational `ck_pool`, `ck_weighted`, `ck_bag`, reusable 2D grid `ck_astar`, deterministic 2D/3D gradient noise & fBm).

**`settings`** (`lib/cksettings.h`, target `ckit::settings`): an app's settings in one JSON file. Reading takes a value for when
the file has none; saving writes only when something changed, only what changed, into the file as it is at that moment (so two
windows don't undo each other), and keeps what the app never asked for. `ck_settings_list_add` and `_remove`
change one entry of a list, so two windows can add to the same one. A file that is not settings is kept as `.bad`.

**`serve`** (`lib/ckserve.h`, target `ckit::serve`): a very small web server that only this PC can reach, for a page of the app
in the browser or the answer of a sign-in page. No thread and no callback: the app asks for the next request. Requests under
another host name are refused before the app sees them. `ck_open_url` opens the browser.

**`tokens`** and **`embed`** (`lib/cktokens.h`, `lib/ckembed.h`, targets `ckit::tokens` and `ckit::embed`): text as the numbers a
BERT model reads, one for one what Hugging Face's tokenizer gives (51 texts are compared in the tests), and from there through
`ckit::ort` to the row of numbers that says what a text means (`ck_embed_texts`, made for Snowflake's arctic-embed-m-v1.5).
AudioSimSearch and Our Hours each had a copy of this.

**`http`** (`lib/ckhttp.h`, target `ckit::http`): `ck_http` asks a web server over https or http, with headers, a token, a body and a
time limit that holds; `ck_http_save` downloads into a file that is never half there; `ck_url_escape`. Windows does the work (its
certificates and proxy, no DLL to ship). Connections are used again: a request to example.com took 227 ms the first time and 32 ms
the second. `ck_http_start` reads an answer while it is still being sent, in pieces, lines or events (`ck_stream_event`).
`ck_http_cached` keeps answers in a `ck_cache`: a fresh copy costs no request, an older one is asked about cheaply (the server
says "unchanged"), and without a connection the last copy still comes. `ck_download_start` downloads a large file in the background with progress and speed, goes on where it stopped after a
broken connection or a restart, and checks a SHA-256 before the file gets its name.

**`image`** (`lib/ckimage.h`, target `ckit::image`): pictures as plain RGBA. `ck_image_load` reads PNG, JPEG, GIF, BMP, TIFF, WebP
and what else Windows can read (HEIC and AVIF with the Windows extensions), upright whatever the camera wrote; `ck_image_load_fit`
reads a large JPEG straight to a small size (about twice as fast as reading it whole); `ck_image_load_frames` gives the frames
and timing of an animation. `ck_image_save` writes PNG, JPEG, BMP and TIFF. Resizing in good quality (`ck_image_resize`, `_fit`,
`_cover`), crop, turn, flip, draw one onto another. `ck_image_thumb` keeps thumbnails in a `ck_cache` (0.65 ms when it is
there). `ck_image_look_hash` tells pictures that look alike. Windows does the decoding (WIC): no DLL to ship.

**`audio`** (`lib/ckaudio.h`, target `ckit::audio`): sound as plain floats. `ck_sound_load` reads WAV exactly and MP3, FLAC, M4A,
WMA and what else Windows can decode; `ck_sound_look` gives length and tags without decoding; `ck_sound_save` writes WAV, FLAC
and M4A. `ck_sound_convert` (rate and channels), `_part`, `_join`, `_gain`, `_fade`, `_peak`, `_wave` (the outline to draw).
`ck_audio_open` opens the speakers; `ck_audio_play` plays a sound and `ck_audio_play_file` a long file as it is read, any number
at once, each with volume, pan, speed, fades, looping, pause and seek. New default speakers are followed. A silent output
(`.silent = true`) gives the mixed sound to the program instead, for tests and for writing files.

**`update`** (`lib/ckupdate.h`, target `ckit::update`): a program that keeps itself up to date from its GitHub releases.
`ck_update_start` looks in the background, at most once a day; `ck_update_fetch` downloads (going on where it stopped), checks
the SHA-256 GitHub states and unpacks; `ck_update_install` swaps the files while the program runs. A new version that fails to
start three times is replaced by the one before. Release notes, "skip this version", pre-releases. Nothing happens unasked.

**`chat`** (`lib/ckchat.h`, target `ckit::chat`): a conversation with a language model, answered piece by piece as it is written.

`ck_chat_ask` sends, `ck_chat_take` gives what has arrived, `ck_chat_stop` stops. It speaks to anything that answers like
OpenAI's API (llama-server, Ollama, LM Studio) and, with `.claude = true`, to Claude. `ck_chat_once` is one question and its answer.

**`secret`** (`lib/cksecret.h`, target `ckit::secret`): a key or token in a file that only this Windows account on this PC can
read (`ck_secret_save`, `ck_secret_load`). Windows does the locking (DPAPI).

**`crash`** (`lib/ckcrash.h`, target `ckit::crash`): after `ck_crash_watch`, a crash leaves a text that says what went wrong,
where, what the program was doing (`ck_crash_note`), the stack and the last lines of the log, and a `.dmp` for a debugger.

**`sql`** (`lib/cksql.h`, target `ckit::sql`): a SQLite database opened safely, statements worked out once and kept ready,
transactions inside each other, `ck_sql_upgrade` (versions step by step, with a copy of the file first), `ck_sql_backup` and
`ck_sql_check`. SQLite itself stays with the app: `CKIT_SQLITE_DIR` says where (SETUP.md).

Median ms (7 runs, gcc 13.1 `-O3`), next to `qsort` and AudioSimSearch's own table and splitter:

| | Before | `base` |
| --- | --- | --- |
| Sort 1 million numbers | 146 | 28 |
| Sort 1 million 24-byte records | 235 | 100 with `CK_SORT_FN`, 125 with `ck_sort` |
| Sort 200,000 pointers to records | 38 | 29 with `ck_sort` (54 with `CK_SORT_FN`: don't) |
| Sort 200,000 file paths | 94 | 40 |
| Table: add 200,000 paths | 117 | 28 |
| Table: 400,000 lookups, half missing | 88 | 73 |
| Uneven number work (7.8 on one thread) | 1.27 | 1.25 |

**Maths:** nanoseconds per call for `double`, C's own and then `ckmath.h` (`-O2`, random numbers, PC busy with other work). Neither uses
the newer instructions of `-march=x86-64-v3`, which make `ckmath.h` up to 30% faster.

| | gcc 13.1: C | `ckmath.h` | gcc 14.2: C | `ckmath.h` |
| --- | --- | --- | --- | --- |
| `exp` | 27.9 | 3.3 | 3.2 | 3.1 |
| `log` (`ck_ln`) | 41.2 | 5.3 | 3.7 | **5.0** |
| `pow` | 79.7 | 14.1 | 11.6 | **13.1** |
| `sin` | 33.6 | 7.7 | 9.2 | 7.0 |
| `tan` | 17.2 | 12.8 | 10.6 | **12.5** |
| `asin` | 10.8 | **11.3** | 9.2 | **11.1** |
| `atan` | 8.1 | 6.7 | 7.2 | 6.5 |
| `atan2` | 45.6 | 15.7 | 15.5 | 13.8 |
| `acosh` | 43.2 | 18.1 | 9.6 | **16.5** |
| `erf` | 49.6 | 8.9 | 12.0 | 8.6 |
| `tgamma` | 22.4 | **27.5** | 33.6 | 26.3 |
| `hypot` | 6.1 | 2.1 | 2.9 | 2.0 |
| `round` | 10.4 | 1.0 | 1.6 | 0.9 |
| `fmin` | 3.8 | 0.7 | 4.1 | 0.7 |
| `ck_sum` of 4096 | | | 2840 | 1840 |
| `ck_dotf` of 1024 | 730 | 40 | 720 | 40 |
| `ck_to_bytesf` of 4096 (C: one at a time) | 3620 | 485 | 3275 | 405 |
| `ck_median` of 4096 (C: `qsort`) | | | 350,900 | 22,000 |

Bold: slower than C's. With gcc 14, also `log2`, `log10`, `log1p`, `acos`, `asinh`, `atanh` and `fma` are slower (by 5% to 60%), and so are the
`float` versions of `exp`, the logarithms, `pow`, `acos` and `tgamma`. Nearly always `ckmath.h` is the more exact one there.

**Finding memory mistakes:** `build.bat test -Mode memory` builds every program that links `ckit::base` so that it reports
memory never freed, freed twice or written past its end, with the functions and lines (`lib/ckmemcheck.c`). No code
changes are needed. For example:

```
memory: 3 pieces never freed, 72 bytes, made in
memory:     make_piece (memory_mistakes.c:16)
memory:     main (memory_mistakes.c:82)
```

It does not notice reading past the end, and it says nothing about what global variables still lead to at the end.
Pieces that only Windows still knows about (a pointer given to `SetWindowLongPtrW`) are reported as never freed.

- `ck_error` belongs to the thread and stays until its next failure, so look right after the call that failed.
- `memcpy`, `strlen` and reading with `FILE` stay the standard ones: our own were slower or no better.
- An arena is for one thread at a time, and its pieces are never given to `free`.
- `ck_strtod` falls back to `strtod` past 19 digits or 10^±27 (after counting decimals), so those are only correct, not faster.

**`pyjson`** (`lib/pyjson.h`, `lib/pyjson.c`, target `ckit::pyjson`): text and JSON formatted
byte for byte like Python writes it.

| Function | What it matches |
| --- | --- |
| `pyj_dumps(v, indent)` | `json.dumps` (`ensure_ascii=True`, `", "` and `": "`, Python's float text) |
| `pyj_repr_double(f, buf, cap)` | `repr(float)`: shortest round-trip, `1e-05`, `1.5e+16`, `nan`, `inf`, `-inf` |
| `pyj_round(x, places)` | `round(x, places)` for floats |
| `pyj_gformat`, `pyj_quote` | `format(f, 'g')` and a JSON-escaped string |

**`json`** (`lib/ckjson.h`, `lib/ckjson.c`, target `ckit::json`, brings `base` and `pyjson` along): reads JSON into
`pyjson`'s values. It accepts exactly what Python's `json.loads` accepts, apart from the few cases listed in the header.

| Function | What it does |
| --- | --- |
| `ck_json_read`, `ck_json_read_file` | A document, or NULL with the reason, line and column in `d.error` |
| `ck_json_find` | The first whole object inside other text, such as a model's answer |
| `ck_json_get`, `ck_json_at`, `ck_json_len`, `ck_json_key` | Look inside; a missing value is passed along, so lookups can be chained |
| `ck_json_str`, `ck_json_num`, `ck_json_int`, `ck_json_bool` | The plain value, or what you give for "otherwise" |
| `ck_json_copy` | An ordinary `pyjson` value to change and `pyj_free` |

Median ms to read and free (7 runs, gcc 13.1 `-O3`), next to the readers two apps wrote for themselves:

| | AudioSimSearch | OverReactionTrader | `json` |
| --- | --- | --- | --- |
| Prices, 9 MB | 243 | 290 | 27 |
| Numbers with 16 digits, 8 MB | 193 | 217 | 15 |
| Long texts, 10 MB | 20 | 54 | 5.0 |
| One object with 30,000 keys, 0.6 MB | 673 | 9.2 | 1.7 |

- A document belongs to its `ck_json`: never `pyj_free` its values or add to them.
- `ck_json_get` looks at every key in turn. To visit all of a large object, walk it with `ck_json_key` and `ck_json_at`.

**`gpu`** (`lib/ckgpu.h`, target `ckit::gpu`): what comes before ONNX Runtime can use an NVIDIA card. `ck_gpu_setup` finds
onnxruntime.dll, cuDNN and the newest CUDA 12 (beside the program, in `native\`, where NVIDIA installs them), puts them first
and says what is missing; `ck_gpus` lists the cards with their memory; `ck_gpu_use("RTX 5080")` picks one for the whole program.

**`ort`** (`lib/ort.h`, `lib/ort.c`, target `ckit::ort`): ONNX Runtime C API bindings, a CUDA
session with a CPU fallback.

| Function / struct | What it does |
| --- | --- |
| `ort_set_dll_dir(dir)` | Folder `onnxruntime.dll` is loaded from (`LoadLibraryW`); set before the first session |
| `ort_session_open(&cfg)` | CUDA (`fp16_path` if given and present) or CPU; `require_cuda`, extra `cuda_options`, `shrink_gpu_arena` |
| `ort_session_run(...)` | float32 / int64 inputs, float32 (fp16 converted) or int64 outputs; thread-safe |
| `ort_session_run_raw(...)` | Passes each output's element type, shape and data pointer to a callback without copying |
| `ort_session_config` | `device_id`, `intra_op_threads`, `conv_algo_search`, `shrink_gpu_arena`, `optimize`, and `optimized_dir`: a folder for the optimised model, from which later opens start (arctic-embed: 0.3 s instead of 1.3 s on the processor, 0.15 s instead of 0.75 s on the card, the same answers) |
| `ort_half_to_float`, `ort_session_close`, `ort_version_string` | Float16 conversion, cleanup, version check |

- Compiles against the header in `C:\CKit\native\onnxruntime\include` (git-ignored; see SETUP.md).
- Nothing links `onnxruntime.lib`; the DLL is loaded at runtime.
- CUDA and cuDNN DLLs must already be on the DLL search path before the first CUDA session.

**`ctest.h`** (`lib/ctest.h`): single-header C unit test harness (`CTEST_SUITE`, `CTEST`,
`CHECK`, `CHECK_EQ_INT`, `CHECK_EQ_STR`, `CHECK_NEAR`, `CTEST_MAIN`) matching `tools/runtests.ps1`'s
`[OK]` / `[FAILED]` / `[SKIPPED]` output. A broken DLL or a crash fails the test instead of opening a box from Windows.

**`winlaunch.c`** (`lib/winlaunch.c`, helper `ckit_add_root_launcher(app app_app)` in `CMakeLists.txt`): pure-Win32 root launcher with zero Qt/MinGW DLL imports. Keeps the real binary inside `build\release\` and places a standalone `<app>.exe` in the project root that prepends Qt/MinGW `bin\` to `PATH` and launches the app with no DLLs or plugin folders in the root directory. `DIST dist/<app>.exe` starts that one instead when it exists and isn't older than the build's; `KEEP_PATH` leaves `PATH` alone, for an app linked with `-static` that doesn't use Qt.

### Consuming `CKit` from a project

In the project's `CMakeLists.txt` (see [examples/CMakeLists.txt](examples/CMakeLists.txt) and [examples/build.bat](examples/build.bat)):

```cmake
add_subdirectory("C:/CKit" ckit_build)
target_link_libraries(myapp_app PRIVATE ckit::neonstyle ckit::pyjson ckit::ort)
ckit_add_root_launcher(myapp myapp_app)
```

For pure-C projects without Qt, pass `-DCKIT_BUILD_NEONSTYLE=OFF` before `add_subdirectory`
(or set `set(CKIT_BUILD_NEONSTYLE OFF CACHE BOOL "" FORCE)`).

### Candidates

Modules likely to move into `lib/` when a second C project needs them:

| Module | What it does |
| --- | --- |
| `whisper` | `whisper.cpp` C API wrapper + Silero VAD |
| `gpu` | CUDA device enumeration (`cudaGetDeviceProperties` / DLL path setup) |
| `libav` | FFmpeg shared-library (`libavcodec`/`libavformat`/`libswresample`) bindings |
| `f16`, `linalg`, `simd_avx2` | float16 ↔ float32 and AVX2 vector math |
| `tokenizers` | Byte-level BPE (RoBERTa) tokenizer; WordPiece (BERT) is in `cktokens.h` |
| `paths` | Python-compatible Windows paths (`abspath`, `normcase`); the rest is in `ckpath.h` |
| `rng` | Mersenne Twister with Python's exact numbers (`PyRandom`); seeded numbers of our own are in `ckmath.h` |
| `inflate` | Unpacking zlib data without zlib (HinaViewer's `inflate.c`), which GCC 16.2 has no headers for |
| `sqlite3_c` | SQLite amalgamation with `SQLITE_ENABLE_FTS5` |
| `workpool` | Bounded queue between threads (splitting work is in `ckparallel.h`) |

## Large files

Qt, CUDA libraries, ffmpeg, ONNX Runtime and model files are **not** kept in git.
[SETUP.md](SETUP.md) says where each one is installed.
