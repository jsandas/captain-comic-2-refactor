# AGENTS.md

Guidance for anyone (human or AI agent) working in this repository.

## Project Overview

This project is a clean C++20 reimplementation of **Captain Comic II: Fractured Reality** (DOS, 16-bit x86, EGA 320x200, PC speaker audio). The C++ runtime lives in `src/` and `include/comic2/`, with tests in `tests/`.

Primary ground-truth references (do **not** edit these):

- `reference/comic2/comic2_standalone.asm` — authoritative 16-bit MASM/NASM assembly code segment (`1000:XXXX` addresses).
- `reference/comic2/comic2_data.asm` — data segments, palettes, sprites, strings, and tables.
- `reference/comic2/FUNCTION_MAP.md`, `CORE_ENGINE.md`, `REVERSE_ENGINEERING_GUIDE.md`, `ANNOTATION_GUIDE.md` — function/address maps and data layouts.
- `reference/comic2/unpacked.exe.test.c` — Ghidra pseudo-C, secondary cross-reference only. Never compile it.
- `reference/original/` — original game assets (not required for unit tests).
- `reference/dosbox_deterministic.conf` and `reference/run_dosbox.sh` — deterministic DOSBox-X oracle setup.

`PLAN.md` is the live implementation roadmap and progress log. Update it when a phase or subsystem milestone changes. `docs/` contains subsystem and format documentation (including `docs/GAME_REFERENCE_TABLES.md` and `docs/ORACLE_VERIFICATION.md`).

## Reimplementing Assembly as C++

1. **Start from the assembly, not from guesses.**
   - Locate the routine in `reference/comic2/comic2_standalone.asm` (use `FUNCTION_MAP.md` / `CORE_ENGINE.md` to find the address).
   - Read the actual instruction body. Do not trust function names alone; some names are heuristic and known to be misleading (see `ANNOTATION_GUIDE.md`).
   - Cross-check `comic2_data.asm` when a routine reads constants, tables, sprites, or strings.
2. **Record provenance in code.**
   - Reference the DOS address (e.g. `// 1000:2A10 player_update_physics`) and the original routine name/DATA offset in comments next to the ported logic.
   - For nontrivial constants, cite where they come from (`DS:0x0892`, `cs:0x0AF0`, etc.).
   - If a function is not yet fully faithful, mark the gap explicitly and note it in `PLAN.md` rather than silently approximating.
3. **Preserve exact semantics.**
   - Match 16-bit width and signedness with `std::uint8_t`, `std::uint16_t`, `std::int16_t`, etc., and make narrowing/wrapping explicit with `static_cast`.
   - Preserve clamping, overflow/wrap behavior, BCD arithmetic, fixed-point velocity units, tile thresholds, coordinate offsets, and probe/ordering behavior exactly as in the assembly.
   - Keep dispatch/stage ordering, update order, and side effects identical to the original loop.
   - Mirror original file/resource formats byte-for-byte (RLE streams, 4-plane EGA packets, FRPAK/FRDATA/FRCFG/KEYS.DEF/savegame records).
4. **Do not invent behavior or assets.**
   - No speculative gameplay logic, placeholder tables, or “reasonable” formulas when source data exists. Extract or decode the real data.
   - Placeholder/fallback paths are acceptable only when explicit, tested, and documented.
   - Keep original runtime data separate from host/platform concerns.
5. **Module boundaries.**
   - `src/` implements logic; `include/comic2/` declares it.
   - Keep `src/main.cpp` as orchestration only; game logic belongs in subsystem modules wired through dispatcher stage hooks.
   - Isolate DOS hardware (EGA ports, PIT, keyboard, filesystem) behind interfaces (`IFramePresenter`, `IAudioBackend`, resource resolution helpers) so core logic stays testable headlessly.
   - When adding a new source or test file, register it in `CMakeLists.txt`.
6. **Verification against the original.**
   - Prefer deterministic fixtures: scripted input sequences, per-tick state snapshots, frame hashes, and replay logs.
   - Use `comic2::parse_replay_log`, `capture_runtime_snapshots`, and `compare_snapshot_sequences` (`include/comic2/oracle.hpp`) for oracle-style checks. Default tolerances are 1 px / 1 tick; strict tests use 0.
   - Record new oracle fixtures and validation gates in `PLAN.md` and `docs/ORACLE_VERIFICATION.md` when applicable.

## Coding Standards

