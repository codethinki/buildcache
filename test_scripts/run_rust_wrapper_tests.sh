#!/usr/bin/env bash
# System tests for the Rust wrapper, using a fake rustc compiler shim.
#
# The shim implements just enough of the rustc command line interface for the wrapper to do its
# job: -vV, --print=sysroot, --print file-names, --emit dep-info and regular "compilation" (it
# produces deterministic fake artifacts). This allows testing cache behavior without a real Rust
# toolchain.
#
# Set WRAPPER=sccache to run the same cases against sccache instead of buildcache. Cases that
# assert a policy specific to one wrapper declare so with `only_for_wrapper`. Divergences are
# informative rather than bugs in either tool: the suite encodes BuildCache's policy.
set -euo pipefail

fail() {
  echo "FAIL: $*" >&2
  exit 1
}

is_windows() {
  [[ "$(uname -s)" =~ ^(MINGW|MSYS) ]]
}

# buildcache is the default, and also the fallback for an unrecognized value. A missing sccache is
# still an error when it was asked for explicitly, since silently testing the other wrapper would
# report a pass for something that never ran.
WRAPPER="${WRAPPER:-buildcache}"
case "${WRAPPER}" in
  buildcache | sccache) ;;
  *)
    echo "WARNING: unknown WRAPPER '${WRAPPER}', falling back to buildcache" >&2
    WRAPPER=buildcache
    ;;
esac

# Locate the wrapper executable.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
if [[ "${WRAPPER}" == "buildcache" ]]; then
  WRAPPER_EXE="${BUILDCACHE:-${SCRIPT_DIR}/../build/buildcache}"
else
  WRAPPER_EXE="${SCCACHE:-$(command -v sccache || true)}"
fi
[[ -n "${WRAPPER_EXE}" && -x "${WRAPPER_EXE}" ]] ||
  fail "${WRAPPER} executable not found at '${WRAPPER_EXE}'"

# Create a temporary playground, Windows paths if needed.
TMP_ROOT="$(mktemp -d)"
if is_windows; then
  TMP_ROOT="$(cygpath -m "${TMP_ROOT}")"
fi
cleanup() {
  if [[ "${WRAPPER}" == "sccache" ]]; then
    "${WRAPPER_EXE}" --stop-server > /dev/null 2>&1 || true
  fi
  rm -rf "${TMP_ROOT}"
}
trap cleanup EXIT

export FAKE_SYSROOT="${TMP_ROOT}/sysroot"
FAKE_BIN="${FAKE_SYSROOT}/bin"
WORK_DIR="${TMP_ROOT}/work"
OUT_DIR="${WORK_DIR}/out"
mkdir -p "${FAKE_BIN}" "${FAKE_SYSROOT}/lib" "${WORK_DIR}" "${OUT_DIR}"

if [[ "${WRAPPER}" == "buildcache" ]]; then
  # A private cache directory for this test run, and cache hits/misses printed for visibility.
  export BUILDCACHE_DIR="${TMP_ROOT}/cache"
  export BUILDCACHE_DEBUG=2
else
  # sccache reads its configuration when the server starts, so the server has to be restarted for
  # the private cache directory to take effect.
  export SCCACHE_DIR="${TMP_ROOT}/cache"
  "${WRAPPER_EXE}" --stop-server > /dev/null 2>&1 || true
fi

# The fake rustc appends one line per real compilation here, so that tests can tell a served cache
# entry from a fallback to the real compiler. Helper invocations (-vV, --print, dep-info) are not
# recorded, since those still happen on a hit.
export RUSTC_COMPILE_LOG="${TMP_ROOT}/compiles.log"
: > "${RUSTC_COMPILE_LOG}"

# The fake compiler sysroot needs at least one shared library (it is hashed as part of the
# program ID).
echo "fake stdlib" > "${FAKE_SYSROOT}/lib/libstd-fake.so"
echo "fake stdlib" > "${FAKE_BIN}/std-fake.dll"

# The source file.
echo 'fn answer() -> u32 { 42 }' > "${WORK_DIR}/input.rs"

# Create the fake rustc.
cat > "${FAKE_BIN}/rustc" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

# A leading "+toolchain" argument is how a wrapper probes for a rustup proxy. Real rustc rejects
# it, and so must the shim, or the wrapper concludes that it is talking to rustup.
case "${1:-}" in
  +*)
    echo "error: toolchain overrides are not supported by rustc" >&2
    exit 1
    ;;
esac

