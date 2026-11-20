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

EXIT_CODE=0
for DEP_OPTION in -MD -MMD; do
    printf '#include "first.h"\n#include "second.h"\nint answer() { return VALUE; }\n' > input.cpp
    printf '#define VALUE 42\n' > first.h
    printf 'int other();\n' > second.h

    echo "======== Cold cache (${COMPILER}, ${DEP_OPTION}) ========"
    "${BUILDCACHEEXE}" -C
    BUILDCACHE_DIRECT_MODE=true BUILDCACHE_TERMINATE_ON_MISS=false \
        "${BUILDCACHEEXE}" "${COMPILER}" -c input.cpp -o input.o "${DEP_OPTION}" -MF input.d

    for PHONY_TARGETS in false true; do
        ARGS=(-c input.cpp -o input.o "${DEP_OPTION}" -MF input.d)
        if [[ "${PHONY_TARGETS}" == "true" ]]; then
            ARGS+=(-MP)
        fi

        for DIRECT_MODE in false true true; do
            echo "======== Warm cache (-MP=${PHONY_TARGETS}, direct mode=${DIRECT_MODE}) ========"
            rm -f input.o input.d
            BUILDCACHE_DIRECT_MODE="${DIRECT_MODE}" BUILDCACHE_TERMINATE_ON_MISS=true \
                "${BUILDCACHEEXE}" "${COMPILER}" "${ARGS[@]}"

            if [[ ! -f input.o || ! -f input.d ]]; then
                echo "*** FAIL: The cache hit did not produce the object and dependency files."
                EXIT_CODE=1
            fi

            if [[ "${PHONY_TARGETS}" == "true" ]]; then
                if grep -Fxq "${TEST_DIR}/input.cpp:" input.d; then
                    echo "*** FAIL: -MP added a dummy rule for the source file."
                    EXIT_CODE=1
                fi
                rm first.h second.h
                if ! make -f input.d -n input.o; then
                    echo "*** FAIL: The dependency file could not handle removed headers."
                    EXIT_CODE=1
                fi
                printf '#define VALUE 42\n' > first.h
                printf 'int other();\n' > second.h
            elif grep -Fxq -e "${TEST_DIR}/first.h:" -e "${TEST_DIR}/second.h:" input.d; then
                echo "*** FAIL: Dummy rules were generated without -MP."
                EXIT_CODE=1
            fi
        done
    done
done

if [[ "${EXIT_CODE}" == "0" ]]; then
    echo "----------------------------------------------------------"
    echo "The test passed!"
fi
exit ${EXIT_CODE}
