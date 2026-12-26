#!/usr/bin/env python3
"""Lists functions that may be one mechanism written twice, in engine/ and editor/
unless --trees names others.

Every function definition is catalogued from universal-ctags output and the
source text, with no build: its file, normalised signature, return type, body
shape and the set of functions it calls. Functions are then grouped three ways:

  shape      identical body shape, names replaced, in more than one file; in
             change mode also a near shape (shared 4-token runs) and same return
  signature  same normalised parameter types and return type
  calls      call sets alike, with rare callees weighted up (inverse frequency)

Modes:
  list             every function, one JSON object per line
  query SIG        functions with signature SIG, e.g. 'bool (const Aabb3d&, const Aabb3d&)'
  change BASE      only groups holding a function this branch added or edited since
                   it left BASE (the merge base with HEAD), with both bodies
  groups           every group of every kind

It never fails a build: each listing is for a reviewer to judge. A pair judged
intentionally alike goes in scripts/function_catalogue_accepted.tsv with a reason.
See docs/code-checks.md.
"""

import argparse
import collections
import json
import math
import os
import re
import subprocess
import sys

TREES = ("engine", "cook", "level", "editor")
MIN_SHAPE_TOKENS = 25
NEAR_SHAPE = 0.6
NEAR_SHAPE_LENGTH_RATIO = 0.7
SHAPE_GRAM = 4
CALL_SIMILARITY = 0.5
MIN_SHARED_CALLS = 3
RARE_CALLEE_LIMIT = 60

KEYWORDS = set("""
alignas alignof and asm auto bool break case catch char char8_t char16_t char32_t class co_await
co_return co_yield concept const const_cast consteval constexpr constinit continue decltype default
delete do double dynamic_cast else enum explicit export extern false float for friend goto if inline
int long mutable namespace new noexcept not nullptr operator or private protected public register
reinterpret_cast requires return short signed sizeof static static_assert static_cast struct switch
template this throw true try typedef typeid typename union unsigned using virtual void volatile
wchar_t while
""".split())
BUILTIN_TYPES = {"bool", "char", "short", "int", "long", "float", "double", "void", "auto",
                 "signed", "unsigned", "wchar_t", "char8_t", "char16_t", "char32_t"}
INTEGER_ALIASES = {
    "size_t": "u64", "uint64_t": "u64", "uintptr_t": "u64", "unsignedlong": "u64",
    "unsignedlonglong": "u64", "uint32_t": "u32", "unsigned": "u32", "unsignedint": "u32",
    "int64_t": "i64", "ptrdiff_t": "i64", "long": "i64", "longlong": "i64",
    "int32_t": "i32", "int": "i32",
}
TYPE_NOISE = re.compile(r"\[\[.*?\]\]|\b(const|volatile|constexpr|static|inline|typename|struct|class|"
                        r"enum|explicit|virtual|friend|extern|noexcept)\b|&")
COMMENTS_AND_LITERALS = re.compile(
    r"//[^\n]*|/\*.*?\*/|R\"(?P<d>[^(\s]*)\(.*?\)(?P=d)\"|\"(?:\\.|[^\"\\\n])*\"|'(?:\\.|[^'\\\n])*'",
    re.S)
TOKEN = re.compile(r"[A-Za-z_]\w*|\d[\w.']*|::|->|[^\s\w]")
CALL = re.compile(r"\b([A-Za-z_]\w*)\s*(?:<[^<>;(){}]*>)?\s*\(")


def strip_comments_and_literals(text):
    def blank(match):
        kept = "\n" * match.group(0).count("\n")
        return kept if match.group(0).startswith(("/", "R")) else '""' + kept
    return COMMENTS_AND_LITERALS.sub(blank, text)


def closes_angle(text, start):
    nested = 0
    for c in text[start:]:
        if c in "([{":
            nested += 1
        elif c in ")]}":
            if nested == 0:
                return False
            nested -= 1
        elif c == ">" and nested == 0:
            return True
    return False


