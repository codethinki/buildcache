# Agent Guidelines for BuildCache

BuildCache is a compiler cache (similar to ccache) that wraps compilers to cache and reuse build results. It supports GCC, Clang, MSVC, Rust, and others, plus extensibility via Lua scripts.

## Build

From repo root:

```bash
cmake -S src -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

OpenSSL is optional (for crypto); pass `-DDISABLE_SSL=on` to skip it.

## Test

```bash
cd build
ctest -j 10
```

System tests (requires a working build in `build/`, Linux only):

```bash
test_scripts/run_file_lock_stresstest.sh
test_scripts/build_with_buildcache.sh
test_scripts/run_rust_wrapper_tests.sh
```

## Lint

```bash
test_scripts/run_linters.py -p build
```

This runs `clang-tidy` using the compile commands from the build directory, plus `clang-format` and `luacheck`.

Lint configurations:

- `src/.clang-tidy`
- `src/.clang-format`
- `lua-examples/.luacheckrc`

## Code Style

- **Language**: C++11 only.
- **Formatting**: `clang-format` — rules are in `src/.clang-format`. Run it before committing.
- **Naming**: `snake_case` for most identifiers; `SHOUTY_CASE` for compile-time constants; `_t` suffix for types; `m_` prefix for class members; `s_` prefix for static scope variables.
- **Comments**: Full sentences with capitalization and a trailing period. Use `/// @foo` Doxygen style for functions/interfaces.
- **Includes**: Include what you use.

## Repository Layout

| Path | Description |
|------|-------------|
| `src/` | All C++ source code |
| `src/wrappers/` | Compiler-specific wrapper implementations |
| `src/cache/` | Cache backend logic |
| `src/base/` | Portability and utility modules |
| `src/third_party/` | Vendored dependencies |
| `doc/` | Documentation |
| `lua-examples/` | Example Lua plugin scripts |
| `test_scripts/` | System/integration test scripts |
| `docker/` | Docker images used for CI |

## Lua Interface

The Lua plugin system mirrors the C++ `program_wrapper_t` interface (defined in
`src/wrappers/program_wrapper.hpp`). Each virtual method has an exact Lua counterpart; if a Lua
script does not define a function, `lua_wrapper_t` falls back to the C++ base-class behaviour.

**When modifying `program_wrapper_t`:**

- Any new or renamed virtual method must have a matching entry added to `lua_wrapper_t`
  (`src/wrappers/lua_wrapper.cpp`).
- Update `doc/lua.md` to document the new/changed Lua function.
- Review all scripts in `lua-examples/` and update any that are affected by the interface change.

## Git Conventions

- Use a **feature branch** per patch; rebase onto master (do not merge).
- Commit messages: imperative mood, proper capitalization (e.g. `Fix cache key collision on Windows`).
- Keep commits atomic and well-described.

## Portability

All code must be portable across Linux, macOS, and Windows. Platform differences are abstracted in `src/base/` (e.g. `file_utils.cpp`). Do not introduce platform-specific code outside of those abstraction layers.
