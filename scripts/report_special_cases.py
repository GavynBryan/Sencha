#!/usr/bin/env python3
"""Lists, for a reviewer, places where generic code may have learned a specific case.

In what this branch changed since it left BASE (the merge base with HEAD), over engine/, cook/, level/ and editor/:

  dynamic_cast     a new dynamic_cast
  bool parameter   a function that gained a bool parameter, or a new one with one;
                   a Set... function stores a value rather than picking a behaviour
  enum switch      a switch on an enum that is also switched on somewhere else
  empty override   an override whose body is empty

With --all, every occurrence in the tree is listed instead of the diff's. It never
fails: each line is a question for the reviewer, not a verdict.
See docs/code-checks.md.
"""

import argparse
import collections
import os
import re
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from function_catalogue import (TREES, changed_lines, merge_base, norm_params, run_ctags,  # noqa: E402
                                strip_comments_and_literals)

DYNAMIC_CAST = re.compile(r"\bdynamic_cast\s*<")
SWITCH = re.compile(r"\bswitch\s*\(")
SCOPED_CASE = re.compile(r"\bcase\s+((?:\w+::)*\w+)::\w+\s*:")
SETTER = re.compile(r"Set[A-Z]")
EMPTY_OVERRIDE = re.compile(r"\boverride\b(?:\s+final)?\s*\{\s*\}")


def line_of(text, offset):
    return text.count("\n", 0, offset) + 1


def source_files(root, trees):
    out = subprocess.run(["git", "ls-files", "--cached", "--others", "--exclude-standard", "--", *trees],
                         cwd=root, check=True, capture_output=True, text=True).stdout
    return [p for p in out.splitlines() if p.endswith((".h", ".cpp")) and os.path.exists(os.path.join(root, p))]


def matching_brace(text, open_at):
    depth = 0
    for i in range(open_at, len(text)):
        depth += text[i] == "{"
        depth -= text[i] == "}"
        if depth == 0:
            return i
    return len(text)


def switches(path, text):
    for match in SWITCH.finditer(text):
        brace = text.find("{", match.end())
        if brace < 0:
            continue
        body = text[brace:matching_brace(text, brace)]
        case = SCOPED_CASE.search(body)
        if case:
            yield case.group(1).split("::")[-1], path, line_of(text, match.start()), \
                line_of(text, brace + len(body))


def declared_name(tag):
    scope = tag.get("scope", "")
    if "__anon" in scope:
        return f"{tag['path']}: {tag['name']}"
    return f"{scope}::{tag['name']}" if scope else tag["name"]


def bool_counts(tags):
    counts, first_seen = {}, {}
    for tag in sorted(tags, key=lambda t: (not t["path"].endswith(".h"), t["path"], t["line"])):
        if tag["name"].startswith("__anon"):
            continue
        key = declared_name(tag)
        counts[key] = max(counts.get(key, 0), norm_params(tag.get("signature")).count("bool"))
        first_seen.setdefault(key, f"{tag['path']}:{tag['line']}")
    return counts, first_seen


def tags_at(root, ref, paths):
    with tempfile.TemporaryDirectory() as scratch:
        present = []
        for path in paths:
            shown = subprocess.run(["git", "show", f"{ref}:{path}"], cwd=root, capture_output=True)
            if shown.returncode == 0:
                os.makedirs(os.path.dirname(os.path.join(scratch, path)), exist_ok=True)
                with open(os.path.join(scratch, path), "wb") as f:
                    f.write(shown.stdout)
                present.append(path)
        return run_ctags(scratch, present) if present else []


def main():
    root_default = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("base", nargs="?", help="ref to diff against")
    parser.add_argument("--all", action="store_true", help="list every occurrence in the tree")
    parser.add_argument("--root", default=root_default)
    parser.add_argument("--trees", nargs="+", default=TREES, help="directories under --root to read")
    args = parser.parse_args()
    if not args.all and not args.base:
        parser.error("give a base ref, or --all")

    files = source_files(args.root, args.trees)
    texts = {}
    for path in files:
        with open(os.path.join(args.root, path), errors="ignore") as f:
            texts[path] = strip_comments_and_literals(f.read())
    base = None if args.all else merge_base(args.root, args.base)
    touched = None if args.all else changed_lines(args.root, base, args.trees)

    def is_new(path, first, last=None):
        if touched is None:
            return True
        lines = touched.get(path, ())
        return any(first <= n <= (last or first) for n in lines)

    found = collections.Counter()

    print("== dynamic_cast")
    for path in files:
        for match in DYNAMIC_CAST.finditer(texts[path]):
            line = line_of(texts[path], match.start())
            if is_new(path, line):
                found["dynamic_cast"] += 1
                print(f"  {path}:{line}")

    print("== bool parameter")
    scanned = files if touched is None else [p for p in files if p in touched]
    head = [t for t in run_ctags(args.root, scanned) if t.get("kind") in ("function", "prototype")] \
        if scanned else []
    before = {} if touched is None else bool_counts(tags_at(args.root, base, scanned))[0]
    counts, first_seen = bool_counts(head)
    for key, count in sorted(counts.items(), key=lambda kv: first_seen[kv[0]]):
        if count > before.get(key, 0) and not SETTER.match(key.split("::")[-1].split(": ")[-1]):
            found["bool parameter"] += 1
            print(f"  {first_seen[key]} {key.split(': ')[-1]} has {count} bool parameter(s)")

    print("== enum switched on in more than one place")
    by_enum = collections.defaultdict(list)
    for path in files:
        for enum, where, first, last in switches(path, texts[path]):
            by_enum[enum].append((where, first, last))
    for enum, sites in sorted(by_enum.items()):
        if len(sites) > 1 and any(is_new(where, first, last) for where, first, last in sites):
            found["enum switch"] += 1
            print(f"  {enum}: {len(sites)} switches")
            for where, first, _ in sites:
                print(f"     {where}:{first}")

    print("== empty override")
    for path in files:
        for match in EMPTY_OVERRIDE.finditer(texts[path]):
            line = line_of(texts[path], match.start())
            if is_new(path, line):
                found["empty override"] += 1
                print(f"  {path}:{line}")

    summary = ", ".join(f"{found[k]} {k}" for k in ("dynamic_cast", "bool parameter", "enum switch",
                                                     "empty override"))
    print(f"RESULT  {summary} (report only)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
