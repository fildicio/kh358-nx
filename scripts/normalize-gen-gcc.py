#!/usr/bin/env python3
"""Normalize prepare.py's generated tree for the GCC family (the Switch build).

MSVC lets a cast stand on the left of an assignment (C4213); the C standard -- and GCC, as an
error -- does not. The rewrite that emits the game's C keeps two such shapes, and this rewrites
them into the same thing written for GCC:

  (((khdays_ref)(VAR))) += sizeof(T)      ->  ({ VAR += sizeof(T); (khdays_ref)VAR; })

(prepare.py's non-MSVC preprocessor path already drops `extern` declarations that a later
`static` definition shadows, which is the other MSVC-only rule the sources rely on.)
"""
import argparse
import os
import re

# `(((khdays_ref)(var))) +=/-= sizeof(<a type the game's C names>)`, as emit.py writes it
CAST_ASSIGN = re.compile(
    r"\(\(\(khdays_ref\)\(([A-Za-z_]\w*)\)\)\)\s*([+-])=\s*"
    r"sizeof\((struct\s+[A-Za-z_]\w*|unsigned\s+char|unsigned\s+short|unsigned\s+int|char|short|int|long|u8|u16|u32)\)"
)


def normalize(text: str) -> tuple[str, int]:
    out = []
    at = 0
    count = 0
    for match in CAST_ASSIGN.finditer(text):
        name, op, type_name = match[1], match[2], match[3]
        out.append(text[at:match.start()])
        out.append("({ " + name + " " + op + "= sizeof(" + type_name + "); (khdays_ref)" + name + "; })")
        at = match.end()
        count += 1
    out.append(text[at:])
    return "".join(out), count


# The record sections: MSVC groups the $a / $m / $z pieces alphabetically and the PC's walkers go
# from the first marker to the last; GNU ld has no such grouping, so the records all go into one
# name and the walkers use the linker's own __start_/__stop_ bounds (the markers themselves are
# zero records, which every walk skips).
def normalize_sections(text: str) -> tuple[str, int]:
    count = 0
    for old, new in ((".khdi$m", "khdi"), (".khfr$m", "khfr"), (".khrt$m", "khrt")):
        count += text.count(old)
        text = text.replace(old, new)
        text = text.replace('#pragma section("' + new + '", read, write)', "")
        text = text.replace('#pragma section("' + new + '", read)', "")
    return text, count


# MSVC takes two declarations whose types differ only in the int's signedness (C2369 is a
# warning there); the C standard does not. The rewrite's own hooks declare one function both
# ways, so the later declaration is made to match the first the file declares.
INT_PROTOTYPE = re.compile(
    r"^([ \t]*(?:extern[ \t]+)?)(unsigned[ \t]+int|int|unsigned)([ \t]+)([A-Za-z_]\w*)\s*\(", re.M)


def normalize_int_signatures(text: str) -> tuple[str, int]:
    first: dict[str, str] = {}
    changes: list[tuple[int, str, int]] = []
    for match in INT_PROTOTYPE.finditer(text):
        name = match[4]
        kind = "int" if match[2] == "int" else "unsigned int"
        known = first.get(name)
        if known is None:
            first[name] = kind
        elif known != kind:
            changes.append((match.start(), match[1] + known + match[3] + name + "(", match.end()))
    if not changes:
        return text, 0
    out = []
    at = 0
    for start, replacement, end in changes:
        out.append(text[at:start])
        out.append(replacement)
        at = end
    out.append(text[at:])
    return "".join(out), len(changes)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("gen", help="KHDAYS_GEN's rewritten/ directory")
    args = parser.parse_args()
    files = changed = sites = 0
    for root, _dirs, names in os.walk(args.gen):
        for n in names:
            if not n.endswith(".c"):
                continue
            path = os.path.join(root, n)
            files += 1
            with open(path, encoding="utf-8", errors="replace") as f:
                text = f.read()
            new, count = normalize(text)
            new, sections = normalize_sections(new)
            count += sections
            if count:
                new, more = normalize_int_signatures(new)
                count += more
            else:
                new, count = normalize_int_signatures(text)
            if count and new != text:
                with open(path, "w", encoding="utf-8") as f:
                    f.write(new)
                changed += 1
                sites += count
    print(f"normalized: {sites} GCC-only rewrites in {changed} of {files} sources")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