abs_path() {
  if [[ "$(uname -s)" =~ ^(MINGW|MSYS) ]]; then
    cygpath -m "$(realpath "$1")"
  else
    realpath "$1"
  fi
}

crate_name=""
out_dir=""
dep_info_out=""
input=""
emit=""
from_stdin=0
panic_abort=0
prev=""
prevprev=""
for arg in "$@"; do
  case "${prev}" in
    --crate-name) crate_name="${arg}" ;;
    --out-dir) out_dir="${arg}" ;;
    -o) dep_info_out="${arg}" ;;
    # The emit kinds may be given as a separate argument rather than joined with '='.
    --emit) emit="${arg}" ;;
    # A code generation option may likewise be separated from its value.
    -C | --codegen)
      case "${arg}" in
        panic=abort) panic_abort=1 ;;
      esac
      ;;
  esac
  case "${arg}" in
    --emit=*) emit="${arg#--emit=}" ;;
    -Cpanic=abort | --codegen=panic=abort) panic_abort=1 ;;
    -) from_stdin=1 ;;
    *.rs) input="${arg}" ;;
  esac
  prevprev="${prev}"
  prev="${arg}"
done

# A dependency discovery run asks for dep-info and nothing else. A real compilation asks for a list
# that happens to include it, so matching a substring here would misread the compile invocation.
emit_dep_info=0
if [[ "${emit}" == "dep-info" && -n "${dep_info_out}" ]]; then
  emit_dep_info=1
fi

# Version query (used for the program ID). sccache rejects a compiler whose -vV output has no
# "host:" line, so the whole block is needed.
if [[ "$*" == "-vV" ]]; then
  printf '%s\n' \
    "rustc 1.99.0 (fake rustc for buildcache tests)" \
    "binary: rustc" \
    "commit-hash: unknown" \
    "commit-date: unknown" \
    "host: x86_64-unknown-linux-gnu" \
    "release: 1.99.0" \
    "LLVM version: 19.1.0"
  exit 0
fi

# Compiling from stdin is how sccache probes the rlib format. We cannot produce a real rlib, so
# fail rather than write something that it would misparse.
if [[ ${from_stdin} -eq 1 ]]; then
  echo "error: the fake rustc cannot compile from stdin" >&2
  exit 1
fi

# Sysroot query (used for the program ID).
if [[ "$*" == "--print=sysroot" ]]; then
  echo "${FAKE_SYSROOT}"
  exit 0
fi

# File name query (always the last two arguments when used by buildcache).
if [[ "${prevprev}" == "--print" && "${prev}" == "file-names" ]]; then
  echo "lib${crate_name}.rlib"
  exit 0
fi

if [[ ${emit_dep_info} -eq 1 ]]; then
  # Emit Makefile style dep-info, with an environment dependency record. Like real rustc, an
  # unset variable is recorded without '=' (which is distinct from an empty value).
  #
  # "-C panic=abort" pulls in an extra source file, standing in for a real cfg(panic = "abort")
  # module. A discovery run that dropped the option would report a dependency set that does not
  # describe the compilation it is meant to describe.
  deps="$(abs_path "${input}")"
  if [[ ${panic_abort} -eq 1 && -f extra.rs ]]; then
    deps="${deps} $(abs_path extra.rs)"
  fi
  # rustc escapes spaces in paths as "\ ", and leaves every other character alone.
  if [[ -f "with space.rs" ]]; then
    deps="${deps} $(abs_path "with space.rs" | sed 's/ /\\ /g')"
  fi
  {
    if [[ -n "${BUILDCACHE_TEST_BROKEN_DEPINFO:-}" ]]; then
      echo "a line with no target separator at all"
    else
      echo "lib${crate_name}.rlib: ${deps}"
    fi
    if [[ -z "${BUILDCACHE_TEST_VALUE+x}" ]]; then
      echo "# env-dep:BUILDCACHE_TEST_VALUE"
    else
      echo "# env-dep:BUILDCACHE_TEST_VALUE=${BUILDCACHE_TEST_VALUE}"
    fi
  } > "${dep_info_out}"
  exit 0
fi

# Regular compilation: create the expected artifacts.
echo "$*" >> "${RUSTC_COMPILE_LOG}"
mkdir -p "${out_dir}"
echo "fake rlib (BUILDCACHE_TEST_VALUE=${BUILDCACHE_TEST_VALUE:-})" \
  > "${out_dir}/lib${crate_name}.rlib"
