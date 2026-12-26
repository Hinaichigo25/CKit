<#
.SYNOPSIS
  Build and run a C project's test suites (tests\t_*.c) via CMake + Ninja:
  after an edit, only the suites whose exe rebuilt; all of them before a commit;
  a debug build for a failing one.

.DESCRIPTION
  Run it from the project's root (the folder with CMakeLists.txt), or pass -Root.
  Ninja builds all selected suites incrementally; then runtests.ps1 runs them -Jobs
  at a time, slowest first (by the last run's times). Each suite's test output goes
  to tests\bin\logs\<suite>.log and stderr to <suite>.err.log. Failures are shown at
  the end, and the exit code is 1 if any suite failed.

  -Mode fast (the default)
      Builds the selected suites incrementally and runs only those whose exe changed
      since their last passing run. -All runs them all. Suites named with -Suites
      always run.
  -Mode full
      Builds and runs every selected suite. Use it before committing.
  -Mode debug
      Builds the named suites with Debug info (-DCMAKE_BUILD_TYPE=Debug, -O0/-Og and
      -Wa,-muse-unaligned-vector-move) into build\debug and prints gdb commands.
  -Mode check
      Builds with Ninja `-k 0` so every compile error across suites is shown without
      running any tests.

  -Mode memory
      Builds into build\memory with -DCKIT_CHECK_MEMORY=ON and runs every selected suite.
      Suites that link ckit::base then also fail (exit 86) for memory that is never freed,
      freed twice, or written past its end, and show the functions and lines involved
      (lib\ckmemcheck.c). Slower, so run it before finishing, not after every edit.

  -NoQt
      Uses gcc 16.2 in C:\mingw64-16.2\bin (or the one in -SysMingwDir, such as
      C:\mingw64\bin for gcc 14.2) and passes -DCKIT_BUILD_NEONSTYLE=OFF for pure-C
      builds without Qt. Uses separate build\fast-noqt / build\debug-noqt directories
      so it never mixes toolchains with Qt's MinGW 13.1. A build folder that was made
      with another compiler is made again from scratch.

.EXAMPLE
  runtests.ps1                          # after an edit: suites whose exe rebuilt
.EXAMPLE
  runtests.ps1 -Suites pyjson,ort       # these suites (t_ prefix optional)
.EXAMPLE
  runtests.ps1 -Mode full               # every suite, before a commit
.EXAMPLE
  runtests.ps1 -Mode debug -Suites ort
.EXAMPLE
  runtests.ps1 -Mode memory             # every suite, looking for memory mistakes
#>
param(
  [string[]]$Suites = @(),
  [ValidateSet("fast", "full", "debug", "check", "memory")][string]$Mode = "fast",
  [int]$Jobs = 0,
  [switch]$All,
  [switch]$Force,
  [switch]$NoQt,
  [string[]]$PrivateSuites = @(),
  [string[]]$CmakeArgs = @(),
  [string]$Root = "",
  [string]$QtDir = "C:\Qt\6.8.3\mingw_64",
  [string]$MingwDir = "C:\Qt\Tools\mingw1310_64\bin",
  [string]$SysMingwDir = "C:\mingw64-16.2\bin"
)
# PowerShell variable names ignore case: never reuse $suites, $mode, $jobs, $all,
# $force, $noqt, $root, $qtdir, $mingwdir, $sysmingwdir as local variables.
$ErrorActionPreference = "Continue"
if (-not $Root) { $Root = (Get-Location).Path }
$Root = (Resolve-Path $Root).Path
if (-not (Test-Path (Join-Path $Root "CMakeLists.txt"))) {
  throw "No CMakeLists.txt in $Root. Run this from the project's root, or pass -Root."
}
if ($Jobs -le 0) { $Jobs = 8 }

if ($NoQt) {
  $compilerBin = $SysMingwDir
  if (Test-Path $compilerBin) {
    $env:PATH = "$compilerBin;$env:PATH"
  }
} else {
  $compilerBin = $MingwDir
  $sslDir = Join-Path (Split-Path $MingwDir) "opt\bin"
  $env:PATH = "$QtDir\bin;$MingwDir;$sslDir;$env:PATH"
  $env:QT_DIR = $QtDir -replace '\\', '/'
  $env:CMAKE_PREFIX_PATH = $QtDir -replace '\\', '/'
  if (-not $env:QT_PLUGIN_PATH) { $env:QT_PLUGIN_PATH = "$QtDir\plugins" }
}
if (-not $env:QT_QPA_PLATFORM) { $env:QT_QPA_PLATFORM = "offscreen" }
if (-not $env:QT_QPA_FONTDIR) { $env:QT_QPA_FONTDIR = "C:/Windows/Fonts" }

$gccExe = Join-Path $compilerBin "gcc.exe"
$gxxExe = Join-Path $compilerBin "g++.exe"

if (-not $NoQt) {
  if (-not (Test-Path $gccExe)) {
    throw "Qt MinGW gcc.exe not found or inaccessible at $gccExe"
  }
  if (-not (Test-Path (Join-Path $QtDir "lib\cmake\Qt6\Qt6Config.cmake"))) {
    throw "Qt6Config.cmake not found or inaccessible under $QtDir"
  }
}

# Discover suites.
$allSuites = @(Get-ChildItem (Join-Path $Root "tests") -Filter "t_*.c" | ForEach-Object BaseName | Sort-Object)
if ($NoQt) {
  $allSuites = @($allSuites | Where-Object { $_ -ne "t_neonstyle" })
}
if ($Suites.Count -gt 0) {
  $picked = foreach ($p in ($Suites -split ',')) {
    $n = ($p.Trim() -replace '^tests[\\/]', '') -replace '\.c$', ''
    if ($n -notlike 't_*') { $n = "t_$n" }
    $hits = @($allSuites | Where-Object { $_ -like $n })
    if ($hits.Count -eq 0) { throw "No suite matches '$p' (tests\t_*.c)." }
    $hits
  }
  $selected = @($picked | Select-Object -Unique)
} elseif ($Mode -eq "debug") {
  throw "Name the suite(s) to build for gdb: -Mode debug -Suites <name>."
} else {
  $selected = $allSuites
}
if ($selected.Count -eq 0) {
  throw "No test suites found under $(Join-Path $Root 'tests')."
}
$private = @($PrivateSuites | ForEach-Object { if ($_ -like 't_*') { $_ } else { "t_$_" } })

$binRel = if ($Mode -in "debug", "memory") { "tests\bin\$Mode" } else { "tests\bin" }
$logRel = "tests\bin\logs"
New-Item -ItemType Directory -Force (Join-Path $Root $logRel), (Join-Path $Root "$binRel\logs") | Out-Null

$buildSub = if ($Mode -in "debug", "memory") { $Mode } else { "fast" }
if ($NoQt) { $buildSub = "$buildSub-noqt" }
$buildDir = Join-Path $Root "build\$buildSub"
$buildType = if ($Mode -eq "debug") { "Debug" } else { "RelWithDebInfo" }

$timesFile = Join-Path $Root "$logRel\_times.txt"
$lastTime = @{}
if (Test-Path $timesFile) {
  foreach ($l in Get-Content $timesFile) {
    $f = $l.Split(" ")
    if ($f.Count -eq 2) { $lastTime[$f[0]] = [double]$f[1] }
  }
}
$selected = @($selected | Sort-Object { if ($lastTime.ContainsKey($_)) { -$lastTime[$_] } else { -1e9 } }, { $_ })

# Snapshot exe timestamps before building so fast mode knows which suites rebuilt.
$preTicks = @{}
foreach ($s in $selected) {
  $exe = Join-Path $Root "$binRel\$s.exe"
  $preTicks[$s] = if (Test-Path $exe) { (Get-Item $exe).LastWriteTimeUtc.Ticks } else { 0 }
}

$sw = [Diagnostics.Stopwatch]::StartNew()
Write-Host "runtests: $($selected.Count) suite(s), mode $Mode, $Jobs at a time, logs in $logRel"

# Configure if needed (or on -Force).
if ($Force -and (Test-Path $buildDir)) {
  Remove-Item -Recurse -Force $buildDir
}
$cacheFile = Join-Path $buildDir "CMakeCache.txt"
# A build folder keeps the compiler it was made with, whatever is asked for later: start over if that is another one.
if ((Test-Path $cacheFile) -and (Test-Path $gccExe)) {
  $had = (Select-String -Path $cacheFile -Pattern '^CMAKE_C_COMPILER:[A-Z]+=(.*)$' | Select-Object -First 1).Matches.Groups[1].Value
  if ($had -and (($had -replace '/', '\') -ne $gccExe)) {
    Write-Host "runtests: $buildDir was built with $had; building it again with $gccExe"
    Remove-Item -Recurse -Force $buildDir
  }
}
$cfgLog = Join-Path $Root "$logRel\_cmake_configure.log"
if (-not (Test-Path $cacheFile)) {
  $cfgArgs = @(
    "-S", $Root,
    "-B", $buildDir,
    "-G", "Ninja",
    "-DCMAKE_BUILD_TYPE=$buildType",
    "-DCKIT_TEST_BIN_DIR=$( (Join-Path $Root $binRel) -replace '\\','/' )"
  )
  if (Test-Path $gccExe) {
    $cfgArgs += "-DCMAKE_C_COMPILER=$($gccExe -replace '\\','/')"
    $cfgArgs += "-DCMAKE_CXX_COMPILER=$($gxxExe -replace '\\','/')"
  }
  if ($NoQt) {
    $cfgArgs += "-DCKIT_BUILD_NEONSTYLE=OFF"
  } else {
    $cfgArgs += "-DCMAKE_PREFIX_PATH=$($QtDir -replace '\\','/')"
  }
  if ($Mode -eq "memory") { $cfgArgs += "-DCKIT_CHECK_MEMORY=ON" }
  if ($CmakeArgs.Count -gt 0) { $cfgArgs += $CmakeArgs }

  & cmake @cfgArgs > $cfgLog 2>&1
  if ($LASTEXITCODE -ne 0) {
    Write-Host "==== CMake configure FAILED ($cfgLog)"
    Get-Content $cfgLog | Select-Object -Last 40
    exit 1
  }
}

# Build all selected targets in one Ninja invocation.
$buildLog = Join-Path $Root "$logRel\_build.log"
$buildArgs = @("--build", $buildDir, "-j", "$Jobs", "--target") + $selected
if ($Mode -eq "check") {
  $buildArgs += @("--", "-k", "0")
}
$buildWatch = [Diagnostics.Stopwatch]::StartNew()
& cmake @buildArgs > $buildLog 2>&1
$buildCode = $LASTEXITCODE
$buildSec = $buildWatch.Elapsed.TotalSeconds

# Compiler warnings, kept until that file compiles without them: an incremental build only says them once. Ninja starts
# each result with "[3/12] Building C object path.obj", and what the compiler had to say about it follows.
$warnFile = Join-Path $buildDir "_warnings.txt"
$warned = [ordered]@{}
foreach ($l in @(Get-Content $warnFile -ErrorAction SilentlyContinue)) {
  $f = $l.Split("`t", 2)
  if ($f.Count -eq 2 -and (Test-Path (Join-Path $buildDir $f[0]))) { $warned[$f[0]] = @($warned[$f[0]]) + $f[1] }
}
$obj = $null
foreach ($l in @(Get-Content $buildLog)) {
  if ($l -match '^\[\d+/\d+\] Building \w+ object (.+)$') {
    $obj = $Matches[1]
    $warned.Remove($obj)
  } elseif ($l -match '^\[\d+/\d+\] ') {
    $obj = $null
  } elseif ($obj -and $l -match '\bwarning: ') {
    $warned[$obj] = @($warned[$obj]) + $l.Trim()
  }
}
$warnLines = @(foreach ($k in $warned.Keys) { foreach ($l in $warned[$k]) { if ($l) { "$k`t$l" } } })
Set-Content $warnFile $warnLines -Encoding UTF8
# A header's warning comes once for every file that includes it.
$warnings = @($warnLines | ForEach-Object { $_.Split("`t", 2)[1] } | Select-Object -Unique)

function Show-Warnings {
  if (-not $warnings.Count) { return }
  Write-Host ""
  Write-Host "==== $($warnings.Count) compiler warning(s):"
  $rootSlash = ($Root -replace '\\', '/').TrimEnd('/') + '/'
  $warnings | Select-Object -First 20 | ForEach-Object { Write-Host ("  " + ($_ -replace '\\', '/').Replace($rootSlash, '')) }
  if ($warnings.Count -gt 20) { Write-Host "  and $($warnings.Count - 20) more, in $warnFile" }
}

if ($buildCode -ne 0) {
  Write-Host ("==== Build FAILED in {0:N1} s ({1})" -f $buildSec, $buildLog)
  Get-Content $buildLog | Select-Object -Last 60
  exit 1
}
if ($Mode -in "check", "debug") { Show-Warnings }
if ($Mode -eq "check") {
  Write-Host ("runtests: check ok in {0:N1} s" -f $buildSec)
  exit 0
}
if ($Mode -eq "debug") {
  Write-Host ("runtests: debug build ok in {0:N1} s" -f $buildSec)
  foreach ($s in $selected) {
    $gdbPath = if (Test-Path (Join-Path $compilerBin "gdb.exe")) { Join-Path $compilerBin "gdb.exe" } else { "gdb.exe" }
    Write-Host "gdb, from $Root : $gdbPath --args $binRel\$s.exe `"<test name>`""
  }
  exit 0
}

# A suite that lacks a DLL makes Windows open a box before its main begins, and the run waits until someone closes it.
# Programs inherit this setting (SEM_FAILCRITICALERRORS and SEM_NOGPFAULTERRORBOX), so the suite fails instead.
$win = Add-Type -Name ErrorMode -Namespace CKitTests -PassThru -MemberDefinition `
  '[DllImport("kernel32.dll")] public static extern uint SetErrorMode(uint mode);'
$null = $win::SetErrorMode($win::SetErrorMode(3) -bor 3)

# Decide which suites to run and execute them in parallel.
function Start-SuiteCmd([string]$line) {
  # Not Start-Process: with -WindowStyle it gives the program Windows' default error mode, not the one set above.
  $info = New-Object Diagnostics.ProcessStartInfo "cmd.exe", "/c `"$line`""
  $info.WorkingDirectory = $Root
  $info.UseShellExecute = $false
  $info.CreateNoWindow = $true
  [Diagnostics.Process]::Start($info)
}

function Get-Counts([string]$log) {
  $lines = @(Get-Content (Join-Path $Root $log) -ErrorAction SilentlyContinue)
  [pscustomobject]@{
    Ok = @($lines | Where-Object { $_ -match '^\s*\[OK\]' }).Count
    Failed = @($lines | Where-Object { $_ -match '^\s*\[FAILED\]' }).Count
    Skipped = @($lines | Where-Object { $_ -match '^\s*\[SKIPPED\]' }).Count
  }
}

$work = [Collections.Generic.List[object]]::new()
foreach ($s in $selected) {
  $exe = Join-Path $Root "$binRel\$s.exe"
  $stamp = Join-Path $Root "$binRel\$s.passed"
  $nowTicks = if (Test-Path $exe) { (Get-Item $exe).LastWriteTimeUtc.Ticks } else { 0 }
  $unchanged = ($Mode -eq "fast" -and -not $All -and $Suites.Count -eq 0 -and
                $nowTicks -gt 0 -and $nowTicks -eq $preTicks[$s] -and
                (Test-Path $stamp) -and (Get-Content $stamp) -eq "$nowTicks")
  $work.Add([pscustomobject]@{
    Suite = $s
    State = if ($unchanged) { "done" } else { "queued" }
    Proc = $null
    Log = "$logRel\$s.log"
    ErrLog = "$logRel\$s.err.log"
    Exe = $exe
    Stamp = $stamp
    Ticks = $nowTicks
    Watch = $null
    Run = $null
    Result = if ($unchanged) { "unchanged, passed before" } else { "" }
  })
  if ($unchanged) {
    Write-Host ("{0,-24} run       -  unchanged, passed before" -f $s)
  }
}

try {
  while (@($work | Where-Object State -ne "done").Count -gt 0) {
    foreach ($j in @($work | Where-Object State -eq "queued")) {
      if (@($work | Where-Object State -eq "running").Count -ge $Jobs) { break }
      if (-not (Test-Path $j.Exe)) {
        $j.State = "done"
        $j.Result = "BUILD FAILED (no exe)"
        Write-Host ("{0,-24} run       -  {1}" -f $j.Suite, $j.Result)
        continue
      }
      $j.Watch = [Diagnostics.Stopwatch]::StartNew()
      $j.Proc = Start-SuiteCmd "$binRel\$($j.Suite).exe > $($j.Log) 2> $($j.ErrLog)"
      $j.State = "running"
    }
    if (@($work | Where-Object State -eq "running").Count -gt 0) {
      Start-Sleep -Milliseconds 100
    }
    foreach ($j in @($work | Where-Object State -eq "running")) {
      if (-not $j.Proc.HasExited) { continue }
      $code = $j.Proc.ExitCode
      $j.Run = $j.Watch.Elapsed.TotalSeconds
      $j.State = "done"
      $c = Get-Counts $j.Log
      if ($code -eq 0 -and $c.Failed -eq 0) {
        Set-Content $j.Stamp "$($j.Ticks)"
        $j.Result = ("passed ({0} ok{1})" -f $c.Ok, $(if ($c.Skipped) { ", $($c.Skipped) skipped" } else { "" }))
      } else {
        Remove-Item $j.Stamp -ErrorAction SilentlyContinue
        $j.Result = ("FAILED (exit {0}, {1} failed, {2} ok)" -f $code, $c.Failed, $c.Ok)
      }
      Write-Host ("{0,-24} run {1,6:N1}s  {2}" -f $j.Suite, $j.Run, $j.Result)
    }
  }
} finally {
  foreach ($j in @($work | Where-Object State -eq "running")) {
    if ($j.Proc -and -not $j.Proc.HasExited) { taskkill /T /F /PID $j.Proc.Id 2>&1 | Out-Null }
  }
}

foreach ($j in $work) {
  if ($null -ne $j.Run) { $lastTime[$j.Suite] = [double]$j.Run }
}
if ($lastTime.Count) {
  $lastTime.GetEnumerator() | ForEach-Object { "{0} {1:F1}" -f $_.Key, $_.Value } | Set-Content $timesFile
}

$bad = @($work | Where-Object { $_.Result -like "*FAILED*" })
foreach ($j in $bad) {
  Write-Host ""
  Write-Host "==== $($j.Suite): $($j.Result)  ($($j.Log))"
  $lines = @(Get-Content (Join-Path $Root $j.Log) -ErrorAction SilentlyContinue)
  if ($private -contains $j.Suite) {
    $lines | Where-Object { $_ -match '^\s*\[FAILED\]' }
    # These lines only hold sizes and the names of functions and source files.
    Get-Content (Join-Path $Root $j.ErrLog) -ErrorAction SilentlyContinue | Where-Object { $_ -match '^memory:' } | Select-Object -Last 60
    Write-Host "(details only in its logs: this suite's output can quote private data)"
  } else {
    $lines | Where-Object { $_ -notmatch '^\s*\[OK\]' } | Select-Object -Last 80
    $errLines = @(Get-Content (Join-Path $Root $j.ErrLog) -ErrorAction SilentlyContinue)
    if ($errLines.Count) {
      Write-Host "---- the end of its stderr ($($j.ErrLog)):"
      $errLines | Select-Object -Last $(if ($Mode -eq "memory") { 120 } else { 30 })
    }
  }
}

Show-Warnings
Write-Host ("runtests: {0} suite(s), build {1:N1} s, total {2:N0} s, {3} failed{4}" -f $work.Count, $buildSec, $sw.Elapsed.TotalSeconds, $bad.Count,
  $(if ($warnings.Count) { ", $($warnings.Count) warning(s)" } else { "" }))
exit $(if ($bad.Count) { 1 } else { 0 })
