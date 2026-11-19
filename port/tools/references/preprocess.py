"""A source of the game's side preprocessed as the build compiles it (MSVC's preprocessor, the target's
includes, definitions and forced include, line markers kept), MSVC's dialect mapped to ISO C for the
parser; of the pragmas, pack and optimize stay.
"""

from __future__ import annotations

import re
import shutil
import subprocess
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
PORT = ROOT / "port"
DECOMP = ROOT / "external" / "khdays-decomp"


def decomp_defines() -> list[str]:
    """compat/decomp_defines.txt: the definitions, one per line."""
    text = (PORT / "compat" / "decomp_defines.txt").read_text(encoding="utf-8")
    return [line.strip() for line in text.splitlines() if line.strip() and not line.lstrip().startswith("#")]


@dataclass
class Flags:
    """What the khdays-decomp target compiles a source with (port/CMakeLists.txt)."""

    includes: list[Path] = field(default_factory=list)
    defines: list[str] = field(default_factory=list)
    forced: list[Path] = field(default_factory=list)

    @staticmethod
    def game_side() -> "Flags":
        dsprot = next((DECOMP / "src").rglob("dsprot_types.h")).parent
        return Flags(
            includes=[PORT / "compat" / "include", DECOMP / "include", dsprot],
            defines=decomp_defines(),
            forced=[PORT / "compat" / "decomp_compat.h"],
        )

    def arguments(self) -> list[str]:
        return [f"/I{p}" for p in self.includes] + [f"/D{d}" for d in self.defines] + [f"/FI{p}" for p in self.forced]


PRAGMA = re.compile(r"^[ \t]*#[ \t]*pragma\b(?![ \t]+(?:pack|optimize)\b).*$", re.M)
DECLSPEC = re.compile(r"__declspec\s*\(\s*\w+(?:\s*\([^)]*\))?\s*\)")
INLINE = re.compile(r"\b__(?:force)?inline\b")
INT64 = re.compile(r"\b__int64\b")
# C's own calling convention, written out (prepare.py's C of the decomp's
# C++); any other one is no ISO C, and stops the parser
CDECL = re.compile(r"\b__cdecl\b")


def iso_dialect(text: str) -> str:
    """MSVC's dialect in the preprocessed text mapped to ISO C for the parser."""
    text = PRAGMA.sub("", text)
    text = DECLSPEC.sub("", text)
    text = INLINE.sub("inline", text)
    text = CDECL.sub("", text)
    return INT64.sub("long long", text)


class PreprocessError(Exception):
    pass


def compiler(env: dict[str, str]) -> str:
    cl = shutil.which("cl", path=env.get("PATH") or env.get("Path"))
    if cl is not None:
        return cl
    # Off Windows (the Switch's Docker build, and any non-MSVC host): a GCC-family compiler
    # preprocesses instead, mapped below to what the parser takes from cl's output.
    chosen = env.get("KHDAYS_PREPROCESSOR")
    for candidate in ([chosen] if chosen else []) + ["aarch64-none-elf-gcc", "gcc", "clang"]:
        found = shutil.which(candidate, path=env.get("PATH") or env.get("Path"))
        if found is not None:
            return found
    raise PreprocessError("no cl in the Visual Studio environment, and no gcc-family preprocessor either")


def _is_cl(compiler: str) -> bool:
    return Path(compiler).name.lower().startswith("cl")


GCC_MARKER = re.compile(r'^#\s+(\d+)\s+"((?:[^"\\]|\\.)*)"([^\n]*)$', re.M)

EXTERN_DECL = re.compile(r'^extern\s+[\w \t\*]+?\b([A-Za-z_]\w*)\s*\([^;{}]*\)\s*;', re.M)

# MSVC's l-value cast (C4213): `*((T *)p)++` reads *(T *)p and advances p by sizeof(T). The C
# standard (and GCC) has no such thing; the GCC path writes the same with a GNU statement
# expression, whose value is what was read and whose effect is the same advance.
CAST_LVALUE_POST = re.compile(
    r'\*\(\(\s*([A-Za-z_][\w \t]*?)\s*\*\)\s*([A-Za-z_]\w*)\s*\)\s*(\+\+|--)')


def drop_shadowed_externs(text: str) -> str:
    """MSVC takes an `extern` declaration before a `static` definition of the same name; the C
    standard (and GCC, as an error) does not. The decompilation's sources follow MSVC, so on the
    GCC path the shadowed declarations are dropped -- they said nothing the definition does not
    (the name is the unit's own from then on)."""
    decls = list(EXTERN_DECL.finditer(text))
    if not decls:
        return text
    shadowed = set()
    for m in decls:
        static_def = re.compile(
            r'^[ \t]*(?:inline[ \t]+)?static\b[^;{}]*?\b' + re.escape(m[1]) + r'\s*\(', re.M)
        if static_def.search(text):
            shadowed.add(m[1])
    if not shadowed:
        return text
    return EXTERN_DECL.sub(lambda m: "" if m[1] in shadowed else m[0], text)


def gnu_cast_lvalue(text: str) -> str:
    """The same, written for the GCC family: `*((T *)p)++` as a statement expression."""
    def rewrite(match: re.Match) -> str:
        type_name, pointer, op = match[1].strip(), match[2], match[3]
        advance = "+" if op == "++" else "-"
        return (
            "({ __typeof__(&(*((" + type_name + " *)0))) *_khdays_cast = (" + type_name + " *)(" + pointer + ");"
            " " + pointer + " = (__typeof__(" + pointer + "))((char *)(" + pointer + ") " + advance +
            " sizeof(" + type_name + ")); *_khdays_cast; })"
        )

    return CAST_LVALUE_POST.sub(rewrite, text)


def _cl_markers(text: str) -> str:
    """A GCC-family preprocessor's line markers rewritten as cl's (`#line N "file"`); the
    built-in pseudo-files are left out, as the sources the text came from are the real ones."""

    def rewrite(match: re.Match) -> str:
        if match.group(2).startswith("<"):
            return ""
        return f'#line {match.group(1)} "{match.group(2)}"'

    return GCC_MARKER.sub(rewrite, text)


def preprocess(source: Path, flags: Flags, env: dict[str, str], cl: str | None = None, raw: bool = False) -> str:
    """`source` preprocessed (line markers kept), in ISO C's dialect -- or as
    the preprocessor wrote it, `raw`."""
    cl = cl or compiler(env)
    if _is_cl(cl):
        args = [cl, "/nologo", "/E", "/Zp4"] + flags.arguments()
    else:
        msvc = env.get("KHDAYS_PREPROCESSOR_MSVC")
        args = (
            [cl, "-E"]
            + [f"-I{p}" for p in flags.includes]
            + [f"-D{d}" for d in flags.defines]
            + (["-D_MSC_VER=" + msvc] if msvc else [])
            + sum([["-include", str(p)] for p in flags.forced], [])
        )
    if source.suffix == ".cpp":
        raise PreprocessError(f"{source}: C++ is not the type pass's")
    r = subprocess.run(
        args + [str(source)], env=env, capture_output=True, text=True, encoding="utf-8", errors="replace"
    )
    if r.returncode:
        raise PreprocessError(f"{source}: the preprocessor failed:\n{r.stderr.strip()[:2000]}")
    if not _is_cl(cl):
        r.stdout = _cl_markers(r.stdout)
        r.stdout = drop_shadowed_externs(r.stdout)
        r.stdout = gnu_cast_lvalue(r.stdout)
    return r.stdout if raw else iso_dialect(r.stdout)