def split_top_level(text, separator=","):
    # After a parameter's own '=', '<' opens a template only when it hugs the name
    # and a '>' follows in the same brackets (`Foo<int, 2>`), so a comparison in a
    # default argument (`a < c`, `(a<c)`) cannot swallow the parameters after it.
    parts, depth, angles, current, in_default = [], 0, 0, "", False
    for i, c in enumerate(text):
        before, after = text[i - 1] if i else " ", text[i + 1] if i + 1 < len(text) else " "
        if in_default and c == "<":
            if (before.isalnum() or before == "_") and closes_angle(text, i + 1):
                depth, angles = depth + 1, angles + 1
        elif in_default and c == ">":
            if angles:
                depth, angles = depth - 1, angles - 1
        elif c in "<([{":
            depth += 1
        elif c in ">)]}":
            depth -= 1
        elif c == "=" and depth == 0 and separator == "," and before not in "=<>!" and after != "=":
            in_default = True
        if c == separator and depth == 0:
            parts.append(current)
            current, in_default, angles = "", False, 0
        else:
            current += c
    if current.strip():
        parts.append(current)
    return parts


def norm_type(text):
    text = re.sub(r"\s+", "", TYPE_NOISE.sub(" ", text or ""))
    text = re.sub(r"\b\w+::", "", text)
    return INTEGER_ALIASES.get(text, text)


def norm_param(param):
    param = split_top_level(param, "=")[0] if "=" in param else param
    # An array parameter is a pointer, whatever its extent or name.
    param, arrays = re.subn(r"(\s*\[[^\]]*\])+\s*$", "", param)
    tokens = TOKEN.findall(TYPE_NOISE.sub(" ", param))
    if len(tokens) > 1 and re.fullmatch(r"[A-Za-z_]\w*", tokens[-1]) \
            and tokens[-1] not in BUILTIN_TYPES and tokens[-2] != "::":
        tokens = tokens[:-1]
    return norm_type(" ".join(tokens)) + "*" * bool(arrays)


def norm_params(signature):
    signature = (signature or "").strip()
    inner = signature[signature.find("(") + 1:signature.rfind(")")] if "(" in signature else ""
    params = [norm_param(p) for p in split_top_level(inner)]
    return [p for p in params if p and p != "void"]


class Function:
    def __init__(self, tag, receiver, virtual):
        self.path = tag["path"]
        self.line = tag["line"]
        self.end = tag.get("end", tag["line"])
        self.name = tag["name"]
        scope = tag.get("scope", "")
        visible = "::".join(p for p in scope.split("::") if not p.startswith("__anon"))
        self.qualified = f"{visible}::{self.name}" if visible else self.name
        self.member_of = receiver
        self.virtual = virtual
        params = norm_params(tag.get("signature"))
        if receiver:
            params.append(receiver)
        self.params = tuple(sorted(params))
        self.returns = norm_type(re.sub(r"^typename:", "", tag.get("typeref", "")))
        self.body = ""
        self.shape = ()
        self.calls = frozenset()
        self.grams = None

    @property
    def key(self):
        return f"{self.path}\t{self.qualified}"

    @property
    def signature(self):
        return f"{self.returns or '?'} ({', '.join(self.params)})"

    def where(self):
        return f"{self.path}:{self.line} {self.qualified}"


def run_ctags(root, paths):
    out = subprocess.run(
        ["ctags", "-R", "--languages=C++", "--map-C++=+.h", "--kinds-C++=fp",
         "--fields=+neStZK", "--output-format=json", "-f", "-", *paths],
        cwd=root, check=True, capture_output=True, text=True).stdout
    return [t for t in map(json.loads, out.splitlines()) if t.get("_type") == "tag"]


def receiver_of(tag, static_members):
    if tag.get("scopeKind") not in ("class", "struct") or tag["name"].startswith("operator ()"):
        return None
    scope = tag["scope"]
    if (scope, tag["name"]) in static_members:
        return None
    return scope.split("::")[-1]


def body_of(lines, function):
    text = strip_comments_and_literals("\n".join(lines[function.line - 1:function.end]))
    at = text.find(function.name)
    open_paren = text.find("(", at if at >= 0 else 0)
    depth, i = 0, open_paren
    while 0 <= i < len(text):
        depth += text[i] == "("
        depth -= text[i] == ")"
        if depth == 0:
            break
        i += 1
    brace = text.find("{", max(i, 0))
    return text[brace:] if brace >= 0 else ""


