#!/usr/bin/env python3
"""Publish a complete, tested cross-platform release from GitHub Actions."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

import package
import release_info


def gh(*args):
    return subprocess.check_output(["gh", *args], text=True).strip()


def expected_assets(version, triples):
    names = set()
    for triple in triples:
        # CI ships one universal DMG for both macOS targets (release.yml, macos job).
        if package.platform_of(triple) == "macos":
            triple = "universal-macos"
        names.update(package.artifact_names(version, triple))
    return names


def main():
    version = release_info.version()
    tag = f"v{version}"
    commit = os.environ["RELEASE_COMMIT"]
    repo = os.environ["GH_REPO"]
    with tempfile.TemporaryDirectory(prefix="velocitty-release-") as temp:
        temp = Path(temp)
        subprocess.run(["gh", "run", "download", os.environ["GITHUB_RUN_ID"], "--repo", repo, "--dir", str(temp)], check=True)
        dist = Path("dist")
        dist.mkdir(exist_ok=True)
        for file in temp.rglob("*"):
            if file.is_file():
                target = dist / file.name
                if target.exists():
                    raise RuntimeError(f"duplicate package: {file.name}")
                shutil.copyfile(file, target)
        expected = expected_assets(version, release_info.build_targets())
        actual = {file.name for file in dist.iterdir() if file.is_file()}
        if actual != expected:
            raise RuntimeError(f"release package mismatch: missing={expected-actual}, extra={actual-expected}")
        sums = []
        for name in sorted(expected):
            file = dist / name
            if file.stat().st_size == 0:
                raise RuntimeError(f"empty package: {name}")
            sums.append(f"{hashlib.sha256(file.read_bytes()).hexdigest()}  {name}\n")
        (dist / "SHA256SUMS").write_text("".join(sums))
        found = subprocess.run(["gh", "release", "view", tag, "--repo", repo, "--json", "isDraft,targetCommitish"], capture_output=True, text=True)
        if found.returncode == 0:
            release = json.loads(found.stdout)
            if not release["isDraft"] or release["targetCommitish"] != commit:
                raise RuntimeError(f"{tag} already exists; refusing to overwrite a published or unrelated release")
        else:
            subprocess.run(["gh", "release", "create", tag, "--repo", repo, "--draft",
                            "--title", f"Velocitty {version}", "--notes-file", "RELEASE_NOTES.md",
                            "--target", commit], check=True)
        subprocess.run(["gh", "release", "upload", tag, "--repo", repo, "--clobber",
                        *map(str, sorted(dist.iterdir()))], check=True)
        uploaded = json.loads(gh("release", "view", tag, "--repo", repo, "--json", "assets"))
        if {asset["name"] for asset in uploaded["assets"]} != expected | {"SHA256SUMS"}:
            raise RuntimeError("uploaded assets do not match the complete release")
        subprocess.run(["gh", "release", "edit", tag, "--repo", repo, "--draft=false", "--latest"], check=True)
        print(gh("release", "view", tag, "--repo", repo, "--json", "url,isDraft,assets"))


if __name__ == "__main__":
    main()
