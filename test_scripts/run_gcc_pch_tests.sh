#!/bin/bash

# Note: This script is expected to be run from the build folder.

function cleanup() {
    rm -rf "${TEST_DIR}"
}

function trap_handler() {
    echo "ERROR: $0: line $1: exit status of last command: $2"
    exit "$2"
}

BUILD_DIR="$(pwd)"
BUILDCACHEEXE="${BUILD_DIR}/buildcache"
if [[ ! -x "${BUILDCACHEEXE}" ]]; then
    echo "ERROR: Not a BuildCache executable: ${BUILDCACHEEXE}"
    echo "Note: This script is expected to be run from the BuildCache build folder."
    exit 1
fi

COMPILER="${CXX:-g++}"
TEST_DIR=$(mktemp -d) || exit 1
export BUILDCACHE_DIR="${TEST_DIR}/cache"
trap cleanup EXIT
trap 'trap_handler ${LINENO} $?' ERR
cd "${TEST_DIR}"

# These are the same kinds of commands that CMake uses for target_precompile_headers.
printf '#include "header.h"\n' > pch.h
: > pch.h.cxx
printf 'int main() { return VALUE * 10 + body(); }\n' > main.cpp
if "${COMPILER}" --version | grep -q clang; then
    PCH_ARGS=(-Xclang -emit-pch -Xclang -include -Xclang "${TEST_DIR}/pch.h" -x c++-header
              -Xclang -fno-pch-timestamp -o pch.h.pch -c pch.h.cxx)
    MAIN_ARGS=(-Xclang -include-pch -Xclang "${TEST_DIR}/pch.h.pch"
               -Xclang -include -Xclang "${TEST_DIR}/pch.h"
               -Xclang -fno-pch-timestamp -o main.o -c main.cpp)
else
    PCH_ARGS=(-x c++-header -include "${TEST_DIR}/pch.h" -o pch.h.gch -c pch.h.cxx)
    MAIN_ARGS=(-Winvalid-pch -include "${TEST_DIR}/pch.h" -o main.o -c main.cpp)
fi

EXIT_CODE=0

# Arguments: The value of the macro, the return value of the function, extra text.
function test_header() {
    printf '#pragma once\n%b#define VALUE %s\ninline int body() { return %s; }\n' \
        "$3" "$1" "$2" > header.h
    rm -f pch.h.gch pch.h.pch main.o main pch.d main.d

    "${BUILDCACHEEXE}" "${COMPILER}" "${PCH_ARGS[@]}" -MD -MT pch -MF pch.d
    "${BUILDCACHEEXE}" "${COMPILER}" "${MAIN_ARGS[@]}" -MD -MT main.o -MF main.d
    "${COMPILER}" main.o -o main

    local RESULT=0
    ./main || RESULT=$?
    if [[ "${RESULT}" != "$(($1 * 10 + $2))" ]]; then
        echo "*** FAIL: Expected $(($1 * 10 + $2)), but got ${RESULT}."
        EXIT_CODE=1
    fi
    if ! grep -q "header\.h" pch.d; then
        echo "*** FAIL: The dependency file of the precompiled header does not list header.h."
        EXIT_CODE=1
    fi
}

for DIRECT_MODE in false true; do
    export BUILDCACHE_DIRECT_MODE="${DIRECT_MODE}"
    "${BUILDCACHEEXE}" -C
    echo "======== Cold cache (${COMPILER}, direct mode=${DIRECT_MODE}) ========"
    test_header 1 1 ""
    echo "======== Changed macro ========"
    test_header 2 1 ""
    echo "======== Changed function body ========"
    test_header 2 3 ""
    echo "======== Added comment ========"
    test_header 2 3 "// A comment.\n"
    echo "======== Added empty lines ========"
    test_header 2 3 "\n\n"
    echo "======== Warm cache ========"
    BUILDCACHE_TERMINATE_ON_MISS=true test_header 1 1 ""
done

if [[ "${EXIT_CODE}" == "0" ]]; then
    echo "----------------------------------------------------------"
    echo "The test passed!"
fi
exit "${EXIT_CODE}"
