#!/usr/bin/env python3

import argparse
import difflib
import subprocess
import sys
from multiprocessing.pool import ThreadPool
from pathlib import Path

_SCRIPT_DIR = Path(__file__).resolve().parent
_CXX_SRC_ROOT = _SCRIPT_DIR.parent / "src"
_LUA_SRC_ROOT = _SCRIPT_DIR.parent / "lua-examples"

_EXCLUDE_DIRS = ["third_party"]


def collect_sources(file_ext, src_dir):
    # Find all files in the src folder.
    files = []
    files.extend(src_dir.glob(f"*{file_ext}"))

    # Find all files in non-excluded sub-folders.
    dirs = src_dir.glob("*")
    dirs = [d for d in dirs if d.is_dir() and d.name not in _EXCLUDE_DIRS]
    for dir in dirs:
        files.extend(dir.glob(f"**/*{file_ext}"))

    return files


def clang_tidy(src, build_path, fix):
    file_name = src.relative_to(_CXX_SRC_ROOT)
    print(f"clang-tidy: {file_name}")
    args = ["clang-tidy", "-p", build_path]
    if fix:
        args.append("--fix")
    args.append(src)
    proc = subprocess.run(
        args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf-8"
    )
    return proc.stdout


def read_file(file_name):
    with open(file_name, encoding="utf8") as f:
        return f.readlines()


def files_equal(a, b):
    if len(a) != len(b):
        return False
    for i in range(0, len(a)):
        if a[i] != b[i]:
            return False
    return True


def clang_format(src, fix):
    file_name = src.relative_to(_CXX_SRC_ROOT)
    print(f"clang-format: {file_name}")
    args = ["clang-format", "-Werror"]
    if fix:
        args.append("-i")
    else:
        args.append("--dry-run")
    args.append(src)
    before = read_file(src)
    proc = subprocess.run(
        args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf-8"
    )
    after = read_file(src)
    result = proc.stderr
    if not files_equal(after, before):
        if result:
            result += "\n"
        result += f"{src}: warning: code was clang-formatted:\n"
        result += "".join(
            difflib.context_diff(
                before, after, fromfile=str(file_name), tofile=str(file_name), n=0
            )
        )
    return result


def luacheck(src):
    file_name = src.relative_to(_LUA_SRC_ROOT)
    print(f"luacheck: {file_name}")
    args = ["luacheck"]
    args.append(src)
    proc = subprocess.run(
        args,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        encoding="utf-8",
        cwd=_LUA_SRC_ROOT,
    )
    result = proc.stdout if proc.returncode != 0 else ""
    return result


def run_clang_tidy(build_path, fix):
    sources = collect_sources(".cpp", _CXX_SRC_ROOT)

    # Run jobs in a thread pool.
    pool = ThreadPool()
    results = []
    for src in sources:
        results.append(
            pool.apply_async(
                clang_tidy,
                [
                    src,
                    build_path,
                    fix,
                ],
            )
        )

    # Wait for all workers to finish.
    pool.close()
    pool.join()

    return [r.get() for r in results if r.get()]


def run_clang_format(fix):
    sources = collect_sources(".cpp", _CXX_SRC_ROOT)
    sources.extend(collect_sources(".hpp", _CXX_SRC_ROOT))

    # Run jobs in a thread pool.
    pool = ThreadPool()
    results = []
    for src in sources:
        results.append(
            pool.apply_async(
                clang_format,
                [
                    src,
                    fix,
                ],
            )
        )

    # Wait for all workers to finish.
    pool.close()
    pool.join()

    return [r.get() for r in results if r.get()]


def run_luacheck():
    sources = collect_sources(".lua", _LUA_SRC_ROOT)

    # Run jobs in a thread pool.
    pool = ThreadPool()
    results = []
    for src in sources:
        results.append(
            pool.apply_async(
                luacheck,
                [
                    src,
                ],
            )
        )

    # Wait for all workers to finish.
    pool.close()
    pool.join()

    return [r.get() for r in results if r.get()]


def run_linters(build_path, fix):
    errors = []
    errors.extend(run_clang_tidy(build_path, fix))
    errors.extend(run_clang_format(fix))
    errors.extend(run_luacheck())

    all_ok = True
    if errors:
        all_ok = False
        print("\n***ERROR: Some checks failed 😣")
        for err in errors:
            print(err)
    else:
        print("\nAll checks passed! 👍")

    return all_ok


def main():
    parser = argparse.ArgumentParser(description="Run linter checks.")
    parser.add_argument("-p", "--build-path", required=True, help="build path")
    parser.add_argument("--fix", action="store_true", help="try to fix problems")
    args = parser.parse_args()

    if not run_linters(args.build_path, args.fix):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
