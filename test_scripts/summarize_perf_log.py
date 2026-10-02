#!/usr/bin/env python3
"""Summarize a BuildCache PERF log into a Markdown table.

To enable PERF logging, configure:

    BUILDCACHE_PERF=true
    BUILDCACHE_PERF_FILE=/path/to/perf.log

Each BuildCache invocation appends one block of lines like::

    Find exectuable:                 16 us
    Find wrapper:                    31 us
    ...
    TOTAL:                           2.5 ms

to the perf log (see src/sys/perf_utils.cpp:report()).

This tool parses all blocks and prints per-metric statistics as a Markdown table.
"""

import argparse
import math
import re
import statistics
import sys
from collections import OrderedDict, defaultdict

# Order and grouping of metrics as emitted by src/sys/perf_utils.cpp (report()) and
# src/main.cpp. "indent" marks metrics that are sub-measurements nested inside another,
# larger metric (i.e. their time is *included* in the parent's time, not additional to it).
METRICS = [
    # name, parent (None if top-level), note
    ("Find exectuable", None, "Locate the real compiler executable (main.cpp)."),
    ("Find wrapper", None, "Pick a matching program wrapper (main.cpp)."),
    ("Lua - Init", None, "Initialize the Lua interpreter (lua_wrapper.cpp)."),
    ("Lua - Load script", None, "Load/compile the Lua plugin script."),
    ("Lua - Run", None, "Execute Lua wrapper callbacks."),
    ("Resolve args", None, "Expand response files (program_wrapper.cpp)."),
    ("Get capabilities", None, "Query wrapper capabilities."),
    ("Get build files", None, "Determine expected output files."),
    ("Hash extra files", None, "Hash BUILDCACHE_HASH_EXTRA_FILES contents."),
    ("Get program id", None, "Hash compiler version/identity string."),
    ("Filter arguments", None, "Hash the filtered command line + env vars."),
    (
        "Hash input files (DM)",
        None,
        "Direct-mode: hash source file paths/contents to build the direct hash.",
    ),
    (
        "Hash include files (DM)",
        "Cache lookup",
        "Direct-mode: hash implicit headers, either to validate a direct-mode hit "
        "(local_cache.cpp lookup_direct, nested in 'Cache lookup') or to populate a new "
        "direct-mode entry (cache.cpp add_direct, nested in 'Add to cache').",
    ),
    ("Preprocess", None, "Run the preprocessor to build the preprocessor-mode hash."),
    (
        "Cache lookup",
        None,
        "Look up the hash in the local cache. Accumulates both the direct-mode manifest "
        "lookup and the regular (preprocessor-mode) lookup, so it can include "
        "'Hash include files (DM)' time.",
    ),
    (
        "Retreive cached files",
        None,
        "Copy/link cached output files into place on a hit.",
    ),
    ("Run cmd (miss)", None, "Run the real compiler on a cache miss."),
    (
        "Add to cache",
        None,
        "Store the result in the cache; may include 'Hash include files (DM)' time.",
    ),
    (
        "Run cmd (fallback)",
        None,
        "Run the real compiler when caching is bypassed entirely.",
    ),
    ("Update stats", None, "Update the cache statistics counters."),
    (
        "TOTAL",
        None,
        "Whole buildcache invocation (main.cpp); the sum of (most of) the above.",
    ),
]

# Match only the known metric names (longest first, so e.g. "Cache lookup" doesn't
# shadow a longer alternative). This makes parsing robust against PERF lines being
# intermixed with BuildCache debug/info log lines (BUILDCACHE_DEBUG + BUILDCACHE_LOG_FILE
# writing to the same stream/file, possibly from several concurrent processes): we simply
# look for "<known metric name>: <value> us|ms" anywhere in the text, rather than requiring
# that an entire line consist of nothing else. This also tolerates lines that got merged or
# truncated by concurrent, non-atomic writes.
_KNOWN_NAMES = sorted((m[0] for m in METRICS), key=len, reverse=True)
METRIC_RE = re.compile(
    r"(?<![A-Za-z0-9_])(?P<name>" + "|".join(re.escape(n) for n in _KNOWN_NAMES) + r")"
    r":\s+(?P<value>[-\d.]+)\s*(?P<unit>us|ms)(?![A-Za-z])"
)


def parse_log(paths):
    """Parse one or more perf log files and return {metric_name: [value_in_us, ...]}.

    Scans each file as a whole (rather than line-by-line) and extracts every
    "<metric name>: <value> us|ms" occurrence, ignoring any interleaved debug/info log
    text before, after, or even on the same physical line.
    """
    samples = defaultdict(list)
    for path in paths:
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            content = f.read()
        for m in METRIC_RE.finditer(content):
            name = m.group("name")
            value = float(m.group("value"))
            if m.group("unit") == "ms":
                value *= 1000.0
            samples[name].append(value)
    return samples