def catalogue(root, paths):
    tags = run_ctags(root, paths)
    def declared(word):
        return {(t.get("scope"), t["name"]) for t in tags
                if t.get("scope") and re.search(rf"\b{word}\b", t.get("pattern", ""))}
    static_members = declared("static")
    virtual_members = declared("virtual") | declared("override")
    sources, functions = {}, []
    for tag in tags:
        if tag.get("kind") != "function":
            continue
        name = tag["name"]
        scope_last = tag.get("scope", "").split("::")[-1]
        if name == scope_last or name.startswith(("~", "__anon")):
            continue
        function = Function(tag, receiver_of(tag, static_members),
                            (tag.get("scope"), name) in virtual_members)
        if function.path not in sources:
            with open(os.path.join(root, function.path), errors="ignore") as f:
                sources[function.path] = f.read().split("\n")
        function.body = body_of(sources[function.path], function)
        tokens = TOKEN.findall(function.body)
        function.shape = tuple("$" if re.match(r"[A-Za-z_]", t) and t not in KEYWORDS else t
                               for t in tokens)
        function.calls = frozenset(c for c in CALL.findall(function.body) if c not in KEYWORDS)
        functions.append(function)
    return functions, sources


def read_accepted(path):
    accepted = set()
    if os.path.exists(path):
        with open(path) as f:
            for line in f:
                if not line.strip() or line.startswith("#"):
                    continue
                file_a, name_a, file_b, name_b = line.rstrip("\n").split("\t")[:4]
                accepted.add(frozenset((f"{file_a}\t{name_a}", f"{file_b}\t{name_b}")))
    return accepted


def is_operator(f):
    return f.name.startswith("operator") and f.name != "operator ()"


class Grouper:
    def __init__(self, functions, accepted):
        self.functions = functions
        self.accepted = accepted
        self.by_shape = collections.defaultdict(list)
        self.by_signature = collections.defaultdict(list)
        for f in functions:
            if len(f.shape) >= MIN_SHAPE_TOKENS:
                self.by_shape[f.shape].append(f)
            self.by_signature[(f.returns, f.params)].append(f)
        self.callers = collections.Counter(c for f in functions for c in f.calls)
        self.callees = collections.defaultdict(list)
        for i, f in enumerate(functions):
            for c in f.calls:
                if 2 <= self.callers[c] <= RARE_CALLEE_LIMIT:
                    self.callees[c].append(i)

    def alike(self, a, b):
        if a is b or frozenset((a.key, b.key)) in self.accepted:
            return False
        # Overrides of one virtual are meant to match.
        return not (a.name == b.name and (a.virtual or b.virtual))

    def weight(self, callee):
        return math.log(len(self.functions) / self.callers[callee])

    def call_similarity(self, a, b):
        union = sum(map(self.weight, a.calls | b.calls))
        return sum(map(self.weight, a.calls & b.calls)) / union if union else 0.0

    def shape_group(self, f):
        group = [g for g in self.by_shape.get(f.shape, []) if g is f or self.alike(f, g)]
        return group if len({g.path for g in group}) > 1 else []

    def near_shapes(self, f):
        if len(f.shape) < MIN_SHAPE_TOKENS:
            return []
        grams = self.shape_grams(f)
        partners = []
        for g in self.functions:
            if g.returns != f.returns or g.shape == f.shape or g.path == f.path \
                    or len(g.shape) < MIN_SHAPE_TOKENS \
                    or not NEAR_SHAPE_LENGTH_RATIO <= len(g.shape) / len(f.shape) <= 1 / NEAR_SHAPE_LENGTH_RATIO \
                    or not self.alike(f, g):
                continue
            other = self.shape_grams(g)
            similarity = len(grams & other) / len(grams | other)
            if similarity >= NEAR_SHAPE:
                partners.append((similarity, g))
        return sorted(partners, key=lambda p: (-p[0], p[1].path, p[1].line))

    def shape_grams(self, f):
        if f.grams is None:
            f.grams = frozenset(tuple(f.shape[i:i + SHAPE_GRAM]) for i in range(len(f.shape) - SHAPE_GRAM + 1))
        return f.grams

    def same_question(self, a, b):
        # One type's operations share its receiver, so their signatures often match.
        return self.alike(a, b) and not (a.member_of and a.member_of == b.member_of)

    def signature_group(self, f):
        if not f.params or f.returns in ("", "void") or is_operator(f):
            return []
        group = [g for g in self.by_signature[(f.returns, f.params)]
                 if g is f or (self.same_question(f, g) and not is_operator(g))]
        return group if len(group) > 1 else []

    def call_partners(self, f):
        shared = collections.Counter()
        for c in f.calls:
            for j in self.callees.get(c, []):
                if self.functions[j] is not f:
                    shared[j] += 1
        partners = []
        for j, count in shared.items():
            g = self.functions[j]
            if count >= MIN_SHARED_CALLS and self.alike(f, g):
                similarity = self.call_similarity(f, g)
                if similarity >= CALL_SIMILARITY:
                    partners.append((similarity, g))
        return sorted(partners, key=lambda p: (-p[0], p[1].path, p[1].line))

    @staticmethod
    def with_partner(group, pair):
        return [g for g in group if any(pair(g, h) for h in group if h is not g)]

    def all_shape_groups(self):
        for group in self.by_shape.values():
            kept = self.with_partner(group, self.alike)
            if len({g.path for g in kept}) > 1:
                yield kept

    def all_signature_groups(self, min_params=2):
        for (returns, params), group in self.by_signature.items():
            if len(params) < min_params or returns in ("", "void"):
                continue
            kept = self.with_partner([g for g in group if not is_operator(g)], self.same_question)
            if len(kept) > 1 and len({(g.path, g.name) for g in kept}) > 1:
                yield kept

    def all_call_pairs(self):
        shared = collections.Counter()
        for indices in self.callees.values():
            for x in range(len(indices)):
                for y in range(x + 1, len(indices)):
                    shared[(indices[x], indices[y])] += 1
        for (x, y), count in shared.items():
            a, b = self.functions[x], self.functions[y]
            if count >= MIN_SHARED_CALLS and a.path != b.path and self.alike(a, b):
                similarity = self.call_similarity(a, b)
                if similarity >= CALL_SIMILARITY:
                    yield similarity, a, b


