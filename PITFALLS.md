# Pitfalls

Each of these caused a real bug once. Add a new entry when something costs more
than a few minutes to work out.

## C

### MinGW `snprintf` defaults to MSVCRT (3-digit exponents, wrong rounding)
Without `#define __USE_MINGW_ANSI_STDIO 1` before `<stdio.h>` (or `-D__USE_MINGW_ANSI_STDIO=1`),
MinGW can route `snprintf` through legacy MSVCRT, which prints `1e-005` instead of `1e-05`
and differs on `%a`/`%.*f` edge cases. `lib/pyjson.c` defines it and formats exponents explicitly.

### `format(printf, ...)` warns about `%zu` under `__USE_MINGW_ANSI_STDIO`
With MinGW's ANSI stdio the real printf understands `%zu`/`%lld`, but GCC's `printf` format
archetype checks against MSVCRT and warns "unknown conversion type character 'z'". Declare
printf-like helpers with `__attribute__((format(gnu_printf, 2, 3)))` instead.

### A `.bat` written with LF line endings loses its labels
`cmd.exe` can't find `goto` labels ("The system cannot find the batch label specified") in a batch
file saved with Unix line endings, which is what editors and scripts on this machine often write.
Save `build.bat` with CRLF.

### `-Wcast-function-type` on `GetProcAddress`
Casting `FARPROC` directly to a typed function pointer triggers `-Wcast-function-type` under
MinGW GCC (`-Wall -Wextra`) and is undefined behavior in strict C. Copy the `FARPROC` value
into the function pointer with `memcpy(&fn, &proc, sizeof(fn))` (as `lib/ort.c` does).

### Strict aliasing on bit-casts (`float` ↔ `uint32_t`)
Pointer-punning (`*(float *)&bits`) is undefined in C and breaks under `-O2` / `-flto`. Use
`memcpy(&f, &bits, sizeof(f))` — GCC optimizes it to a single register move (`ort_half_to_float`).

### Callback userdata pointing at a loop variable
Passing `&i` or `&item` to a button/widget callback created inside a `for` loop makes every
callback read the last value (or dangling stack memory after the function returns). Pass an
index cast through `uintptr_t` (`(void *)(uintptr_t)i`) or heap-allocate a per-item context
freed when its owner dies.

