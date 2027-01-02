#!/usr/bin/env bash
# Build and run CKit's portable test suites (tests/t_*.c) on macOS, Linux, and POSIX shells.
# Companion to tools/runtests.ps1.
#
# Usage:
#   tools/runtests.sh [options]
#
# Options:
#   -m, --mode fast|full|debug|check|memory   (default: fast)
#   -s, --suites a,b,...                      run specific suites (t_ prefix optional)
#   -j, --jobs N                              parallel build and test jobs (default: CPU count)
#   -a, --all                                 in fast mode, run unchanged passing suites too
#   -f, --force                               wipe build directory and reconfigure
#   -r, --root DIR                            project root containing CMakeLists.txt
#   --cmake-arg ARG                           extra argument forwarded to cmake configure (repeatable)
#   -h, --help                                show this help

set -u

case "$(uname -s 2>/dev/null || true)" in
    MSYS*|CYGWIN*) export MSYS="${MSYS:-winsymlinks:lnk}" ;;
esac

MODE="fast"
SUITES_ARG=""
JOBS=0
RUN_ALL=0
FORCE=0
ROOT=""
CMAKE_ARGS=()

usage() {
    sed -n '2,18p' "$0" | sed 's/^# \{0,1\}//'
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        -m|--mode)      MODE="${2:?missing value for $1}"; shift 2 ;;
        -s|--suites)    SUITES_ARG="${2:?missing value for $1}"; shift 2 ;;
        -j|--jobs)      JOBS="${2:?missing value for $1}"; shift 2 ;;
        -a|--all)       RUN_ALL=1; shift ;;
        -f|--force)     FORCE=1; shift ;;
        -r|--root)      ROOT="${2:?missing value for $1}"; shift 2 ;;
        --cmake-arg)    CMAKE_ARGS+=("${2:?missing value for $1}"); shift 2 ;;
        -h|--help)      usage; exit 0 ;;
        *)              echo "runtests.sh: unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

case "$MODE" in
    fast|full|debug|check|memory) ;;
    *) echo "runtests.sh: invalid mode '$MODE' (expected fast|full|debug|check|memory)" >&2; exit 2 ;;
esac

if [[ -z "$ROOT" ]]; then
    ROOT="$(pwd)"
fi
ROOT="$(cd "$ROOT" && pwd)"
if [[ ! -f "$ROOT/CMakeLists.txt" ]]; then
    echo "runtests.sh: no CMakeLists.txt in $ROOT" >&2
    exit 1
fi

if [[ "$JOBS" -le 0 ]]; then
    if command -v nproc >/dev/null 2>&1; then
        JOBS="$(nproc)"
    elif command -v sysctl >/dev/null 2>&1; then
        JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
    else
        JOBS=4
    fi
fi

# Portable suites built on non-Windows platforms.
DEFAULT_SUITES=(
    t_base
    t_ckargs
    t_ckconfig
    t_ckcsv
    t_ckgame_col
    t_ckgame_data
    t_ckgame_input
    t_ckgame_math
    t_ckgame_time
    t_ckhash
    t_ckjob
    t_ckjson
    t_cklinalg
    t_cklog
    t_ckmap
    t_ckpack
    t_ckparallel
    t_ckpath
    t_cksay
    t_cksearch
    t_cksettings
    t_cksort
    t_ckthread
    t_cktime
    t_ckvec
    t_pyjson
)

# Determine build directory, generator, and binary output paths.
if [[ "$MODE" == "debug" || "$MODE" == "memory" ]]; then
    BUILD_DIR="$ROOT/build/posix-$MODE"
    BIN_REL="tests/bin/posix-$MODE"
else
    BUILD_DIR="$ROOT/build/posix-fast"
    BIN_REL="tests/bin/posix"
fi
LOG_REL="$BIN_REL/logs"
mkdir -p "$ROOT/$BIN_REL" "$ROOT/$LOG_REL"

BUILD_TYPE="RelWithDebInfo"
if [[ "$MODE" == "debug" ]]; then
    BUILD_TYPE="Debug"
fi

if [[ "$FORCE" -eq 1 && -d "$BUILD_DIR" ]]; then
    rm -rf "$BUILD_DIR"
fi