def git_diff(root, *args):
    # Prefixes are forced because diff.noprefix and diff.mnemonicPrefix change them.
    return subprocess.run(["git", "diff", "--no-color", "--no-ext-diff", "--src-prefix=a/",
                           "--dst-prefix=b/", *args],
                          cwd=root, check=True, capture_output=True, text=True).stdout


def merge_base(root, base):
    found = subprocess.run(["git", "merge-base", base, "HEAD"], cwd=root, capture_output=True, text=True)
    if found.returncode != 0:
        sys.exit(f"no merge base between {base} and HEAD: {found.stderr.strip()}")
    return found.stdout.strip()


def changed_lines(root, base, paths):
    diff = git_diff(root, "-U0", base, "--", *paths)
    touched, path, headers = collections.defaultdict(set), None, 0
    for line in diff.splitlines():
        if line.startswith("+++ "):
            headers += 1
            if line.startswith("+++ b/"):
                path = line[6:]
            elif line == "+++ /dev/null":
                path = None
            else:
                sys.exit(f"cannot parse the diff header '{line}'")
        elif line.startswith("@@") and path:
            start, _, count = re.match(r"@@ -\S+ \+(\d+)(,(\d+))?", line).groups()
            start, count = int(start), int(count) if count is not None else 1
            touched[path].update(range(start, start + count) if count else (start,))
    if re.search(r"^@@", diff, re.M) and not headers:
        sys.exit("git reports changes against " + base + " but no file paths could be read from the diff")
    untracked = subprocess.run(["git", "ls-files", "--others", "--exclude-standard", "--", *paths],
                               cwd=root, check=True, capture_output=True, text=True).stdout
    for path in untracked.splitlines():
        touched[path].update(range(1, sum(1 for _ in open(os.path.join(root, path), errors="ignore")) + 1))
    return touched


def changed_functions(functions, touched):
    return [f for f in functions if touched.get(f.path) and
            any(f.line <= n <= f.end for n in touched[f.path])]


def print_body(f, sources, limit):
    lines = sources[f.path][f.line - 1:f.end]
    print(f"    --- {f.where()}")
    for n, text in enumerate(lines[:limit], start=f.line):
        print(f"    {n:5} | {text}")
    if len(lines) > limit:
        print(f"          ... {len(lines) - limit} more line(s)")