### `Sleep(1)` on Windows is in 15.6 ms steps
Win32 `Sleep()` rounds up to the system timer tick (about 15.6 ms), so `Sleep(1)` waits ~15 ms.
Python 3.11+'s `time.sleep` uses a high-resolution waitable timer and waits ~1 ms. Where timing
matters (input automation, anything ported from Python's sleeps), use
`CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS)` +
`SetWaitableTimer` + `WaitForSingleObject`.

### `system()` / `cmd /c` vs `CreateProcessW` on Windows
`system("taskkill /F /T /PID 123 >NUL 2>&1")` invokes `cmd.exe` with fragile quoting. For
subprocess management, call `CreateProcessW` directly with explicit handles and `argv` quoting.
Unless you close the child's stdin pipe write end, tools that read piped stdin until EOF hang
forever waiting for input.

### A long-lived child inherits whatever is inheritable at that moment
`CreateProcess` with `bInheritHandles = TRUE` hands the child every inheritable handle in the
process, not just its own pipes — e.g., keeping another thread's ffmpeg pipe open so its reader
never sees EOF. For long-lived children, pass only their own handles via `STARTUPINFOEXW` and
`PROC_THREAD_ATTRIBUTE_HANDLE_LIST`.

### `CTEST_SKIP` does not leave the test
It marks the test as skipped and breaks out of its own `do { } while (0)` only, so the code after it still runs (and
crashes on the missing file it was meant to skip). Put the rest in an `else`, or add `break;` after it inside a
`CTEST` block.

### `-Mode memory` says "BUILD FAILED (no exe)" while every log says passed
The project's CMakeLists wrote test programs to a fixed `tests/bin`, but `runtests.ps1` looks in the folder it passes
as `CKIT_TEST_BIN_DIR` (`tests/bin/memory` in memory mode). The memory build then overwrote the normal test programs,
and the logs it printed were left over from the last normal run. Set each test's `RUNTIME_OUTPUT_DIRECTORY` to
`${CKIT_TEST_BIN_DIR}` (with a cached default of `tests/bin`).

### The same code links to a different `.exe` every time
GNU `ld` writes the time into the PE header, so a hash of the program changes with every build. Link with
`-Wl,--no-insert-timestamp` when the program's own hash says which saved results it made.

### A hidden child can wait on an error box nobody sees
A program started without a window that lacks a DLL makes Windows open a message box on no visible desktop, and the parent
waits forever. A child inherits the error mode: `SetErrorMode(old | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX)` around
`CreateProcessW` makes it end with a code instead (0xC0000135 for the DLL). `ck_run` does this, and so do `tools\runtests.ps1` and `ctest.h` for tests.
PowerShell's `Start-Process -WindowStyle` doesn't pass the setting on: the program gets Windows' default. Start it with
`Diagnostics.ProcessStartInfo` and `UseShellExecute = $false`.

### `CreateProcess` looks in the current folder
With a bare name it tries the current folder before `PATH`, so an `ffmpeg.exe` beside a user's files would be run. Give it a
full path (`ck_find_program`). And a `.bat` runs through `cmd.exe`, which reads quotes and `&` in the arguments its own way.

### A folder listing that stops early looks complete
`FindNextFileW` returns 0 both at the end and on an error, such as a network drive that went away. Only `GetLastError() ==
ERROR_NO_MORE_FILES` means the end. An app that then treats files it didn't see as deleted loses them. `ck_list_folder`
gives all or nothing.

### `FILE_ATTRIBUTE_REPARSE_POINT` is not only for links
OneDrive's files and folders have it too, so skipping every reparse point skips a synced folder. Ask
`IsReparseTagNameSurrogate(fd.dwReserved0)`.

### "To the Recycle Bin" can delete for good
`SHFileOperationW` with `FOF_ALLOWUNDO | FOF_NOCONFIRMATION` deletes a file permanently, and reports success, where there is
no bin (a network drive). Use `ck_recycle`: `IFileOperation` says in `PreDeleteItem` whether it will recycle
(`TSF_DELETE_RECYCLE_IF_POSSIBLE`), and returning `E_ABORT` there stops it. `\\localhost\C$\...` is a way to test it.

### Deleting a folder by its plain path can hit the one above
Windows drops spaces and dots at the end of a name, so a folder really named `".. "` becomes `..`. Only paths that start with `\\?\`
are taken as they are. Also remove junctions themselves instead of going in. `ck_remove_tree` does both.

### `GetFileAttributesEx` gives a link's own size
For a symbolic link to a file that is 0, with the link's own time; a folder listing has the same numbers. Opening the file follows the
link, so a size check before reading fails. `ck_file_size`, `ck_file_time`, `ck_is_file` and `ck_is_dir` follow it. Opening fails for the app
aliases in `WindowsApps`, which are files all the same.

### Explorer's `/select,` only takes `\`
With a `/` anywhere in the path, Explorer opens the Documents folder instead, without an error. Its quotes go around the path alone: `/select,"D:\a, b\c.txt"`.
`ck_show_file` takes care of both.

### A forgotten `#include` can pass every test
gcc 13 only warns, and then takes the result for an `int`. A `bool` function sets just the lowest byte, so its "false" can read as true.
`ckit::base` turns that warning into an error for whatever links it.

### `_strdup` ignores the linker's `--wrap`
MinGW's headers call `_strdup` and `_wcsdup` through the import table, so the symbol to wrap is `__imp__strdup`, and its
replacement is a pointer to a function, not a function.

### A child process outlives a crashed parent
Windows doesn't end children with their parent, so a crash leaves a GPU server holding its
VRAM. Start the child with `CREATE_SUSPENDED`, assign it to a job object with
`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`, resume it, and keep the job handle open until exit:
when the parent dies, however it dies, the child goes too.

### MinGW's `exp` depends on the thread
It uses the x87 unit: the main thread runs at 64-bit precision (MinGW's startup sets it),
threads made later at Windows' 53-bit default, so results differ in the last bit between
threads, and from Python's. `log` and `pow` do the same. `ucrtbase.dll`'s `exp` matches CPython bit for bit on any
thread. Or give workers the caller's control word (`fnstcw` before, `fldcw` in the worker).

### gcc 13's maths functions are slow, and some are wrong
With our MinGW 13.1, `exp`, `log`, `sin`, `cos`, `pow` and `atan2` take 30 to 80 ns, around 10 times as long as with 14.2. Wrong there:
`round(0.49999999999999994)` is 1, `fma` in 30% of hard cases, `sin` and `cos` in their last digits close to multiples of pi, `erfcf`.
`lgamma` loses digits near 1 and 2 with both compilers. `ckmath.h` has none of this.

### Exact steps in floating point break quietly
- `-ffp-contract=fast`, gcc's default with `-std=gnu17` or `-std=gnu23`, joins `a*b + c` into one step on PCs built for FMA, which changes results and ruins
  error-correcting code. `ckmath.c` is compiled with `-ffp-contract=off`.
- Splitting a double in two halves by cutting off its low 27 bits leaves a half with 27 digits, so products of two such halves round. Round to 26 digits instead
  (`HALF` in `ckmath.c`).
- Random inputs over a huge range hardly ever hit the bad spot. `atan` looked fine from -1e6 to 1e6 and was off by three times its limit between
  0.5 and 1.5. Test the range where the method changes on its own.

### `p = &vec->v[grow(vec)]` can read `vec->v` before `grow` moves it
C doesn't order the two. Call first, then index.

### `CRITICAL_SECTION` is reentrant on Windows only
Win32 `CRITICAL_SECTION` allows the owning thread to lock it twice; `pthread_mutex_t` (default)
and `SRWLOCK` deadlock if relocked. Prefer `SRWLOCK` (fast, zero-init `SRWLOCK_INIT`) and take
locks once at the outermost level.

### MinGW `-flto=auto` links serially
GCC on MinGW can't count the cores, so `-flto=auto` runs LTRANS jobs one at a time. Pass
`-flto=<N>` (matching `NUMBER_OF_PROCESSORS`) and `MAKE=mingw32-make` (Qt's MinGW has one).

### Don't test an order between keys that are equal on paper
Two sort keys made from the same numbers in a different order, such as the same logs summed
in another sequence, or `0.33/5 + 0.36/5 + 0.04/5` against `0.73/5`, can differ in the last bit.
A test that expects one to sort first then fails or passes by chance. Check the set, or pick
values far apart.

### Change a stored JSON shape so old rows still read
When a stored value gets richer (`{"word": average}` → `{"word": [p per window]}`), have the
parser take both shapes and give old rows a meaning that keeps their old behaviour. When the
old rows are wrong rather than poorer, store a `"version"` field and have the parser drop older
versions.

### A growing buffer must hold a NUL from its first allocation
A string builder whose `reserve` allocates without writing `p[len] = '\0'` hands back garbage
when nothing is appended after it (an empty slice, a stripped blank string). Fresh heap memory
is often zero, so tests pass on one run and fail on the next. Terminate in `reserve` itself,
and run a new suite several times (`for i in 1..10`) before trusting a single pass.

### `ctest.h` suites don't run in the order they are written
`CTEST_SUITE` registers through `__attribute__((constructor))`, and GCC on MinGW runs those
in reverse, so the last suite in the file runs first. Don't do one-time setup (config, DLL
paths) in the first suite only: give each suite a call to an idempotent `setup()`.

### A media file can be all zero bytes
A failed copy or disk can leave files with the right name, size and date that hold only
zeros. FFmpeg searches the whole file for a frame before giving up (405 such files added 28 s
to every start), and "no audio" is the wrong answer to remember, because the file may be
restored later. Check the start, middle and end for zeros first, and report it as a failure.

### `ReleaseCapture` cancels the click it ends

It sends `WM_CAPTURECHANGED` before it returns. If that handler drops the pressed widget, calling `ReleaseCapture` first
in `WM_LBUTTONUP` makes every button and checkbox dead. Handle the click, then release. Tests that call the input
functions directly cannot see this: send real messages to a real window once.

### In `im_canvas`, the second of two quick clicks has no `released`
It comes as `double_click` instead. A button drawn in a canvas that only looks at `released` loses every second click of
someone who clicks fast: test `m.over && (m.released || m.double_click)`. And if the canvases are a list that a background
job may sort anew, remember the item at `pressed`, and act only if the same item is still there. A list that is filled again
by an answer from the network has the same trap: the row under the mouse can be another one between press and release.
(MovieSuggester, SteamGameIndex)

### Closing waits for the job's longest step

`ck_job_free`, `ck_jobs_close` and hina-imui's jobs wait until the work returns, and it can only return where it asks
`ck_job_go` (`im_job_stopping`). One long sleep, request or model call between two of those and the window hangs on
closing. Ask between all steps, sleep in slices of 50 ms, and give `ck_http_how.stop` a flag for the request. (SteamGameIndex)

### Offscreen frames of hina-imui don't run the drawing callbacks

In a test without a window, what `im_canvas` and `im_custom` draw only runs in `ui_shot`, not in `ui_tick`. Work that the drawing starts
(loading a thumbnail) has not begun in the frames before, so the first picture shows it empty. Call `ui_shot(u, NULL, w, h, 1)` first, which
draws without a file (from 0.5.7), wait for the work, then take the picture. (SteamGameIndex)

### `data/` in `.gitignore` also hides `src/data/`
Without a leading slash it matches at any depth, and `git add -A` leaves the module out without a word. Write `/data/`.

### A sound at volume 0 still beeped
A volume that glides to its new value starts at the old one. `ck_audio_volume(a, 0)` and then a sound played its first 20 ms fading out, a
short beep in every test run. With nothing playing, `ckaudio` now jumps to the new volume. Test for it with a silent output.

### Two `build.bat test` modes at once
`-Mode full` and `-Mode memory` share `tests\bin\logs`: run one after the other, or one fails with a locked file.

### Direct2D and DirectWrite from C

- Microsoft's headers don't offer them to C: `dwrite.h` is C++ only, and `d2d1.h` gives C the types but not the functions.
  MinGW's headers do, with mistakes: `ID2D1RenderTarget_CreateGradientStopCollection` drops two arguments, and
  `IDWriteFactory5_GetSystemFontCollection` does not compile.
- So use `hina-imui/src/direct_c.h`, which calls each function by its place in the object's table and works with every
  compiler. To add a function, take its place from MinGW's header (`offsetof(...Vtbl, Name) / sizeof(void *)`).
- `libuuid` lacks newer ids such as `IID_IDWriteFactory5`: `#define INITGUID` before the headers in one `.c` file.
- The Windows headers define `near` and `far` as empty macros, so neither works as a variable name.

### `_WIN32_WINNT` only counts before the first Windows header

A file that included another header first compiled with gcc 13, but with gcc 14 (WinLibs) `GetCurrentThreadStackLimits` was
undeclared. Include the header that sets the Windows version first in every `.c` file.

### Each MinGW has its own default Windows version

With no `_WIN32_WINNT` set, Qt's gcc 13.1 and WinLibs gcc 14.2 gave headers for Windows 10, and WinLibs gcc 16.2 (MinGW-w64
14) gives them for Windows 7 (`0x0601`): `SystemTimeToTzSpecificLocalTimeEx` was then undeclared. Don't rely on the
default: set it for the whole target (`target_compile_definitions(x PRIVATE _WIN32_WINNT=0x0A00)`), as CKit's libraries do.

### A C program with Visual Studio

- `<stdatomic.h>` needs `/experimental:c11atomics`, and UTF-8 text in the source needs `/utf-8`.
- A window app (`WIN32` in CMake) that starts at `main` fails to link ("unresolved external symbol WinMain") without
  `/ENTRY:mainCRTStartup`.
- `__attribute__((constructor))` does not exist, so `lib/ctest.h` only works with gcc and clang. `hina-imui/tests/ctest.h`
  has a version for both.

### A wait that starts after sleeping ends too early

A loop that adds up "time since the last tick" and sleeps without a timer counts the whole sleep toward whatever starts
next: after ten idle seconds, a five-second wait was over at once. Tick right after waking, before the message is handled.
In Windows' own loops (resizing, system dialogs) your wake-up code does not run, so also restart the clock when the first
wait begins. Only a real window shows this: tests that pass the time in by hand cannot.

### DirectWrite makes a font collection without fonts

When the font files are missing, `AddFontFile` fails but `CreateFontSet` and the collection still succeed, and text appears in
some Windows font. Check the result of `AddFontFile`.

### A pixel font is only sharp at its own grid size

VT323's dots are 1/25 of its size, not 1/16. With smoothing off at 16 px, "M" turned into "N". Measure the outline
(fontTools) before choosing a size for hard-edged text.

An `.otf` pixel font can be soft even at its grid size: DirectWrite blended 41% of Departure Mono's pixels at 11 px. The same
outlines converted to a `.ttf` came out fully sharp. Count the in-between shades in a screenshot instead of judging by eye.

Centered text blurs too when the space left over is odd: DirectWrite then starts it on half a pixel, so rounding where the
layout starts is not enough. Move the layout back by the fraction of `DWRITE_TEXT_METRICS.left`. Pictures at one window
width can miss it; test two widths one pixel apart.

### An animation loop that paints everything twice

A loop that paints, steps the animation, then calls `InvalidateRect` because something changed gets a `WM_PAINT` on top
of its own paint. The pending paint also ends `MsgWaitForMultipleObjects` at once, so a frame-rate cap does nothing.
While the loop is painting by itself, don't invalidate; do it once when the animation stops. (50% to 27% of a core.)

### A window without the Windows frame

Keep `WS_OVERLAPPEDWINDOW` and return 0 from `WM_NCCALCSIZE`; a `WS_POPUP` window loses Win+arrows and edge snapping.
Then: use the monitor's work area in `WM_NCCALCSIZE` while maximized (Windows makes it 8 px too big on each side), pass
-1 as `lParam` for `WM_NCACTIVATE` (or the old frame flashes back), and answer `WM_NCHITTEST` for edges and caption.

### `ck_grow` doubles every time it is called

`ck_grow(v, &cap, need, size)` does not look whether `need` already fits: each call doubles. Called once per decoded
piece of a sound, it asked for 31 GB. Call it only when `need > cap` (`CK_PUSH` does).

### Two Windows headers that can't share a file

With Qt's MinGW (gcc 13.1), `<audioclient.h>` or `<mmdeviceapi.h>` together with the Media Foundation headers
(`<mfapi.h>`, `<mfreadwrite.h>`) gives "conflicting types for `TIMECODE_SAMPLE`" and "redefinition of
`struct _DDPIXELFORMAT`" (`ksmedia.h` against `strmif.h` and `ddraw.h`). GCC 16.2's headers are fine. Keep the two in
separate `.c` files: `ckaudio.c` decodes, `ckaudio_out.c` has the speakers.

### What MinGW's headers leave out

`IWICBitmapSourceTransform` (reading a JPEG at a smaller size) and `MFCreateMFByteStreamOnStream` are in Windows and in
MinGW's import libraries, but not in its headers. Declare them by hand (`ckimage.c`, `ckaudio.c` show how).

### Windows reads a PNG that is cut off

WIC decodes a PNG whose end is missing and gives the rows it has. A test for "a broken file is refused" needs a file
cut within its first bytes.

### Reading video frames through Media Foundation

- `MFCreateMFByteStreamOnStream` again: `HRESULT WINAPI MFCreateMFByteStreamOnStream(IStream *stream, IMFByteStream **out);`
  is all it needs.
- With `MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING` every picture came; with `..._ENABLE_ADVANCED_VIDEO_PROCESSING` only
  half of them did.
- An HEVC file tells its real size only once a picture was read: before that it said 272 rows for 270.
- The last picture's time can lie after the length the file reports, so don't stop reading at the length. (HinaViewer)

### Any thread can use COM after `CoIncrementMTAUsage`

`CoInitializeEx` counts per thread, and a worker thread that forgets it fails with `CO_E_NOTINITIALIZED`. One call of
`CoIncrementMTAUsage` (in `combase.dll`, fetched with `GetProcAddress`) keeps COM's shared apartment alive for the whole
program, so WIC and Media Foundation work from any thread, `ck_parallel` included.

### A decoder lands before the place you seek to

After `IMFSourceReader_SetCurrentPosition`, the next sample starts at the frame boundary at or before the place asked
for (up to a whole MP3 or AAC frame early; for FLAC a whole block). Read the sample's own time and leave out what lies
before the target, or a seek is off by up to a tenth of a second.

### File times as a small database

`ckcache.c` keeps an entry's facts in its file times, so there is no index to corrupt. Two limits: FAT and exFAT
store dates from 1980 to 2107 only, and "last accessed" is no longer updated by Windows itself, so set it yourself
(`SetFileTime`), and at most once a minute.

### Renaming works where overwriting does not

A running `.exe` or a loaded `.dll` can't be overwritten or deleted, but it can be moved to another folder on the same
drive. `ckupdate.c` installs that way: old files aside, new files in, and back again if one step fails.

### Waiting for a named mutex to go keeps it there

A name made with `CreateMutexW` lives as long as anyone has it open, the one who waits for it included. To wait until
another program has ended, close your handle before each sleep and make the name again after it (`ui_only_copy_wait` in
hina-imui does).

## Qt / `neonstyle` (C API)

- **No C++ exceptions across `extern "C"` or Qt event boundaries.** Every C API function and
  Qt virtual override inside `lib/neonstyle/` is wrapped in `NS_SAFE_BEGIN` / `NS_SAFE_END`
  and reports errors through `ns_set_error_sink`.
- **Worker threads must not touch widgets.** Post a plain `QEvent` with `ns_post_wakeup()`
  (`QCoreApplication::postEvent`, safe from any thread) and do the UI update on the GUI thread.
- **Wrong gcc:** see SETUP.md. Building with system MinGW 14 instead of Qt's MinGW 13.1
  compiles and links fine, then corrupts memory / crashes at runtime because of mismatched
  `libstdc++-6.dll`.
- **Offscreen text shows as boxes** unless `QT_QPA_FONTDIR=C:/Windows/Fonts` is set.
- **Avoid deploying Qt DLLs/plugins into the project root.** Keeping a zero-DLL Win32
  launcher (`ckit_add_root_launcher` / `lib/winlaunch.c`) in the root while the real app stays
  in `build\release\` avoids clutter and prevents `<root>\platforms\qwindows.dll` from hiding
  `qoffscreen.dll` (`tools/runtests.ps1` also sets `QT_PLUGIN_PATH` automatically as a safeguard).
- **Text snaps to whole pixels.** `drawText` at `x+0.5` or `y+0.5` draws like `x+1` or `y+1`
  (Windows, default hinting). For a true half-pixel offset (raised shadow), draw the text as an
  outline via `QPainterPath::addText` + `fillPath` (`nsDrawTextShadow` in `neonbutton.cpp`).
- **An exe that can't find Qt's DLLs exits at once with no message** (exit code 0 and no
  output from Git Bash). Put `C:\Qt\6.8.3\mingw_64\bin` on `PATH`, or run a `windeployqt`'d copy.
- **Offscreen, `repaint()` before the first event-loop turn draws nothing.** Process events
  once (`ns_app_process_events()`) before calling `ns_widget_grab_png()` in a test.
- **An overlay widget (drawer, modal backdrop) paints the window background** unless its
  stylesheet says `background: transparent`.
- **`beginResetModel`/`endResetModel` silently clears the view's selection**, and re-selecting
  fires `selectionChanged`. For background re-filter/re-sort, emit `layoutAboutToBeChanged`,
  update persistent indexes (`changePersistentIndexList`), then emit `layoutChanged`.
- **Records the GUI thread reads without a lock must be written on that thread only.** Have
  worker threads queue changes under a lock and let the GUI thread drain and apply them on a
  wakeup event or timer. Never clear a shared table and refill it outside the lock; build a
  fresh table locally and swap the pointer under the lock.
- **`QMediaPlayer.setSource` loads in the background** (Qt 6.8, FFmpeg backend). Until
  `mediaStatusChanged` reports `LoadedMedia`, `play()` stays `StoppedState` and `setPosition`
  is dropped. Save pending seeks *after* `setSource` returns (stopping old media can fire
  `LoadedMedia` for the old source first), and don't assert media timing against wall-clock
  time under heavy parallel test builds.
- **A dialog with word-wrapped labels opens too short** and cuts off the last lines: Qt sizes a window
  from `sizeHint`, not from its height at that width. Before showing it, `resize(w,
  layout->totalHeightForWidth(w))`.
- **The offscreen platform loses `_` in small text** (and draws rougher). Check how text looks on the
  `windows` platform.

## Matching the Python version

Existing data must open unchanged, so anything Python wrote must be reproduced byte for byte.

- **Paths:** match `os.path.abspath` on Windows: backslashes, `..` resolved, letter case
  kept as typed. Compare case-insensitively (`normcase`) where Python did.
- **JSON:** Python's `json.dumps` puts a space after `,` and `:`, escapes non-ASCII by default
  (`ensure_ascii=True`), and formats floats its own way. Use `lib/pyjson.h` (`pyj_dumps`).
- **Floats in text:** `snprintf("%g")` does not match Python's `repr(float)` (e.g., `1e-05`,
  `1.5e+16`, `.0` on whole numbers). `pyj_repr_double` in `lib/pyjson.h` matches Python.
  CSVs written by `csv.writer` end lines with `\r\n` and quote only when needed.
- **scikit-learn's `LogisticRegression` stops early.** The default lbfgs solver (tol 1e-4)
  ends up to 0.005 short of the true optimum in predicted probability. Make the reference with
  `solver="newton-cg", tol=1e-12` and compare to that.
- **Random numbers** won't match numpy's. Tests should check properties (sizes,
  stratification), not exact values. Python's stdlib `random.Random(seed)` (MT19937) *can*
  be matched bit-for-bit if needed.
- **Ties after a numpy sort** (`argsort`, `np.sort` default quicksort) come out in no fixed
  order. Break ties by index in C and check that no tie sits at a cut-off in the real data.
- **Python's `str.lower()` applies the Greek final-sigma rule** (Σ at the end of a word → ς),
  and Hugging Face tokenizers use their own Unicode version for NFC and split regex. Generate
  lookup tables by probing Python / the tokenizer directly.
- **Python text mode on Windows writes `\r\n`** (`open(p, "w")` + `"\n"`, `Path.write_text`).
  Match `\r\n` when files must be byte-identical.
- **Git line-ending conversion breaks byte-exact fixtures.** Mark `tests/fixtures/** -text` in
  `.gitattributes`.
- **Algorithms with no exact port** (t-SNE, `whisper.cpp` vs `faster-whisper`) give close
  results, not identical ones. Say so up front.
- **Batch updates that remap values:** do the whole remap in one SQL `CASE` statement
  (`UPDATE ... SET c = CASE c WHEN 5 THEN 3 WHEN 4 THEN 2 ... END`).

- **numpy's random numbers *can* be matched bit for bit** (`default_rng`, `np.random.seed`): PCG64 with
  SeedSequence, MT19937 with numpy's seeding, and the ziggurat for `normal`. Copy the ziggurat tables out of numpy's
  own library (a script that prints them); tables computed again in C differ in the last digit.
- **A physics engine behind Python (pybox2d) can be ported exactly** if it computes in float32 and was built without
  fused multiply-adds: keep Box2D's order of every sum, `-ffp-contract=off`, `sinf`/`cosf` from `ucrtbase.dll`.
  Test the pieces against the functions the Python package exposes (`b2Sweep.Advance` showed which of two formulas
  the build uses), then whole recorded episodes. Defaults the Python wrapper fills in (a hinge's reference angle is
  the angle between the bodies when joined) only show once something moves far.
- **An emulator behind Python can differ from yours only in timing.** Two NES emulators agreed byte for byte on
  20,000 steps of recorded play, but not when the game's work overran a frame: then the moment the frame is handed
  back decides what is in memory. Record that emulator's memory over whole runs and search for the offsets that
  reproduce it, on the episodes where it differed.

### Bit-exact numpy
- **Python's `x ** 2` on a float calls `pow`**, not `x * x`, and ucrt's `pow` can differ in the last digit. Use
  `pow` from `ucrtbase.dll` wherever Python wrote `**`.
- **MinGW links its own `sin`, `cos`, `sinf`, `cosf`**, which differ from `ucrtbase.dll` (what Python, numpy and a
  MSVC-built extension call) in the last digit. Load them from `ucrtbase.dll` with `GetProcAddress`.
- **`sqrt` in debug builds** may call MinGW's library `sqrt`, which can differ by 1 ulp from
  the hardware `sqrtsd` instruction (`sqrt(4069.2211012465204)`). Use `-fno-math-errno` or
  inline `__builtin_sqrt` / `_mm_sqrt_sd` for parity.
- **numpy's maths functions** (`pow`, `cbrt`, `exp`, `sin`, `cos`, `atan2`, `hypot` on `double`)
  come from `ucrtbase.dll` on Windows. **float32 `np.exp`** is numpy's own AVX2 routine, not
  `expf` (differs on 37% of inputs).
- **`x @ M` with a 3x3 matrix** goes through OpenBLAS with fused multiply-adds (`fma`), not a
  naive loop, and evaluation order depends on row count and transposition.
- `np.sum` / `np.mean` over a whole contiguous float array is pairwise; over a short last axis
  or axis 0 it is plain left-to-right. float32 `mean` divides in float64 and rounds to float32.
- **Python 3.12+ `sum()` of floats is compensated** (Neumaier), not a left-to-right loop.
- **A set of strings in Python iterates differently per process** (`PYTHONHASHSEED`). Golden
  fixtures must pin deterministic ordering.

## HTTPS

- **WinHTTP (`winhttp.lib`)** uses Windows' built-in certificate store and proxy settings.
  Prefer it over OpenSSL for Windows C apps.
- **WinHTTP timeouts fire late.** A 1 s receive timeout took 3.8 s to report (measured). Don't use one
  for a quick "is it there?" check: do a non-blocking `connect` with `select` first.
- **A WinHTTP timeout can also not fire at all.** With 300 ms set by `WinHttpSetTimeouts`, a server that answered after
  1.5 s still got through. `ck_http` (`lib/ckhttp.c`) starts a timer that closes the request handle at the limit, which makes the
  waiting call return at once; it then failed after 0.3 s as asked.
- **A connection cut halfway looks like the end of the answer.** `WinHttpReadData` gave 0 bytes and success after 9 of an
  announced 1000. Compare what arrived with `Content-Length`, but not when the answer was unpacked on the way (gzip), which
  changes its length. `ck_http` does both.
- **WinHTTP holds an answer back until it is long enough.** `WinHttpReadData` with a large buffer waits for the buffer to fill
  or the answer to end, so a stream of events arrived all at once at the end. Ask `WinHttpQueryDataAvailable` first and read
  only that much (`ck_http_start` does). Even then an answer that came with a `Content-Length` is handed on in larger pieces:
  5 bytes arrived 1.0 s late. A server that streams sends chunked, or no length.
- **A server that closes without a word** gives `ERROR_WINHTTP_INVALID_SERVER_RESPONSE` (12152), not a connection error.
- **`FormatMessage` has no words for WinHTTP's errors** (12000 and up) unless it is given `winhttp.dll`: map the few that
  matter by hand.
- If using OpenSSL (`-lssl -lcrypto`), provide `cacert.pem` beside the exe (from Git for
  Windows' `C:\Program Files\Git\mingw64\etc\ssl\certs\ca-bundle.crt`).
- **A local llama-server answers any web page** (CORS `*`). Pass a random per-run key via
  `LLAMA_API_KEY` env var (not `--api-key` on the command line) and send
  `Authorization: Bearer <key>` on every request.

## Unpacking, crashes, folders

- **A gzip file's last four bytes are a promise, not a fact.** They say how long the unpacked data is, and a damaged or
  hostile file can say 4 GB. Allocating what they say hung a test at 1 GB. `ck_unpack` takes them as a guess of at most 8 times
  the packed size and grows from there; a zip entry that claims more than 1032 times its packed size is refused (deflate can't do more).
- **`addr2line` wants the address the exe asked for, not where it ran.** Windows loads an exe at a different place every
  run and rewrites the `ImageBase` in the copy in memory to match, so "base from the header in memory + offset" gives an address
  `addr2line` answers with `??`. Read `ImageBase` from the file on disk (`ckcrash.c` does, when watching begins).
- **Inside a crash, do nothing that needs a lock or the heap.** The thread that died may hold either. `ckcrash.c` gets everything
  ready beforehand and writes from a thread that has waited since the start. A stack overflow also needs
  `SetThreadStackGuarantee`, or there is no stack left to call for help with. `abort()` does not pass
  `SetUnhandledExceptionFilter`: catch `SIGABRT` as well.
- **`ReadDirectoryChangesW` drops everything when its buffer overflows**, and reports success with 0 bytes. That is not
  "nothing happened": the folder has to be looked at afresh (`CK_WATCH_LOST`). One save is also several notes (new temporary
  file, changes, a rename), and a rename is two notes that belong together.
- **Cleaning up after a failure can replace the reason.** `ck_remove(tmp)` on a file that was never made set `ck_error()` to
  "no such file" over the real cause. Keep the reason before cleaning up, and put it back.
- **`nothing` is a word of SQLite's** (`DO NOTHING`), like `order`, `group` and `index`: a table of that name is a syntax error.

## Writing Windows files from scripts

- A path like `"python\run_ui.bat"` inside a Python or bash string turns `\r` and `\a` into
  control characters. Use raw strings, forward slashes, or single-quoted heredocs.
- **PowerShell `$env:X = ''` deletes the variable** rather than setting it empty. To hide GPUs,
  use `$env:CUDA_VISIBLE_DEVICES = '-1'`.
- **`torch.onnx` prints emoji**, which crash a cp1252 console. Set `PYTHONIOENCODING=utf-8`.

## Windows processes and builds

- **A running exe can't be overwritten.** Build under a temporary name or skip rebuilding the
  running launcher.
- **A failed link deletes the old exe**, and a console closed mid-link leaves a truncated one.
  CMake/Ninja handles partial outputs better, or link to a staging name for launcher deploys.
- **`Move-Item -Force` onto a running exe** fails with "Cannot create a file when that file
  already exists." Tell the user to close the app.
- **PowerShell variable names ignore case:** `$mine` overwrites `$Mine`. Never name a local
  variable the same as a script parameter.
- **PowerShell passes `$null` to a .NET string parameter as `""`**. Pass `[NullString]::Value`.
- **Windows PowerShell 5.1 drops double quotes inside arguments to native exes.** Pipe SQL
  into `sqlite3` on stdin or read from a file instead.
- **A file a thread is decoding can't be moved.** FFmpeg's `avformat_open_input` opens without
  `FILE_SHARE_DELETE`. Wait for background decoders before renaming/moving a file in tests.
- **AVX code crashes at `-O0` and `-Og` with MinGW's GCC.** GCC cannot align the stack to
  32 bytes (GCC bug 54412), so a `__m256` spill crashes on aligned move. Pass
  `-Wa,-muse-unaligned-vector-move` in Debug builds (`CMakeLists.txt` does this).
- **`powershell -File x.ps1 -Name "-d:x"` fails:** bind dash-prefixed values with a colon
  (`"-Name:-d:x"`).
- **Windows PowerShell 5.1's `*>` writes UTF-16** and turns native stderr into error records.
  Don't set `$ErrorActionPreference = "Stop"` around native compilers; check `$LASTEXITCODE`
  and redirect via `cmd /c "prog > log 2> log.err"` when keeping stdout and stderr separate.
- **stdout and stderr sent to one file mix mid-line.** Qt and FFmpeg write in pieces, so
  `[OK]` lines can land inside stderr messages. `runtests.ps1` sends stderr to `<suite>.err.log`.
- **GNU `windres` breaks on `-I` paths with spaces.** CMake's built-in RC rule forwards target
  include paths (like `D:/Software/Vibe Coded/...`) unquoted through `windres` to `cc1.exe`,
  failing preprocessing. Pass `ICON ".../app.rc"` to `ckit_add_root_launcher()`, which invokes
  `windres -O coff` directly with no `-I` flags and embeds the `.obj` into both exes.

## llama-server

- **Hybrid models (Qwen3.5) and the RAM prompt cache:** pass `--no-cache-idle-slots` so
  parallel workers don't thrash each other's saved RAM slots.
- **Parallel batching isn't deterministic** (~0.02 score drift); serial requests are bit-identical.
- **An out-of-range `id_slot` wraps around** instead of failing.
- **Idle keep-alive connections close after ~5 s** (`cpp-httplib` default). Retry once on a
  fresh connection when a pooled HTTP client hits a connection-closed error before response.
- **`python -I` still writes `.pyc` files.** Add `-B` when running reference scripts.

## Speed

- **Pad matrix rows to a multiple of 64 bytes** for hot dot-product kernels to avoid cache-set
  conflicts (1.6x speedup on 2048-d fp16 kernels).
- **A 1.2 GB SQLite file on HDD** shared with heavy readers takes minutes; copy to SSD for
  repeated test runs (and delete afterwards).
- **Feed a worker pool a few items ahead**, not an entire 30,000-item library at once.
- **Long floats in text cost ~0.4 to 1 µs each to parse** via `strtod`. Use `ck_strtod` (`lib/base.h`), and fast-path simple stored JSON
  shapes when loading tens of thousands of rows.
- **A merge without branches is slow when comparing reads through pointers.** It made `qsort`-like sorting of file
  paths 4 times slower than `qsort`, while plain numbers got faster. With a branch the processor guesses the outcome
  and fetches the next text early. Time a sort on the real kind of data, not only on numbers.
- **Keep running sums in variables, not in an array.** With `__m128 s[4]` and an inner loop, gcc at `-O2` writes every sum to memory and reads it back;
  four variables made the same dot product up to 3 times faster with the same result.
- **Count before building a faster version.** `exp` for whole lists looked like a big win for AudioSimSearch's map, where it is
  15 ms of 5 seconds.
- **`pyj_object_set` compares the new key with every key already there**, so filling one object with 30,000 keys took
  0.67 s. Read JSON with `ckit::json`, which takes 2 ms for the same object.
- **A timing test that compares two sizes needs both out of the cache.** If the small one fits into it and the large one
  doesn't, "twice the rows, twice the time" fails without any fault. Take the best of 3 runs of each. (SteamGameIndex)
- **Build and run test suites in parallel (`-Jobs 8`)** and skip unchanged passing suites via
  `tools/runtests.ps1`.
- **`lld` links faster than GNU `ld`** (`-fuse-ld=lld`) if LLVM is installed, though LTO
  release compatibility with MinGW Qt should be verified before adopting.

## ONNX models from Hugging Face

- Xenova's `onnx/model_fp16.onnx` exports of BERT-family embedders can fail on CPU provider
  (`InsertedPrecisionFreeCast_...`) or output garbage at `ORT_ENABLE_BASIC`. Always verify a
  new fp16 model with a known semantic pair on the target provider, or export fp32 and convert
  yourself.

- A session saved with `SetOptimizedModelFilePath` is made for the ONNX Runtime, the processor and the provider that wrote it, and
  one with weights in an extra file points at them by a name beside itself. `ort_session_config.optimized_dir` looks after all that;
  don't keep such a file by hand.

## Private data

Users' libraries can be private. When working with a real database:
- Run only commands that print counts or schema, never file names or text content.
- Test against a copy or a throwaway folder, never the original.
- Make a backup (`VACUUM INTO`) before any migration, and refuse to run a migration twice.
