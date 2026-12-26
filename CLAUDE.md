# Notes for Claude

This folder supports Python → C conversions. When working on one:

1. Read [DEPENDENCIES.md](DEPENDENCIES.md), [SETUP.md](SETUP.md), [PITFALLS.md](PITFALLS.md) and [CHECKLIST.md](CHECKLIST.md)
   before writing code.
2. Build every new app as **C23** with **GCC 16.2, which is in `C:\mingw64-16.2\bin`**, and without Qt: start from
   `examples\CMakeLists.txt` and `examples\build.bat`, which are set up for it (SETUP.md, "The compiler: GCC 16.2").
   Qt's GCC 13.1, and C17 with it, is only for an app that still uses Qt.
3. Follow the checklist's order. Keep existing data readable byte for byte.
4. When a bug takes real effort to find, add it to PITFALLS.md with the fix.
5. When a toolchain detail changes (a version, a path, a flag), update SETUP.md.
   When a project starts using a dependency, or a version changes, update DEPENDENCIES.md.
6. Test through the project's `build.bat test` wrapper around `C:\CKit\tools\runtests.ps1`
   (SETUP.md, "Tests"). Don't hand-invoke `gcc` in a loop over suites (it misses the
   shared environment and rebuilds unchanged code). A suite listed in `-PrivateSuites`
   can quote private data: read only the `[FAILED]` names the runner prints, never its logs.
   - after each edit, `.\build.bat test`: builds incrementally with Ninja and runs only the suites
     whose exe rebuilt;
   - before you finish, `.\build.bat test -Mode full`, and `-Mode memory` if the project links `ckit::base`;
   - for a crash, `.\build.bat test -Mode debug -Suites <suite>`, then gdb.
7. Move a module into `lib/` only when a second project needs it. Then point both projects
   at `C:\CKit` via `add_subdirectory` and delete the duplicate copies.
8. Never commit large binaries (Qt, CUDA, ffmpeg, ONNX Runtime, models) here.
9. Users' data may be private. Follow the "Private data" section of PITFALLS.md, and
   ask the user what is private before touching real data.