def report_change(grouper, sources, changed, body_lines, show_limit):
    listed = 0
    for f in changed:
        found = []
        shape = grouper.shape_group(f)
        if shape:
            found.append(("same body shape", [g for g in shape if g is not f]))
        near = grouper.near_shapes(f)
        if near:
            found.append(("near body shape", [g for _, g in near]))
        signature = grouper.signature_group(f)
        if signature:
            others = sorted((g for g in signature if g is not f),
                            key=lambda g: -grouper.call_similarity(f, g))
            found.append((f"same signature {f.signature}", others))
        partners = grouper.call_partners(f)
        if partners:
            found.append(("similar calls", [g for _, g in partners]))
        for kind, others in found:
            listed += 1
            print(f"== {kind}: {f.where()}")
            for g in others[:show_limit]:
                print(f"     {g.where()}  (calls {grouper.call_similarity(f, g):.2f})")
            if len(others) > show_limit:
                print(f"     ... and {len(others) - show_limit} more")
            if body_lines:
                print_body(f, sources, body_lines)
                for g in others[:min(show_limit, 3)]:
                    print_body(g, sources, body_lines)
            print()
    print(f"RESULT  {len(changed)} changed function(s); {listed} group(s) listed (report only)")


def report_groups(grouper, show_limit):
    shape = sorted(grouper.all_shape_groups(), key=lambda g: (-len(g), g[0].path))
    signature = sorted(grouper.all_signature_groups(), key=lambda g: (-len(g), g[0].path))
    calls = sorted(grouper.all_call_pairs(), key=lambda p: (-p[0], p[1].path))
    for title, groups in (("same body shape", shape), ("same signature", signature)):
        print(f"== {title}: {len(groups)} group(s)")
        for group in groups:
            print(f"  {group[0].signature if title == 'same signature' else f'{len(group)} functions'}")
            for g in group[:show_limit]:
                print(f"     {g.where()}")
            if len(group) > show_limit:
                print(f"     ... and {len(group) - show_limit} more")
    print(f"== similar calls: {len(calls)} pair(s)")
    for similarity, a, b in calls:
        print(f"  {similarity:.2f}  {a.where()}  |  {b.where()}")
    print(f"RESULT  {len(shape)} shape group(s), {len(signature)} signature group(s) of 2 or more "
          f"parameters, {len(calls)} call-similar pair(s) (report only)")


def parse_query(text):
    open_paren = text.find("(")
    if open_paren < 0:
        sys.exit("query: expected 'RETURN (PARAM, ...)'")
    return norm_type(text[:open_paren]), tuple(sorted(norm_params(text[open_paren:])))


def main():
    root_default = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("mode", choices=("list", "query", "change", "groups"))
    parser.add_argument("argument", nargs="?", help="signature for query, base ref for change")
    parser.add_argument("--root", default=root_default)
    parser.add_argument("--trees", nargs="+", default=TREES, help="directories under --root to read")
    parser.add_argument("--accepted")
    parser.add_argument("--body-lines", type=int, default=30, help="0 hides bodies")
    parser.add_argument("--show", type=int, default=8, help="partners listed per group")
    args = parser.parse_args()
    accepted_path = args.accepted or os.path.join(args.root, "scripts",
                                                  "function_catalogue_accepted.tsv")

    functions, sources = catalogue(args.root, args.trees)
    if args.mode == "list":
        for f in functions:
            print(json.dumps({"file": f.path, "line": f.line, "name": f.qualified, "returns": f.returns,
                              "params": f.params, "shape": " ".join(f.shape), "calls": sorted(f.calls)}))
        return 0
    grouper = Grouper(functions, read_accepted(accepted_path))

    if args.mode == "query":
        if not args.argument:
            sys.exit("query needs a signature")
        returns, params = parse_query(args.argument)
        matches = grouper.by_signature.get((returns, params), [])
        print(f"== {returns} ({', '.join(params)}): {len(matches)} function(s)")
        for f in sorted(matches, key=lambda f: (f.path, f.line)):
            print(f"     {f.where()}")
    elif args.mode == "change":
        if not args.argument:
            sys.exit("change needs a base ref")
        changed = changed_functions(functions, changed_lines(args.root, merge_base(args.root, args.argument), args.trees))
        report_change(grouper, sources, changed, args.body_lines, args.show)
    else:
        report_groups(grouper, args.show)
    return 0


if __name__ == "__main__":
    sys.exit(main())
