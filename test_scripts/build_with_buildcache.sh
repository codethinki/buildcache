#!/bin/bash
# These shellcheck warnings are handled implicitly by trap_handler:
# shellcheck disable=SC2164

# Check if we're running on Windows.
function is_windows() {
    local u
    u=$(uname -s)
    if [ "${u:0:5}" == "MINGW" ]; then
        return 0
    fi
    return 1
}

function cleanup() {
    [[ -n "${CLONE_DIR}" ]] && rm -rf "${CLONE_DIR}"
    [[ -n "${BUILDCACHE_DIR}" ]] && rm -rf "${BUILDCACHE_DIR}"
    [[ -n "${LOG_DIR}" ]] && rm -rf "${LOG_DIR}"
    [[ -n "${SYMLINKS_DIR}" ]] && rm -rf "${SYMLINKS_DIR}"
}

# Treat errors with exit code 1.
function trap_handler() {
    MYSELF="$0"
    LASTLINE="$1"
    LASTERR="$2"
    echo "ERROR: ${MYSELF}: line ${LASTLINE}: exit status of last command: ${LASTERR}"

    cleanup
    exit "${LASTERR}"
}
trap 'trap_handler ${LINENO} ${$?}' ERR INT TERM

# Set up a working environment for Windows if needed.
EXESUFFIX=
if is_windows; then
    EXESUFFIX=".exe"
fi

# Determine the current (not cloned) repo root dir.
SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" &> /dev/null && pwd)
REPO_ROOT_DIR=$(realpath "${SCRIPT_DIR}/..")
echo "Repo root: ${REPO_ROOT_DIR}"

# Find the buildcache executable.
BUILD_DIR="$(pwd)"
BUILDCACHEEXE="${BUILD_DIR}/buildcache${EXESUFFIX}"
if [[ ! -x "${BUILDCACHEEXE}" ]]; then
    echo "ERROR: Not a BuildCache executable: ${BUILDCACHEEXE}"
    echo "Note: This script is expected to be run from the BuildCache build folder."
    exit 1
fi
echo "BuildCache executable: ${BUILDCACHEEXE}"

# Install BuildCache and symlinks to BuildCache for common compilers.
SYMLINKS_DIR="${BUILD_DIR}/symlinks"
echo "Install symlinks in: ${SYMLINKS_DIR}"
rm -rf "${SYMLINKS_DIR}" ; mkdir -p "${SYMLINKS_DIR}"
ln -s "${BUILDCACHEEXE}" "${SYMLINKS_DIR}/cc${EXESUFFIX}"
ln -s "${BUILDCACHEEXE}" "${SYMLINKS_DIR}/c++${EXESUFFIX}"
ln -s "${BUILDCACHEEXE}" "${SYMLINKS_DIR}/gcc${EXESUFFIX}"
ln -s "${BUILDCACHEEXE}" "${SYMLINKS_DIR}/g++${EXESUFFIX}"
ln -s "${BUILDCACHEEXE}" "${SYMLINKS_DIR}/clang${EXESUFFIX}"
ln -s "${BUILDCACHEEXE}" "${SYMLINKS_DIR}/clang++${EXESUFFIX}"
ln -s "${BUILDCACHEEXE}" "${SYMLINKS_DIR}/cl${EXESUFFIX}"
export PATH="${SYMLINKS_DIR}:${BUILD_DIR}:${PATH}"

# Configure BuildCache.
export BUILDCACHE_DIR=/tmp/.buildcache-$$
rm -rf "${BUILDCACHE_DIR}" ; mkdir -p "${BUILDCACHE_DIR}"
export BUILDCACHE_DEBUG=2
export BUILDCACHE_DIRECT_MODE=true
export LOG_DIR=/tmp/.buildcache-logs-$$
rm -rf "${LOG_DIR}" ; mkdir -p "${LOG_DIR}"

