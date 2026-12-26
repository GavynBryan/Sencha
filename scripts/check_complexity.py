#!/usr/bin/env python3
"""Cyclomatic complexity ratchet over a source tree, measured by lizard.

engine/ and editor/ unless --trees names others, as a game module's checks do.

A function over the limit must be listed in the baseline, and a listed one may
not rise above its recorded count. A listed function that fell, vanished or is
now at the limit or under also fails, so the baseline holds no slack a later
change could use; 'tighten' records it. Entries are keyed by file and qualified name,
never by line, so moving a function inside its file keeps its entry. Overloads
share a key and are compared as sorted lists, largest against largest.

  check       fail on a new, risen or fallen function, or a stale entry
  tighten     lower or drop baseline entries that fell; never raises or adds
  regenerate  rewrite the baseline from the tree, for a rename or a file move

See docs/code-checks.md.
"""

import argparse
import collections
import csv
import io
import os
import shutil
import subprocess
import sys

LIMIT = 15
TREES = ("engine", "cook", "level", "editor")
SKIP = 77


def measure(lizard, root, trees):
    out = subprocess.run(
        [lizard, "-l", "cpp", "--csv", "-t", str(os.cpu_count() or 1), *trees],
        cwd=root, check=True, capture_output=True, text=True).stdout
    over = collections.defaultdict(list)
    for row in csv.reader(io.StringIO(out)):
        if len(row) < 8 or not row[1].isdigit():
            continue
        ccn, path, name = int(row[1]), row[6], row[7]
        if ccn > LIMIT:
            over[(path, name)].append(ccn)
    return {key: sorted(counts, reverse=True) for key, counts in over.items()}


def read_baseline(path):
    entries = collections.defaultdict(list)
    if not os.path.exists(path):
        return {}
    with open(path) as f:
        for line in f:
            if not line.strip() or line.startswith("#"):
                continue
            ccn, file, name = line.rstrip("\n").split("\t", 2)
            entries[(file, name)].append(int(ccn))
    return {key: sorted(counts, reverse=True) for key, counts in entries.items()}


def write_baseline(path, entries):
    with open(path, "w") as f:
        f.write(f"# Functions over cyclomatic complexity {LIMIT} on the day they were\n"
                "# recorded: ccn, file, name. Written by scripts/check_complexity.py.\n")
        for (file, name), counts in sorted(entries.items()):
            for ccn in counts:
                f.write(f"{ccn}\t{file}\t{name}\n")


def compare(current, baseline):
    worse, fell = [], []
    for key in sorted(set(current) | set(baseline)):
        now, was = current.get(key, []), baseline.get(key, [])
        for i, ccn in enumerate(now):
            if i >= len(was):
                worse.append((key, ccn, None))
            elif ccn > was[i]:
                worse.append((key, ccn, was[i]))
        for i, ccn in enumerate(was):
            if i >= len(now) or now[i] < ccn:
                fell.append((key, now[i] if i < len(now) else None, ccn))
    return worse, fell


def tightened(current, baseline):
    out = {}
    for key, was in baseline.items():
        now = current.get(key, [])
        kept = [min(a, b) for a, b in zip(now, was)]
        if kept:
            out[key] = kept
    return out


def main():
    root_default = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("mode", choices=("check", "tighten", "regenerate"))
    parser.add_argument("--root", default=root_default)
    parser.add_argument("--trees", nargs="+", default=TREES, help="directories under --root to measure")
    parser.add_argument("--lizard", default="lizard")
    parser.add_argument("--baseline")
    args = parser.parse_args()
    baseline_path = args.baseline or os.path.join(args.root, "scripts", "complexity_baseline.tsv")

    lizard = shutil.which(args.lizard)
    if not lizard:
        print(f"SKIP  lizard not found ({args.lizard}); pip install lizard to run this check")
        return SKIP

    current = measure(lizard, args.root, args.trees)
    baseline = read_baseline(baseline_path)

    if args.mode == "regenerate":
        write_baseline(baseline_path, current)
        print(f"wrote {sum(map(len, current.values()))} entries to {baseline_path}")
        return 0
    if args.mode == "tighten":
        write_baseline(baseline_path, tightened(current, baseline))
        print(f"tightened {baseline_path}")
        return 0

    worse, fell = compare(current, baseline)
    for (file, name), now, was in fell:
        print(f"STALE      {file}: {name} {was} -> {now if now is not None else f'gone or <= {LIMIT}'}"
              "; run 'check_complexity.py tighten' and commit the baseline")
    for (file, name), now, was in worse:
        if was is None:
            print(f"VIOLATION  {file}: {name} has complexity {now}, over {LIMIT} and not in the baseline")
        else:
            print(f"VIOLATION  {file}: {name} rose from {was} to {now}")
    over = sum(map(len, current.values()))
    print(f"RESULT  {over} function(s) over {LIMIT}; {len(worse)} new or risen; "
          f"{len(fell)} fell or stale (run 'tighten' to record them)")
    return 1 if worse or fell else 0


if __name__ == "__main__":
    sys.exit(main())