echo "fake rmeta" > "${out_dir}/lib${crate_name}.rmeta"
echo "fake dep-info" > "${out_dir}/${crate_name}.d"
EOF
chmod +x "${FAKE_BIN}/rustc"

FAKE_RUSTC="${FAKE_BIN}/rustc"
if is_windows; then
  # The wrapper still recognizes rustc.cmd by its base name.
  printf '@bash "%%~dp0rustc" %%*\r\n' > "${FAKE_BIN}/rustc.cmd"
  FAKE_RUSTC="${FAKE_BIN}/rustc.cmd"
fi

# Extra rustc arguments, appended by individual test cases.
RUSTC_EXTRA_ARGS=()

# Run the wrapper with the fake rustc.
#
# Note: The --diagnostic-width option is excluded from the canonical hash but is part of the direct
# mode hash, so unique widths give each test case a fresh direct mode key (otherwise a direct hit
# would bypass the canonical lookup that we want to exercise). sccache likewise excludes it.
#
# --edition is passed joined rather than separated: sccache has no table entry for it, so with a
# separate value it takes the "2015" for the input file and then declines the whole invocation as
# having multiple inputs.
run_wrapper() {
  local value="$1"
  local width="$2"
  local terminate="$3"
  shift 3
  # The special value @UNSET@ unsets the variable (distinct from setting it to an empty value).
  local value_env=(BUILDCACHE_TEST_VALUE="${value}")
  if [[ "${value}" == "@UNSET@" ]]; then
    value_env=(-u BUILDCACHE_TEST_VALUE)
  fi
  local wrapper_env=()
  if [[ "${WRAPPER}" == "buildcache" ]]; then
    wrapper_env=(BUILDCACHE_TERMINATE_ON_MISS="${terminate}")
  fi
  (
    cd "${WORK_DIR}"
    env "${value_env[@]}" ${wrapper_env[@]+"${wrapper_env[@]}"} "$@" \
      "${WRAPPER_EXE}" "${FAKE_RUSTC}" \
      --crate-name test --crate-type rlib --edition=2015 \
      --emit link,metadata,dep-info --out-dir "${OUT_DIR}" \
      --diagnostic-width "${width}" \
      ${RUSTC_EXTRA_ARGS[@]+"${RUSTC_EXTRA_ARGS[@]}"} input.rs
  )
}

# Declare that a case asserts a policy specific to one wrapper. Returns non-zero for the others, so
# the caller can skip the case instead of reporting a failure that is really a policy difference.
only_for_wrapper() {
  if [[ "${WRAPPER}" == "$1" ]]; then
    return 0
  fi
  echo "SKIP (${WRAPPER}): $2"
  return 1
}

expect_hit() {
  local before
  before="$(compile_count)"
  run_wrapper "$@" || fail "expected a cache hit, but got a miss"
  [[ -f "${OUT_DIR}/libtest.rlib" ]] || fail "expected libtest.rlib to be restored"
  [[ "$(compile_count)" -eq "${before}" ]] || fail "a cache hit must not invoke the compiler"
}

expect_miss() {
  if [[ "${WRAPPER}" == "buildcache" ]]; then
    # Terminate-on-miss additionally proves that the miss was detected before any compilation.
    if run_wrapper "$@"; then
      fail "expected a cache miss, but got a hit"
    fi
    [[ ! -e "${OUT_DIR}/libtest.rlib" ]] || fail "no output files should exist after a miss"
    return
  fi

  # Without a terminate-on-miss equivalent, a miss is what makes the compiler run.
  local before
  before="$(compile_count)"
  run_wrapper "$@" || fail "wrapper invocation failed"
  [[ "$(compile_count)" -gt "${before}" ]] || fail "expected a cache miss, but got a hit"
}

