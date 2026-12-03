#!/usr/bin/env python3
"""Release facts read from build.zig.zon and build.zig; prints the version.

  python3 scripts/release_info.py   # e.g. 1.3.1
"""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parent.parent


def version(root=ROOT):
    match = re.search(r'\.version = "([^"]+)"', (Path(root) / "build.zig.zon").read_text())
    if match is None:
        raise ValueError("build.zig.zon has no .version")
    return match[1]


def assembly_version(text):
    """Windows assemblyIdentity form: the numeric MAJOR.MINOR.PATCH plus ".0";
    a pre-release or hotfix suffix has no place there."""
    match = re.fullmatch(r"(\d+)\.(\d+)\.(\d+)(?:[-+].*)?", text)
    if match is None:
        raise ValueError(f"not a MAJOR.MINOR.PATCH version: {text}")
    return ".".join(match.groups()) + ".0"


def build_targets(root=ROOT):
    """Package triples of build.zig's `targets` list, named as `zig build
    package` names them (no glibc version)."""
    text = (Path(root) / "build.zig").read_text()
    start = re.search(r"const targets\b[^=]*=\s*&\.\{", text)
    if start is None:
        raise ValueError("build.zig has no `targets` list")
    entries, depth, begin = [], 1, None
    for i in range(start.end(), len(text)):
        if text[i] == "{":
            if depth == 1:
                begin = i
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                break
            if depth == 1:
                entries.append(text[begin:i + 1])
    triples = []
    for entry in entries:
        fields = dict(re.findall(r"\.(cpu_arch|os_tag|abi)\s*=\s*\.(\w+)", entry))
        if "cpu_arch" not in fields or "os_tag" not in fields:
            raise ValueError(f"cannot read build.zig target: {entry}")
        triples.append("-".join(fields[k] for k in ("cpu_arch", "os_tag", "abi") if k in fields))
    if not triples:
        raise ValueError("build.zig `targets` list is empty")
    return triples


if __name__ == "__main__":
    print(version())