CFG_LOG="$ROOT/$LOG_REL/_cmake_configure.log"
if [[ ! -f "$BUILD_DIR/CMakeCache.txt" ]]; then
    CFG_CMD=(cmake -S "$ROOT" -B "$BUILD_DIR")
    if command -v ninja >/dev/null 2>&1; then
        CFG_CMD+=(-G Ninja)
    fi
    CFG_CMD+=(
        "-DCMAKE_BUILD_TYPE=$BUILD_TYPE"
        "-DCKIT_BUILD_NEONSTYLE=OFF"
        "-DCKIT_TEST_BIN_DIR=$ROOT/$BIN_REL"
    )
    if [[ "$MODE" == "memory" ]]; then
        CFG_CMD+=("-DCKIT_CHECK_MEMORY=ON")
    fi
    if [[ ${#CMAKE_ARGS[@]} -gt 0 ]]; then
        CFG_CMD+=("${CMAKE_ARGS[@]}")
    fi
    if ! "${CFG_CMD[@]}" >"$CFG_LOG" 2>&1; then
        echo "==== CMake configure FAILED ($CFG_LOG)"
        tail -n 40 "$CFG_LOG"
        exit 1
    fi
fi

# Include t_ckmath if CMake enabled it (GCC with libquadmath), and t_cksql if SQLite was present.
AVAILABLE_SUITES=("${DEFAULT_SUITES[@]}")
if grep -q 't_ckmath' "$BUILD_DIR/CMakeFiles/TargetDirectories.txt" 2>/dev/null || \
   grep -q '^t_ckmath:' "$BUILD_DIR/Makefile" 2>/dev/null || \
   grep -q 'build .*/t_ckmath' "$BUILD_DIR/build.ninja" 2>/dev/null; then
    AVAILABLE_SUITES+=(t_ckmath)
fi
if grep -q 't_cksql' "$BUILD_DIR/CMakeFiles/TargetDirectories.txt" 2>/dev/null || \
   grep -q '^t_cksql:' "$BUILD_DIR/Makefile" 2>/dev/null || \
   grep -q 'build .*/t_cksql' "$BUILD_DIR/build.ninja" 2>/dev/null; then
    AVAILABLE_SUITES+=(t_cksql)
fi

SELECTED=()
if [[ -n "$SUITES_ARG" ]]; then
    IFS=',' read -ra PARTS <<< "$SUITES_ARG"
    for p in "${PARTS[@]}"; do
        p="${p#"${p%%[![:space:]]*}"}"
        p="${p%"${p##*[![:space:]]}"}"
        p="${p#tests/}"
        p="${p%.c}"
        [[ "$p" != t_* ]] && p="t_$p"
        FOUND=0
        for s in "${AVAILABLE_SUITES[@]}"; do
            if [[ "$s" == "$p" ]]; then
                SELECTED+=("$s")
                FOUND=1
                break
            fi
        done
        if [[ "$FOUND" -eq 0 ]]; then
            echo "runtests.sh: no portable suite named '$p'" >&2
            exit 1
        fi
    done
elif [[ "$MODE" == "debug" ]]; then
    echo "runtests.sh: name the suite(s) to build for debug: --mode debug --suites <name>" >&2
    exit 1
else
    SELECTED=("${AVAILABLE_SUITES[@]}")
fi

mtime_of() {
    local f="$1"
    if [[ ! -f "$f" ]]; then
        echo 0
        return
    fi
    if stat -c %Y "$f" >/dev/null 2>&1; then
        stat -c %Y "$f"
    else
        stat -f %m "$f"
    fi
}

exe_of() {
    local base="$ROOT/$BIN_REL/$1"
    if [[ -x "${base}.exe" ]]; then
        echo "${base}.exe"
    else
        echo "$base"
    fi
}

# Record binary mtimes before building (for fast mode).
PRE_MTIMES=()
for s in "${SELECTED[@]}"; do
    PRE_MTIMES+=("$(mtime_of "$(exe_of "$s")")")
done

echo "runtests.sh: ${#SELECTED[@]} suite(s), mode $MODE, $JOBS job(s), logs in $LOG_REL"

BUILD_LOG="$ROOT/$LOG_REL/_build.log"
T_BUILD_START="$(date +%s)"
BUILD_CMD=(cmake --build "$BUILD_DIR" -j "$JOBS" --target "${SELECTED[@]}")
if [[ "$MODE" == "check" ]]; then
    if [[ -f "$BUILD_DIR/build.ninja" ]]; then
        BUILD_CMD+=(-- -k 0)
    else
        BUILD_CMD+=(-- -k)
    fi
fi

if ! "${BUILD_CMD[@]}" >"$BUILD_LOG" 2>&1; then
    T_BUILD_END="$(date +%s)"
    echo "==== Build FAILED in $((T_BUILD_END - T_BUILD_START))s ($BUILD_LOG)"
    tail -n 60 "$BUILD_LOG"
    exit 1
fi
T_BUILD_END="$(date +%s)"
BUILD_SEC=$((T_BUILD_END - T_BUILD_START))

WARNINGS="$(grep -E ':[0-9]+:[0-9]+: warning:' "$BUILD_LOG" 2>/dev/null | sort -u || true)"

if [[ "$MODE" == "check" ]]; then
    [[ -n "$WARNINGS" ]] && printf '\n==== Compiler warnings:\n%s\n' "$WARNINGS"
    echo "runtests.sh: check ok in ${BUILD_SEC}s"
    exit 0
fi

if [[ "$MODE" == "debug" ]]; then
    [[ -n "$WARNINGS" ]] && printf '\n==== Compiler warnings:\n%s\n' "$WARNINGS"
    echo "runtests.sh: debug build ok in ${BUILD_SEC}s"
    for s in "${SELECTED[@]}"; do
        echo "  $(exe_of "$s")"
    done
    exit 0
fi

# Run selected suites (parallel worker pool in bash).
FAILED_SUITES=()
STATUS_DIR="$(mktemp -d "${TMPDIR:-/tmp}/ckit-runtests.XXXXXX")"
trap 'rm -rf "$STATUS_DIR"' EXIT

run_one() {
    local s="$1"
    local pre_mt="$2"
    local exe
    exe="$(exe_of "$s")"
    local stamp="$ROOT/$BIN_REL/$s.passed"
    local log="$ROOT/$LOG_REL/$s.log"
    local errlog="$ROOT/$LOG_REL/$s.err.log"
    local now_mt
    now_mt="$(mtime_of "$exe")"

    if [[ "$MODE" == "fast" && "$RUN_ALL" -eq 0 && -z "$SUITES_ARG" && "$now_mt" -gt 0 && "$now_mt" == "$pre_mt" && -f "$stamp" && "$(cat "$stamp" 2>/dev/null)" == "$now_mt" ]]; then
        printf '%-24s run     -  unchanged, passed before\n' "$s"
        echo "0" >"$STATUS_DIR/$s"
        return
    fi

    if [[ ! -x "$exe" ]]; then
        printf '%-24s run     -  BUILD FAILED (no binary)\n' "$s"
        echo "1" >"$STATUS_DIR/$s"
        return
    fi

    local t0 t1 dt rc ok_n fail_n skip_n extra
    t0="$(date +%s)"
    (cd "$ROOT" && "$exe" >"$log" 2>"$errlog")
    rc=$?
    t1="$(date +%s)"
    dt=$((t1 - t0))
    ok_n="$(grep -cE '^[[:space:]]*\[OK\]' "$log" 2>/dev/null || true)"
    fail_n="$(grep -cE '^[[:space:]]*\[FAILED\]' "$log" 2>/dev/null || true)"
    skip_n="$(grep -cE '^[[:space:]]*\[SKIPPED\]' "$log" 2>/dev/null || true)"

    if [[ "$rc" -eq 0 && "$fail_n" -eq 0 ]]; then
        echo "$now_mt" >"$stamp"
        extra=""
        [[ "$skip_n" -gt 0 ]] && extra=", $skip_n skipped"
        printf '%-24s run %4ds  passed (%s ok%s)\n' "$s" "$dt" "$ok_n" "$extra"
        echo "0" >"$STATUS_DIR/$s"
    else
        rm -f "$stamp"
        printf '%-24s run %4ds  FAILED (exit %d, %s failed, %s ok)\n' "$s" "$dt" "$rc" "$fail_n" "$ok_n"
        echo "1" >"$STATUS_DIR/$s"
    fi
}

T_RUN_START="$(date +%s)"
ACTIVE=0
for idx in "${!SELECTED[@]}"; do
    s="${SELECTED[$idx]}"
    pre_mt="${PRE_MTIMES[$idx]}"
    run_one "$s" "$pre_mt" &
    ACTIVE=$((ACTIVE + 1))
    if [[ "$ACTIVE" -ge "$JOBS" ]]; then
        wait -n 2>/dev/null || wait
        ACTIVE=$((ACTIVE - 1))
    fi
done
wait
T_RUN_END="$(date +%s)"

for s in "${SELECTED[@]}"; do
    if [[ "$(cat "$STATUS_DIR/$s" 2>/dev/null || echo 1)" != "0" ]]; then
        FAILED_SUITES+=("$s")
    fi
done

if [[ ${#FAILED_SUITES[@]} -gt 0 ]]; then
    for s in "${FAILED_SUITES[@]}"; do
        echo ""
        echo "==== $s FAILED ($LOG_REL/$s.log)"
        grep -vE '^[[:space:]]*\[OK\]' "$ROOT/$LOG_REL/$s.log" 2>/dev/null | tail -n 60 || true
        if [[ -s "$ROOT/$LOG_REL/$s.err.log" ]]; then
            echo "---- stderr ($LOG_REL/$s.err.log):"
            tail -n 40 "$ROOT/$LOG_REL/$s.err.log"
        fi
    done
fi

if [[ -n "$WARNINGS" ]]; then
    echo ""
    echo "==== Compiler warnings:"
    echo "$WARNINGS" | head -n 20
fi

TOTAL_SEC=$((BUILD_SEC + T_RUN_END - T_RUN_START))
echo "runtests.sh: ${#SELECTED[@]} suite(s), build ${BUILD_SEC}s, total ${TOTAL_SEC}s, ${#FAILED_SUITES[@]} failed"
[[ ${#FAILED_SUITES[@]} -eq 0 ]]
