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
mkdir -p "${out_dir}"
echo "fake rlib (BUILDCACHE_TEST_VALUE=${BUILDCACHE_TEST_VALUE:-})" \
  > "${out_dir}/lib${crate_name}.rlib"
echo "fake rmeta" > "${out_dir}/lib${crate_name}.rmeta"
echo "fake dep-info" > "${out_dir}/${crate_name}.d"
EOF
chmod +x "${FAKE_BIN}/rustc"

# Run buildcache with the fake rustc.
#
# Note: The --cfg option is currently classified as IGNORED, so it is part of the direct mode hash
# but not of the canonical hash. We use unique --cfg values to give each test case a fresh direct
# mode key (otherwise a direct hit would bypass the canonical lookup that we want to exercise).
run_buildcache() {
  local value="$1"
  local cfg="$2"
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
      --cfg "${cfg}" input.rs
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

echo "Test: A changed env-dep value must invalidate the canonical cache entry"

# Populate the cache with value A.
run_buildcache A cfg_a false || fail "population run failed"
clear_outputs

# Sanity: an unchanged invocation hits.
expect_hit A cfg_a true
clear_outputs

# Changing only the env-dep value must miss.
expect_miss B cfg_b true

# Populate value B and verify that the unchanged variant hits.
run_buildcache B cfg_b false || fail "population run failed"
clear_outputs
expect_hit B cfg_b true
clear_outputs

echo "Test: Env-dep values containing '=' and ':' are preserved exactly"

# Populate with a value that contains both '=' and ':'.
run_buildcache "a=b:c" cfg_c false || fail "population run failed"
clear_outputs

# The exact same value hits, a different value with the same prefix misses.
expect_hit "a=b:c" cfg_c true
clear_outputs
expect_miss "a=b:d" cfg_d true

echo "Test: An unset env-dep variable is distinct from an empty one"

# Populate with the variable unset.
run_buildcache "@UNSET@" cfg_f false || fail "population run failed"
clear_outputs

# An unchanged (unset) invocation hits.
expect_hit "@UNSET@" cfg_f true
clear_outputs

# Setting it to an empty value must miss.
expect_miss "" cfg_g true

# Populate the empty value and verify that it hits when unchanged.
run_buildcache "" cfg_g false || fail "population run failed"
clear_outputs
expect_hit "" cfg_g true
clear_outputs

# Returning to the unset state must hit the original unset entry (the two entries coexist
# distinctly in the cache).
expect_hit "@UNSET@" cfg_h true

echo "Test: Only environment variables with a CARGO_ prefix are included"

# Populate with NOT_CARGO_FOO set to one value.
run_buildcache E cfg_e false NOT_CARGO_FOO=one || fail "population run failed"
clear_outputs

# Changing NOT_CARGO_FOO must not cause a miss (it does not begin with CARGO_).
expect_hit E cfg_e true NOT_CARGO_FOO=two

echo "PASS"