clear_outputs() {
  rm -f "${OUT_DIR}"/*
}

# The number of real compilations performed so far.
compile_count() {
  wc -l < "${RUSTC_COMPILE_LOG}"
}

# Create a static library holding the given contents. These have to be real ar archives: sccache
# hashes static libraries by walking the archive members (skipping headers and timestamps, because
# Apple's ar stamps entries), and errors out on anything it cannot parse.
make_static_lib() {
  local path="$1"
  local contents="$2"
  local dir base member
  dir="$(dirname "${path}")"
  base="$(basename "${path}")"
  member="${base%.a}.txt"
  # No ar on Windows, roll our own: magic, 60 byte header, data, pad to even.
  {
    printf '!<arch>\n'
    printf '%-16s%-12s%-6s%-6s%-8s%-10s`\n' "${member}/" 0 0 0 644 "${#contents}"
    printf '%s' "${contents}"
    if (( ${#contents} % 2 )); then printf '\n'; fi
  } > "${path}"
}

echo "Test: A changed env-dep value must invalidate the canonical cache entry"

# Populate the cache with value A.
run_wrapper A 101 false || fail "population run failed"
clear_outputs

# Sanity: an unchanged invocation hits.
expect_hit A 101 true
clear_outputs

# Changing only the env-dep value must miss.
expect_miss B 102 true

# Populate value B and verify that the unchanged variant hits.
run_wrapper B 102 false || fail "population run failed"
clear_outputs
expect_hit B 102 true
clear_outputs

echo "Test: Env-dep values containing '=' and ':' are preserved exactly"

# Populate with a value that contains both '=' and ':'.
run_wrapper "a=b:c" 103 false || fail "population run failed"
clear_outputs

# The exact same value hits, a different value with the same prefix misses.
expect_hit "a=b:c" 103 true
clear_outputs
expect_miss "a=b:d" 104 true

if only_for_wrapper buildcache \
  "sccache's parse_env_dep_info maps an unset variable to an empty value, so the two collide"; then
  echo "Test: An unset env-dep variable is distinct from an empty one"

  # Populate with the variable unset.
  run_wrapper "@UNSET@" 106 false || fail "population run failed"
  clear_outputs

  # An unchanged (unset) invocation hits.
  expect_hit "@UNSET@" 106 true
  clear_outputs

  # Setting it to an empty value must miss.
  expect_miss "" 107 true

  # Populate the empty value and verify that it hits when unchanged.
  run_wrapper "" 107 false || fail "population run failed"
  clear_outputs
  expect_hit "" 107 true
  clear_outputs

  # Returning to the unset state must hit the original unset entry (the two entries coexist
  # distinctly in the cache).
  expect_hit "@UNSET@" 108 true
fi

echo "Test: Only environment variables with a CARGO_ prefix are included"

# Populate with NOT_CARGO_FOO set to one value.
run_wrapper E 105 false NOT_CARGO_FOO=one || fail "population run failed"
clear_outputs

# Changing NOT_CARGO_FOO must not cause a miss (it does not begin with CARGO_).
expect_hit E 105 true NOT_CARGO_FOO=two
clear_outputs

# Every case below populates the cache with one set of options and then changes exactly one
# output-affecting option. A changed option must never produce a hit.
expect_canonical_miss() {
  local description="$1"
  local populate="$2"
  local mutate="$3"
  echo "Test: ${description}"

  # shellcheck disable=SC2206 # deliberate word splitting, the arguments contain no whitespace
  RUSTC_EXTRA_ARGS=(${populate})
  run_wrapper X 200 false || fail "population run failed"
  clear_outputs
  expect_hit X 201 true
  clear_outputs

  # shellcheck disable=SC2206
  RUSTC_EXTRA_ARGS=(${mutate})
  expect_miss X 202 true

  # The mutated variant must be cacheable in its own right.
  run_wrapper X 203 false || fail "population run failed"
  clear_outputs
  expect_hit X 204 true
  clear_outputs
  RUSTC_EXTRA_ARGS=()
}

expect_canonical_miss "A changed --cfg value must not hit" \
  '--cfg feature_a' '--cfg feature_b'

expect_canonical_miss "A changed --edition must not hit" \
  '--edition=2018' '--edition=2021'

expect_canonical_miss "A changed lint level must not hit" \
  '-D warnings' '-A warnings'

if only_for_wrapper buildcache \
  "sccache sorts externs and omits the logical crate name too, so it shares this defect"; then
  echo "Test: Swapped extern crate names must not hit"

  # Two distinct extern artifacts. Their contents are hashed as input files, so a plain reordering is
  # invisible; only the logical name each one is bound to distinguishes the two invocations.
  echo 'extern x' > "${WORK_DIR}/libx.rlib"
  echo 'extern y' > "${WORK_DIR}/liby.rlib"

  RUSTC_EXTRA_ARGS=(--extern a=libx.rlib --extern b=liby.rlib)
  run_wrapper X 210 false || fail "population run failed"
  clear_outputs
  expect_hit X 211 true
  clear_outputs

  # Swapping which artifact each name is bound to changes what the crate compiles against, while
  # leaving the set of extern contents identical.
  RUSTC_EXTRA_ARGS=(--extern a=liby.rlib --extern b=libx.rlib)
  expect_miss X 212 true
  RUSTC_EXTRA_ARGS=()
fi

echo "Test: A changed --diagnostic-width alone must hit"

# --diagnostic-width is deliberately excluded from the canonical hash, because cargo derives it
# from the terminal width. The direct mode keys differ, so this exercises the canonical lookup.
run_wrapper X 220 false || fail "population run failed"
clear_outputs
expect_hit X 221 true
clear_outputs

# An option that the wrapper refuses must fall back to the real compiler rather than be served
# from a cache entry populated without it. A fallback exits successfully just like a hit, so the
# compile log is what distinguishes them.
expect_fallback() {
  local description="$1"
  local width="$2"
  shift 2
  echo "Test: ${description}"

  RUSTC_EXTRA_ARGS=()
  run_wrapper X "${width}" false || fail "population run failed"
  clear_outputs

  # Establish the oracle: a served cache entry does not run the compiler.
  local before
  before="$(compile_count)"
  expect_hit X "${width}" true
  [[ "$(compile_count)" -eq "${before}" ]] || fail "a cache hit must not invoke the compiler"
  clear_outputs

  RUSTC_EXTRA_ARGS=("$@")
  before="$(compile_count)"
  run_wrapper X "${width}" false || fail "fallback run failed"
  [[ "$(compile_count)" -gt "${before}" ]] || fail "expected a fallback to the real compiler"
  clear_outputs

  # Repeating the invocation must compile again. A declined invocation is never cached, so it can
  # never hit; merely missing the cache would have populated an entry that this run would find.
  before="$(compile_count)"
  run_wrapper X "${width}" false || fail "repeated fallback run failed"
  [[ "$(compile_count)" -gt "${before}" ]] || fail "invocation was cached instead of declined"
  RUSTC_EXTRA_ARGS=()
  clear_outputs
}

if only_for_wrapper buildcache \
  "sccache accepts unknown flags and hashes them verbatim rather than declining"; then
  expect_fallback "An unknown option must fall back to the real compiler" 230 \
    --some-future-rustc-option
fi

# Incremental compilation emits an artifact tree that the wrapper neither enumerates nor restores.
expect_fallback "Incremental compilation must fall back to the real compiler" 240 \
  -C "incremental=${WORK_DIR}/incremental"

echo "Test: A changed native static library must not hit"

# Two search directories, each holding a different libfoo.a. Only the contents of the resolved
# library affect the result, so the wrapper has to find it and hash it.
LIB_A="${WORK_DIR}/liba"
LIB_B="${WORK_DIR}/libb"
mkdir -p "${LIB_A}" "${LIB_B}"
make_static_lib "${LIB_A}/libfoo.a" 'static library A'
make_static_lib "${LIB_B}/libfoo.a" 'static library B'

RUSTC_EXTRA_ARGS=(-L "native=${LIB_A}" -l static=foo)
run_wrapper X 250 false || fail "population run failed"
clear_outputs
expect_hit X 251 true
clear_outputs

# Changing the contents of the resolved library must miss. The replacement has the same length and
# the timestamp is restored, so this proves the content is hashed rather than the metadata.
STAMP="${WORK_DIR}/stamp"
touch -r "${LIB_A}/libfoo.a" "${STAMP}"
make_static_lib "${LIB_A}/libfoo.a" 'static library C'
touch -r "${STAMP}" "${LIB_A}/libfoo.a"
expect_miss X 252 true

# Restoring the original contents must hit the original entry again.
make_static_lib "${LIB_A}/libfoo.a" 'static library A'
expect_hit X 253 true
clear_outputs

echo "Test: The -L search order decides which static library is resolved"

# A separate library, so that neither ordering can hit an entry populated by an earlier case. The
# same -l request with the search directories in the opposite order resolves a different file, so
# the two invocations must not share a cache entry.
make_static_lib "${LIB_A}/libbar.a" 'other library A'
make_static_lib "${LIB_B}/libbar.a" 'other library B'

RUSTC_EXTRA_ARGS=(-L "native=${LIB_B}" -L "native=${LIB_A}" -l static=bar)
run_wrapper X 260 false || fail "population run failed"
clear_outputs
expect_hit X 261 true
clear_outputs

RUSTC_EXTRA_ARGS=(-L "native=${LIB_A}" -L "native=${LIB_B}" -l static=bar)
expect_miss X 262 true

echo "Test: A -L order that resolves the same contents shares a cache entry"

# The converse: -L is deliberately excluded from the canonical key, so two orderings that resolve
# libraries with identical contents must share an entry rather than fragment the cache.
make_static_lib "${LIB_A}/libsame.a" 'same contents'
make_static_lib "${LIB_B}/libsame.a" 'same contents'

RUSTC_EXTRA_ARGS=(-L "native=${LIB_A}" -L "native=${LIB_B}" -l static=same)
run_wrapper X 265 false || fail "population run failed"
clear_outputs
RUSTC_EXTRA_ARGS=(-L "native=${LIB_B}" -L "native=${LIB_A}" -l static=same)
expect_hit X 266 true
clear_outputs

echo "Test: A bare -L is equivalent to an explicit -L native="

# Populate using the explicit kind, then assert the bare form hits the same entry.
RUSTC_EXTRA_ARGS=(-L "native=${LIB_A}" -l static=foo)
run_wrapper X 270 false || fail "population run failed"
clear_outputs
RUSTC_EXTRA_ARGS=(-L "${LIB_A}" -l static=foo)
expect_hit X 271 true
clear_outputs

echo "Test: A -l static modifier does not change which library is resolved"

# The modifiers affect linking, not resolution, so the library must still be found. The invocation
# is not expected to hit the entry above, since "-l" is hashed as written.
RUSTC_EXTRA_ARGS=(-L "native=${LIB_A}" -l "static:+whole-archive=foo")
run_wrapper X 280 false || fail "population run failed"
clear_outputs
expect_hit X 281 true
clear_outputs

# An unresolvable static library must fall back rather than be cached without being hashed.
if only_for_wrapper buildcache \
  "sccache silently drops unresolvable static libraries and caches without hashing them"; then
  expect_fallback "An unresolvable static library must fall back to the real compiler" 290 \
    -L "native=${LIB_A}" -l static=nosuchlibrary
fi

echo "Test: A -C option that changes the dependency set must be used for discovery"

# The shim reports extra.rs as a dependency only when -C panic=abort is given, standing in for a
# cfg(panic = "abort") module. Dependency discovery therefore has to run with the option in place,
# or extra.rs never becomes an implicit input and a change to it goes unnoticed.
echo 'fn extra() -> u32 { 1 }' > "${WORK_DIR}/extra.rs"

RUSTC_EXTRA_ARGS=(-C panic=abort)
run_wrapper X 300 false || fail "population run failed"
clear_outputs
expect_hit X 301 true
clear_outputs

# Changing the file that only the -C variant depends on must miss.
echo 'fn extra() -> u32 { 2 }' > "${WORK_DIR}/extra.rs"
expect_miss X 302 true

echo "Test: A file outside the dependency set does not invalidate the entry"

# The converse: without the option, extra.rs is not a dependency, so changing it must not matter.
RUSTC_EXTRA_ARGS=()
run_wrapper X 310 false || fail "population run failed"
clear_outputs
echo 'fn extra() -> u32 { 3 }' > "${WORK_DIR}/extra.rs"
expect_hit X 311 true
clear_outputs

echo "Test: A dependency whose path contains a space must be tracked"

# rustc escapes such a path as "with\ space.rs". Splitting the line on literal spaces yields
# fragments that do not exist, which used to throw and leave the invocation uncached entirely.
echo 'fn spaced() -> u32 { 1 }' > "${WORK_DIR}/with space.rs"

run_wrapper X 320 false || fail "population run failed"
clear_outputs
expect_hit X 321 true
clear_outputs

echo 'fn spaced() -> u32 { 2 }' > "${WORK_DIR}/with space.rs"
expect_miss X 322 true
rm -f "${WORK_DIR}/with space.rs"
clear_outputs

if only_for_wrapper buildcache \
  "sccache returns an empty dependency set for an unparseable line and caches on it"; then
  echo "Test: Dep-info that cannot be parsed must not be cached"

  # Populate a normal entry first, so that a wrongly cached result would have something to hit.
  run_wrapper X 330 false || fail "population run failed"
  clear_outputs

  # Two runs with unparseable dep-info must both compile: a declined invocation is never cached,
  # whereas merely missing would have populated an entry for the second run to find.
  for attempt in 1 2; do
    before="$(compile_count)"
    run_wrapper X 330 false BUILDCACHE_TEST_BROKEN_DEPINFO=1 || fail "run ${attempt} failed"
    [[ "$(compile_count)" -gt "${before}" ]] || fail "unparseable dep-info was cached"
    clear_outputs
  done
fi

echo "PASS"
