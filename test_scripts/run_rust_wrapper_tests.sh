#!/usr/bin/env bash
# System tests for the Rust wrapper, using a fake rustc compiler shim.
#
# The shim implements just enough of the rustc command line interface for the wrapper to do its
# job: -vV, --print=sysroot, --print file-names, --emit=dep-info and regular "compilation" (it
# produces deterministic fake artifacts). This allows testing cache behavior without a real Rust
# toolchain.
set -euo pipefail

fail() {
  echo "FAIL: $*" >&2
  exit 1
}

# Locate the buildcache executable.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILDCACHE="${BUILDCACHE:-${SCRIPT_DIR}/../build/buildcache}"
[[ -x "${BUILDCACHE}" ]] || fail "buildcache executable not found at ${BUILDCACHE}"

# Create a temporary playground.
TMP_ROOT="$(mktemp -d)"
cleanup() {
  rm -rf "${TMP_ROOT}"
}
trap cleanup EXIT

FAKE_BIN="${TMP_ROOT}/bin"
export FAKE_SYSROOT="${TMP_ROOT}/sysroot"
WORK_DIR="${TMP_ROOT}/work"
OUT_DIR="${WORK_DIR}/out"
mkdir -p "${FAKE_BIN}" "${FAKE_SYSROOT}/lib" "${WORK_DIR}" "${OUT_DIR}"

# A private cache directory for this test run.
export BUILDCACHE_DIR="${TMP_ROOT}/cache"

# Print cache hits/misses etc. for visibility.
export BUILDCACHE_DEBUG=2

# The fake rustc appends one line per real compilation here, so that tests can tell a served cache
# entry from a fallback to the real compiler. Helper invocations (-vV, --print, dep-info) are not
# recorded, since those still happen on a hit.
export RUSTC_COMPILE_LOG="${TMP_ROOT}/compiles.log"
: > "${RUSTC_COMPILE_LOG}"

# The fake compiler sysroot needs at least one shared library (it is hashed as part of the
# program ID).
echo "fake stdlib" > "${FAKE_SYSROOT}/lib/libstd-fake.so"

# The source file.
echo 'fn answer() -> u32 { 42 }' > "${WORK_DIR}/input.rs"

# Create the fake rustc.
cat > "${FAKE_BIN}/rustc" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

crate_name=""
out_dir=""
dep_info_out=""
input=""
emit_dep_info=0
prev=""
prevprev=""
for arg in "$@"; do
  case "${prev}" in
    --crate-name) crate_name="${arg}" ;;
    --out-dir) out_dir="${arg}" ;;
    -o) dep_info_out="${arg}" ;;
  esac
  case "${arg}" in
    --emit=dep-info) emit_dep_info=1 ;;
    *.rs) input="${arg}" ;;
  esac
  prevprev="${prev}"
  prev="${arg}"
done