def geometric_mean(values):
    """Geometric mean, using log1p/expm1 so that zero-valued samples (very common for
    unused metrics, e.g. Lua hooks when no script is configured) don't make the whole
    result zero or undefined."""
    if not values:
        return 0.0
    s = sum(math.log1p(v) for v in values)
    return math.expm1(s / len(values))


def fmt_us(value):
    return f"{value:,.1f}"


def build_table_rows(samples, ordered_names):
    """Build the table as a list of rows (each a list of cell strings), including the
    header row. Every row has the same number of columns, ready for fixed-width padding.
    """
    header = ["Metric", "N", "Min", "Max", "Mean", "Median", "Geomean"]
    rows = [header]
    for name in ordered_names:
        values = samples[name]
        parent = next((p for n, p, _note in METRICS if n == name), None)
        marker = " (*)" if parent else ""
        rows.append(
            [
                f"{name}{marker}",
                str(len(values)),
                fmt_us(min(values)),
                fmt_us(max(values)),
                fmt_us(sum(values) / len(values)),
                fmt_us(statistics.median(values)),
                fmt_us(geometric_mean(values)),
            ]
        )
    return rows


def print_markdown_table(rows):
    """Print rows as a Markdown table, with every column padded to the same width across
    all rows (including the header and separator), so that the raw text is also nicely
    aligned when viewed in a terminal (not just when rendered as Markdown)."""
    num_cols = len(rows[0])
    widths = [max(len(row[c]) for row in rows) for c in range(num_cols)]

    def format_row(cells):
        padded = [cells[0].ljust(widths[0])]
        padded += [cells[c].rjust(widths[c]) for c in range(1, num_cols)]
        return "| " + " | ".join(padded) + " |"

    print(format_row(rows[0]))
    separator = ["-" * widths[0]] + [
        ("-" * (widths[c] - 1)) + ":" for c in range(1, num_cols)
    ]
    print(format_row(separator))
    for row in rows[1:]:
        print(format_row(row))


def parse_args(argv):
    parser = argparse.ArgumentParser(
        prog="summarize_perf_log.py",
        description="Summarize a BuildCache PERF log (BUILDCACHE_PERF_FILE output) into a "
        "Markdown table with per-metric statistics (count, mean, min, max, "
        "geometric mean). Tolerates PERF lines intermixed with BuildCache "
        "debug/info log output.",
    )
    parser.add_argument(
        "logfile", nargs="+", help="Path to one or more PERF log files."
    )
    parser.add_argument(
        "-v",
        "--verbose",
        action="store_true",
        help="Also print explanatory text: a title, invocation count, units/legend, "
        "sample-count mismatch warnings, and notes on metric relationships. "
        "Without this flag, only the table is printed.",
    )
    return parser.parse_args(argv[1:])


def main(argv):
    args = parse_args(argv)

    samples = parse_log(args.logfile)
    if not samples:
        print("No perf metrics found in the given file(s).", file=sys.stderr)
        return 1

    known_names = [m[0] for m in METRICS]
    # Keep the canonical order, but also surface any unexpected metric names at the end.
    ordered_names = [n for n in known_names if n in samples]
    ordered_names += [n for n in samples if n not in known_names]

    if args.verbose:
        n_invocations = len(samples.get("TOTAL", []))
        print("# BuildCache PERF log summary\n")
        print(
            f"Parsed **{n_invocations}** invocation(s) from: {', '.join(args.logfile)}\n"
        )
        print(
            "All times are in microseconds (us), except where noted. "
            "Metrics marked (*) are sub-measurements already included in another metric's "
            "time (see notes below) and should not be added to the total.\n"
        )

        counts = {name: len(samples[name]) for name in ordered_names}
        if counts and len(set(counts.values())) > 1:
            print(
                "> Note: sample counts (N) differ between metrics. This is expected when "
                "the log was intermixed with debug/info messages from concurrent "
                "BuildCache processes and a line got garbled or dropped by a non-atomic "
                "write; such occurrences are simply skipped rather than counted with a "
                "wrong value.\n"
            )

    rows = build_table_rows(samples, ordered_names)
    print_markdown_table(rows)

    if args.verbose:
        notes = OrderedDict(
            (name, note) for name, _parent, note in METRICS if name in samples and note
        )
        print()
        print("## Notes on metric relationships")
        print()
        for name, note in notes.items():
            print(f"- **{name}**: {note}")

    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
