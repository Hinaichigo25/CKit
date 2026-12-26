# OverReactionTrader: moving to `ckit::base`

Read [README.md](README.md) first. The app is not in Git, so copy `src`, `tests` and the CMake file before you start.
It was being worked on when this was written (`judge.c`, `drops.c` and `serve.c` were new and are not covered here): let that finish first.
Ask which of its data is private before looking at `data` or `runs`.

## First, two lines in `CMakeLists.txt`

- `target_link_libraries(ort_core PUBLIC ckit::base ckit::json winhttp)`
- The tests' `RUNTIME_OUTPUT_DIRECTORY` is fixed to `tests/bin`. Make it `"${CKIT_TEST_BIN_DIR}"`, which the test runner sets, or
  `-Mode memory` and `-Mode debug` can't find the exes.

## What to replace

| Now | With | Notes |
| --- | --- | --- |
| `util.c`: `xmalloc`..., `file_exists`, `make_dirs`, `read_file`, `write_file_atomic` | `ck_alloc`..., `ck_is_file`, `ck_make_dirs`, `ck_read_file`, `ck_replace_file` | The old ones return 0 for success, the new ones `true`: turn each condition around |
| `jsonr.c` | `ckjson.h` | About 10 times faster on prices. See below |
| `FindFirstFileA` in forward.c, know.c, opt.c, pit.c (two) | `ck_list_folder` and `ck_has_ext(name, ".csv")` | None of them notices a listing that stopped early, which would silently leave stocks out |
| `pi.c`: the pipe files, the job, the quoting | `ck_run` with `timeout_ms` and the prompt file as now | `ck_error()` already holds the last line pi printed. `ck_find_program("node")` finds node |
| Worker loops in know.c, psearch.c, leak.c, opt.c, drops.c (look for `CreateThread`) | `ck_each` for those that wait on pi or the web, `ck_parallel` for pure number work | |
| `qsort` (about 30) | `CK_SORT_FN`, or `ck_sort` with the same arguments | Only worth it for the large ones. Not `CK_SORT_FN` for arrays of pointers |
| `ci_contains` in sec.c | `ck_find_nocase(s, what) != NULL` | Same for plain letters |
| Numbers in the options (`main.c`: `--jobs`, `--years`, ...) | `ck_parse_int(v, 1, 64, &n)` | `--jobs x` is 0 today |

Keep here: dates, New York time, CSV, HTTP, templates, the random numbers. No other app uses them.

## Maths (`ckmath.h`)

The app is built with gcc 13, where `pow` takes 80 ns and `log` and `exp` 30 to 40; `ck_pow`, `ck_ln` and `ck_exp` take 14, 5 and 3.

| Now | With | Notes |
| --- | --- | --- |
| `stats_mean` | `ck_mean` | Also "not a number" for none. Adds in another order: last digits can differ |
| `median` in bt.c | `ck_median` | Also "not a number" for none. Doesn't sort, so it is much faster, and leaves the list as it is: check that nothing after it needs the sorted list |
| `lgamma` in judge.c | `ck_lgamma` | More exact near 1 and 2 |
| `pow`, `log`, `exp` in opt.c | `ck_pow`, `ck_ln`, `ck_exp` | A search that compares scores can take another path from a difference in the last digit. Compare a whole run |

Keep `rng_next`: another generator would change every seeded run.

## Take care

- **Empty cells.** `atof(csv_get(...))` makes a blank or broken price 0, in about 50 places. Going through `ck_parse_num` is the
  real improvement, but it can change results. First swap `atof` for `ck_strtod(s, NULL)` (same results, faster), compare, and
  only then go through the places one by one: a missing price should skip the day, a missing volume may really be 0.
- **JSON, duplicate keys.** `jr_get` gives the first value of a key that appears twice, `ck_json_get` the last, like Python.
- **JSON, lenient values.** `jr_get_num` also takes text such as `"65%"`, and `jr_get_bool` takes `"true"`. Models do answer that way, so keep
  both as small wrappers around `ck_json_get`.
- **JSON, lifetime.** A document and all its texts belong to its `ck_json`. Copy what must outlive it.
- **Ties.** Where equal scores are sorted, results can swap places. Compare a whole run with one from before.

Done when the tests pass in full and memory mode, and one backtest gives the same numbers as before.