# Version query (used for the program ID).
if [[ "$*" == "-vV" ]]; then
  echo "rustc 1.99.0 (fake rustc for buildcache tests)"
  exit 0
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
  {
    echo "lib${crate_name}.rlib: $(realpath "${input}")"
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

# Extra rustc arguments, appended by individual test cases.
RUSTC_EXTRA_ARGS=()

# Run buildcache with the fake rustc.
#
# Note: The --diagnostic-width option is classified as IGNORED, so it is part of the direct mode
# hash but not of the canonical hash. We use unique widths to give each test case a fresh direct
# mode key (otherwise a direct hit would bypass the canonical lookup that we want to exercise).
run_buildcache() {
  local value="$1"
  local width="$2"
  local terminate="$3"
  shift 3
  # The special value @UNSET@ unsets the variable (distinct from setting it to an empty value).
  local value_env=(BUILDCACHE_TEST_VALUE="${value}")
  if [[ "${value}" == "@UNSET@" ]]; then
    value_env=(-u BUILDCACHE_TEST_VALUE)
  fi
  (
    cd "${WORK_DIR}"
    env "${value_env[@]}" BUILDCACHE_TERMINATE_ON_MISS="${terminate}" "$@" \
      "${BUILDCACHE}" "${FAKE_BIN}/rustc" \
      --crate-name test --crate-type rlib --edition 2015 \
      --emit link,metadata,dep-info --out-dir "${OUT_DIR}" \
      --diagnostic-width "${width}" \
      ${RUSTC_EXTRA_ARGS[@]+"${RUSTC_EXTRA_ARGS[@]}"} input.rs
  )
}

expect_hit() {
  run_buildcache "$@" || fail "expected a cache hit, but got a miss"
  [[ -f "${OUT_DIR}/libtest.rlib" ]] || fail "expected libtest.rlib to be restored"
}

expect_miss() {
  if run_buildcache "$@"; then
    fail "expected a cache miss, but got a hit"
  fi
  [[ ! -e "${OUT_DIR}/libtest.rlib" ]] || fail "no output files should exist after a miss"
}

clear_outputs() {
  rm -f "${OUT_DIR}"/*
}

# The number of real compilations performed so far.
compile_count() {
  wc -l < "${RUSTC_COMPILE_LOG}"
}

echo "Test: A changed env-dep value must invalidate the canonical cache entry"

# Populate the cache with value A.
run_buildcache A 101 false || fail "population run failed"
clear_outputs

# Sanity: an unchanged invocation hits.
expect_hit A 101 true
clear_outputs

# Changing only the env-dep value must miss.
expect_miss B 102 true

# Populate value B and verify that the unchanged variant hits.
run_buildcache B 102 false || fail "population run failed"
clear_outputs
expect_hit B 102 true
clear_outputs

echo "Test: Env-dep values containing '=' and ':' are preserved exactly"

# Populate with a value that contains both '=' and ':'.
run_buildcache "a=b:c" 103 false || fail "population run failed"
clear_outputs

# The exact same value hits, a different value with the same prefix misses.
expect_hit "a=b:c" 103 true
clear_outputs
expect_miss "a=b:d" 104 true

echo "Test: An unset env-dep variable is distinct from an empty one"

# Populate with the variable unset.
run_buildcache "@UNSET@" 106 false || fail "population run failed"
clear_outputs

# An unchanged (unset) invocation hits.
expect_hit "@UNSET@" 106 true
clear_outputs

# Setting it to an empty value must miss.
expect_miss "" 107 true

# Populate the empty value and verify that it hits when unchanged.
run_buildcache "" 107 false || fail "population run failed"
clear_outputs
expect_hit "" 107 true
clear_outputs

# Returning to the unset state must hit the original unset entry (the two entries coexist
# distinctly in the cache).
expect_hit "@UNSET@" 108 true

echo "Test: Only environment variables with a CARGO_ prefix are included"

# Populate with NOT_CARGO_FOO set to one value.
run_buildcache E 105 false NOT_CARGO_FOO=one || fail "population run failed"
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
  run_buildcache X 200 false || fail "population run failed"
  clear_outputs
  expect_hit X 201 true
  clear_outputs

  # shellcheck disable=SC2206
  RUSTC_EXTRA_ARGS=(${mutate})
  expect_miss X 202 true

  # The mutated variant must be cacheable in its own right.
  run_buildcache X 203 false || fail "population run failed"
  clear_outputs
  expect_hit X 204 true
  clear_outputs
  RUSTC_EXTRA_ARGS=()
}

expect_canonical_miss "A changed --cfg value must not hit" \
  '--cfg feature="a"' '--cfg feature="b"'

expect_canonical_miss "A changed --edition must not hit" \
  '--edition 2018' '--edition 2021'

expect_canonical_miss "A changed lint level must not hit" \
  '-D warnings' '-A warnings'

echo "Test: Swapped extern crate names must not hit"

# Two distinct extern artifacts. Their contents are hashed as input files, so a plain reordering is
# invisible; only the logical name each one is bound to distinguishes the two invocations.
echo 'extern x' > "${WORK_DIR}/libx.rlib"
echo 'extern y' > "${WORK_DIR}/liby.rlib"

RUSTC_EXTRA_ARGS=(--extern a=libx.rlib --extern b=liby.rlib)
run_buildcache X 210 false || fail "population run failed"
clear_outputs
expect_hit X 211 true
clear_outputs

# Swapping which artifact each name is bound to changes what the crate compiles against, while
# leaving the set of extern contents identical.
RUSTC_EXTRA_ARGS=(--extern a=liby.rlib --extern b=libx.rlib)
expect_miss X 212 true
RUSTC_EXTRA_ARGS=()

echo "Test: A changed --diagnostic-width alone must hit"

# --diagnostic-width is deliberately excluded from the canonical hash, because cargo derives it
# from the terminal width. The direct mode keys differ, so this exercises the canonical lookup.
run_buildcache X 220 false || fail "population run failed"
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
  run_buildcache X "${width}" false || fail "population run failed"
  clear_outputs

  # Establish the oracle: a served cache entry does not run the compiler.
  local before
  before="$(compile_count)"
  expect_hit X "${width}" true
  [[ "$(compile_count)" -eq "${before}" ]] || fail "a cache hit must not invoke the compiler"
  clear_outputs

  RUSTC_EXTRA_ARGS=("$@")
  before="$(compile_count)"
  run_buildcache X "${width}" false || fail "fallback run failed"
  [[ "$(compile_count)" -gt "${before}" ]] || fail "expected a fallback to the real compiler"
  clear_outputs

  # Repeating the invocation must compile again. A declined invocation is never cached, so it can
  # never hit; merely missing the cache would have populated an entry that this run would find.
  before="$(compile_count)"
  run_buildcache X "${width}" false || fail "repeated fallback run failed"
  [[ "$(compile_count)" -gt "${before}" ]] || fail "invocation was cached instead of declined"
  RUSTC_EXTRA_ARGS=()
  clear_outputs
}

expect_fallback "An unknown option must fall back to the real compiler" 230 \
  --some-future-rustc-option

# Incremental compilation emits an artifact tree that the wrapper neither enumerates nor restores.
expect_fallback "Incremental compilation must fall back to the real compiler" 240 \
  -C "incremental=${WORK_DIR}/incremental"

echo "Test: A changed native static library must not hit"

# Two search directories, each holding a different libfoo.a. Only the contents of the resolved
# library affect the result, so the wrapper has to find it and hash it.
LIB_A="${WORK_DIR}/liba"
LIB_B="${WORK_DIR}/libb"
mkdir -p "${LIB_A}" "${LIB_B}"
echo 'static library A' > "${LIB_A}/libfoo.a"
echo 'static library B' > "${LIB_B}/libfoo.a"

RUSTC_EXTRA_ARGS=(-L "native=${LIB_A}" -l static=foo)
run_buildcache X 250 false || fail "population run failed"
clear_outputs
expect_hit X 251 true
clear_outputs

# Changing the contents of the resolved library must miss. The replacement has the same length and
# the timestamp is restored, so this proves the content is hashed rather than the metadata.
STAMP="${WORK_DIR}/stamp"
touch -r "${LIB_A}/libfoo.a" "${STAMP}"
echo 'static library C' > "${LIB_A}/libfoo.a"
touch -r "${STAMP}" "${LIB_A}/libfoo.a"
expect_miss X 252 true

# Restoring the original contents must hit the original entry again.
echo 'static library A' > "${LIB_A}/libfoo.a"
expect_hit X 253 true
clear_outputs

echo "Test: The -L search order decides which static library is resolved"

# A separate library, so that neither ordering can hit an entry populated by an earlier case. The
# same -l request with the search directories in the opposite order resolves a different file, so
# the two invocations must not share a cache entry.
echo 'other library A' > "${LIB_A}/libbar.a"
echo 'other library B' > "${LIB_B}/libbar.a"

RUSTC_EXTRA_ARGS=(-L "native=${LIB_B}" -L "native=${LIB_A}" -l static=bar)
run_buildcache X 260 false || fail "population run failed"
clear_outputs
expect_hit X 261 true
clear_outputs

RUSTC_EXTRA_ARGS=(-L "native=${LIB_A}" -L "native=${LIB_B}" -l static=bar)
expect_miss X 262 true

echo "Test: A -L order that resolves the same contents shares a cache entry"

# The converse: -L is deliberately excluded from the canonical key, so two orderings that resolve
# libraries with identical contents must share an entry rather than fragment the cache.
echo 'same contents' > "${LIB_A}/libsame.a"
echo 'same contents' > "${LIB_B}/libsame.a"

RUSTC_EXTRA_ARGS=(-L "native=${LIB_A}" -L "native=${LIB_B}" -l static=same)
run_buildcache X 265 false || fail "population run failed"
clear_outputs
RUSTC_EXTRA_ARGS=(-L "native=${LIB_B}" -L "native=${LIB_A}" -l static=same)
expect_hit X 266 true
clear_outputs

echo "Test: A bare -L is equivalent to an explicit -L native="

# Populate using the explicit kind, then assert the bare form hits the same entry.
RUSTC_EXTRA_ARGS=(-L "native=${LIB_A}" -l static=foo)
run_buildcache X 270 false || fail "population run failed"
clear_outputs
RUSTC_EXTRA_ARGS=(-L "${LIB_A}" -l static=foo)
expect_hit X 271 true
clear_outputs

echo "Test: A -l static modifier does not change which library is resolved"

# The modifiers affect linking, not resolution, so the library must still be found. The invocation
# is not expected to hit the entry above, since "-l" is hashed as written.
RUSTC_EXTRA_ARGS=(-L "native=${LIB_A}" -l "static:+whole-archive=foo")
run_buildcache X 280 false || fail "population run failed"
clear_outputs
expect_hit X 281 true
clear_outputs

# An unresolvable static library must fall back rather than be cached without being hashed.
expect_fallback "An unresolvable static library must fall back to the real compiler" 290 \
  -L "native=${LIB_A}" -l static=nosuchlibrary

echo "PASS"