- **Language/build:** C++20 (`CMAKE_CXX_STANDARD 20`, extensions off), CMake ≥ 3.20, SDL2 is required.
- **Formatting:** 2-space indentation, braces attached to the same line, pointers/references attached to the type where practical. Run `make format` before submitting (uses `clang-format` from Alpine `clang23`; do not hand-format against a different major version).
- **Namespaces/headers:** All library code is in `namespace comic2`. Public headers are `include/comic2/<module>.hpp` with `#pragma once`; sources are `src/<module>.cpp`; internal helpers live in anonymous namespaces.
- **Naming:** `snake_case` for functions/variables, `PascalCase` for types/enums, `kPascalCase` for constants, `UPPER_SNAKE` for macros (avoid macros). Module APIs should mirror original routine names where they map 1:1 (e.g. `player_update_physics`, `ent_build_room_entity_list`).
- **Types:** Use fixed-width `<cstdint>` types (`std::size_t` for sizes/indices). Avoid `int`/`unsigned` in data structures that mirror DOS formats. Use `std::optional` for fallible lookups/parsers, not sentinel values, unless the original sentinel is part of the observable behavior.
- **Includes:** Standard headers first, then project headers (`"comic2/..."`), alphabetized within groups. Keep headers self-contained.
- **Comments:** Use comments to document DOS provenance, invariants, and non-obvious parity details. Do not narrate obvious code.
- **Warnings:** Code must compile cleanly with `-Wall -Wextra -Wpedantic -Werror` under Debug. Avoid unused variables/parameters (or mark `(void)` where parity keeps a parameter unused), sign-conversion smell, and implicit narrowing.
- **Static analysis:** Code must pass `cppcheck --enable=all --inconclusive --check-level=exhaustive`. Prefer fixing findings over suppressing them; use inline suppressions only with a justified comment.
- **Portability:** CI builds on Linux (g++), macOS, and Windows (MSVC x64 + vcpkg static SDL2). Avoid POSIX-only APIs in shared code; guard platform-specific code and use existing helpers (e.g. `ScopedEnvVar` pattern in tests).
- **Memory/errors:** No raw owning pointers or manual `new`/`delete`; use RAII/standard containers. Prefer returning errors/`std::optional` or throwing `std::runtime_error` at API boundaries for invalid data, consistent with surrounding code.
- **Style consistency:** Match nearby code patterns before introducing new abstractions. Keep changes focused; do not reformat or rewrite unrelated files.

## Testing Standards

- Tests are plain C++ executables using the lightweight harness in `tests/`:
  - Add tests in the relevant `tests/<subsystem>_tests.cpp` file.
  - Define `void run_<name>_tests()` (or `run_<name>_test_suite`) containing `test_*` functions.
  - Use the local `expect(bool, const char *message)` helper that throws `std::runtime_error`.
  - Declare the suite `extern void run_<name>_tests();` and call it from `main()` in `tests/unit_tests_main.cpp`.
  - Add any new test source file to the `comic2_unit_tests` target in `CMakeLists.txt`.
- Tests must be **deterministic and headless**: no sleeps, wall-clock timing, real audio/video devices, network, or interactive input. `unit_tests_main.cpp` sets `SDL_VIDEODRIVER=dummy` and `SDL_AUDIODRIVER=dummy`; keep it that way.
- Build test fixtures in memory (tile grids, EGA surfaces, encoded streams) rather than depending on `reference/original/`. Tests that need original assets must skip cleanly when assets are absent; CI can require them via `COMIC2_REQUIRE_ORIGINAL_ASSETS=1`.
- Every ported routine or behavior change needs targeted tests:
  - Exact numeric/edge cases from the assembly (bounds, signed/unsigned transitions, BCD carry/clamp, overflow wrapping).
  - Parity checks: expected state snapshots, dispatcher stage traces, or planar frame hashes.
  - Regression tests for bugs fixed (assert the corrected behavior, not just no-crash).
- Preserve existing integration gates in `tests/integration_gates_tests.cpp` (Gates A–E) and end-to-end/oracle suites; extend them when adding behavior.
- Keep tests readable and table-driven where cases share structure; isolate side effects (temporary files, env vars) with RAII helpers.

## Required Quality Controls

The `Makefile` is the canonical interface. Before considering a change complete, run:

```bash
make build      # cmake configure + build
make run-tests  # ctest (Debug, dummy SDL drivers) + headless comic2_renderer_demo
make quality    # cppcheck + format-check + check-compiler_warnings
```

Individual targets:

- `make cppcheck` — runs `cppcheck` in Docker (`alpine:edge`, exhaustive, `--error-exitcode=1`, `-I include src tests`). Must report zero errors.
- `make format-check` — runs `clang-format --dry-run --Werror` (Alpine `clang23`) over `src`, `include`, `tests` (`*.cpp`, `*.hpp`, `*.cc`, `*.h`). Must be clean.
- `make format` — applies the same `clang-format` in place. Commit formatting-only changes separately when practical, as done in history.
- `make check-compiler_warnings` — configures `Debug` with `-Wall -Wextra -Wpedantic -Werror` and builds. Must have zero warnings.
- `make run-tests` — runs `ctest --output-on-failure --build-config Debug` with `SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=dummy`, then runs `./comic2_renderer_demo` with `SDL_VIDEODRIVER=dummy`. All tests and the demo must pass.
- `make run` — builds and runs the renderer demo interactively.
- `make runapp` — builds and runs `./build/comic2_reimpl reference/original`.
- `make tools` / `make clean-tools` — build/clean `tools/djlink/djlink` and `tools/djlink/bindiff` (requires `g++`); only needed for binary-structure tooling.

CI (`.github/workflows/`) additionally runs:

- Debug and Release builds on Ubuntu, macOS, and Windows with SDL2, `ctest`, and the headless renderer demo.
- The same `cppcheck`, `clang-format` (clang23), and strict-warning checks as `make quality`.

Do not merge or finish a task with failing tests, warnings, cppcheck findings, or formatting drift. If Docker is unavailable locally, run the equivalent commands natively (`clang-format` compatible version, native `cppcheck`) and report that `make quality` still needs CI confirmation.