# Clone the project.
CLONE_DIR="/tmp/proj-$$"
CLONE_SRC_DIR="${CLONE_DIR}/src"
CLONE_BUILD_DIR="${CLONE_DIR}/out"
rm -rf "${CLONE_DIR}"
PROJURL=https://gitlab.com/bits-n-bites/buildcache.git
PROJVERSION=master
git clone --branch ${PROJVERSION} --depth 1 ${PROJURL} "${CLONE_DIR}"

echo "======== First build (cold cache) ========"
buildcache -C

cd "${CLONE_DIR}"
rm -rf "${CLONE_BUILD_DIR}" ; mkdir -p "${CLONE_BUILD_DIR}"
cd "${CLONE_BUILD_DIR}"
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release "${CLONE_SRC_DIR}"

time BUILDCACHE_LOG_FILE="${LOG_DIR}/test-pass-1.log" ninja
buildcache -s
echo "--- LOG (pass 1) ---"
cat "${LOG_DIR}/test-pass-1.log"

echo "======== Second build (warm cache, direct mode OFF ) ========"
cd "${CLONE_DIR}"
rm -rf "${CLONE_BUILD_DIR}" ; mkdir -p "${CLONE_BUILD_DIR}"
cd "${CLONE_BUILD_DIR}"
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release "${CLONE_SRC_DIR}"

time BUILDCACHE_LOG_FILE="${LOG_DIR}/test-pass-2.log" BUILDCACHE_DIRECT_MODE=false ninja
buildcache -s
echo "--- LOG (pass 2) ---"
cat "${LOG_DIR}/test-pass-2.log"

echo "======== Third build (warm cache, direct mode ON ) ========"
cd "${CLONE_DIR}"
rm -rf "${CLONE_BUILD_DIR}" ; mkdir -p "${CLONE_BUILD_DIR}"
cd "${CLONE_BUILD_DIR}"
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release "${CLONE_SRC_DIR}"

time BUILDCACHE_LOG_FILE="${LOG_DIR}/test-pass-3.log" ninja
buildcache -s
echo "--- LOG (pass 3) ---"
cat "${LOG_DIR}/test-pass-3.log"

# Make sure that there were no cache misses during the second pass.
EXIT_CODE=0
if grep -q "Cache miss" "${LOG_DIR}/test-pass-2.log"; then
    echo "*** FAIL: The second build pass contained cache misses."
    EXIT_CODE=1
fi

# Make sure that there were no direct mode cache misses during the third pass.
if grep -q "Direct mode cache miss" "${LOG_DIR}/test-pass-3.log"; then
    echo "*** FAIL: The third build pass contained cache misses."
    EXIT_CODE=1
fi

echo "======== Lua wrapper (echo) ========"
LUA_EXAMPLES_DIR=${REPO_ROOT_DIR}/lua-examples
ls -lsa "${LUA_EXAMPLES_DIR}"
BUILDCACHE_LOG_FILE="${LOG_DIR}/test-lua-pass-1.log" BUILDCACHE_LUA_PATH="${LUA_EXAMPLES_DIR}" buildcache echo "Hello, Lua!"
buildcache -s
echo "--- LOG (Lua pass 1) ---"
cat "${LOG_DIR}/test-lua-pass-1.log"

BUILDCACHE_LOG_FILE="${LOG_DIR}/test-lua-pass-2.log" BUILDCACHE_LUA_PATH="${LUA_EXAMPLES_DIR}" buildcache echo "Hello, Lua!"
buildcache -s
echo "--- LOG (Lua pass 2) ---"
cat "${LOG_DIR}/test-lua-pass-2.log"

if ! grep -q "Cache hit" "${LOG_DIR}/test-lua-pass-2.log"; then
    echo "*** FAIL: The second Lua pass didn't contain cache hits."
    EXIT_CODE=1
fi

# Clean up.
cleanup

if [[ "${EXIT_CODE}" == "0" ]]; then
    echo "----------------------------------------------------------"
    echo "The test passed!"
fi
exit ${EXIT_CODE}
