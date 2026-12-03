"""Verify release payload names, app metadata, icons, executable permissions,
and that hand-written versions and install layouts agree with the build."""
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import tarfile
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import package as packager
import publish_release
import release_info


class Packages(unittest.TestCase):
    def test_linux_layout_and_executable(self):
        layout = ("bin/velocitty", *packager.LINUX_SHARE)
        with tempfile.TemporaryDirectory() as temp:
            temp = Path(temp)
            binary = temp / "binary"
            binary.write_bytes(b"ELF fixture")
            packager.package("1.2.0", "x86_64-linux-musl", binary, temp / "out")
            with tarfile.open(next((temp / "out").glob("*.tar.gz"))) as archive:
                files = {item.name: item for item in archive.getmembers()}
                root = "velocitty-1.2.0-x86_64-linux-musl"
                for path in layout:
                    self.assertIn(f"{root}/{path}", files)
                self.assertEqual(files[f"{root}/bin/velocitty"].mode, 0o755)
                self.assertIn(f"{root}/example.config.toml", files)
                self.assertIn(f"{root}/Makefile", files)
                archive.extractall(temp / "extracted", filter="data")
            package = temp / "extracted" / root
            dest = temp / "dest"
            args = ["make", "PREFIX=/opt/velocitty", f"DESTDIR={dest}"]
            subprocess.run(args + ["install"], cwd=package, check=True)
            prefix = dest / "opt/velocitty"
            for path in layout:
                self.assertTrue((prefix / path).is_file(), path)
            self.assertEqual((prefix / "bin/velocitty").stat().st_mode & 0o777, 0o755)
            subprocess.run(args + ["uninstall"], cwd=package, check=True)
            for path in layout:
                self.assertFalse((prefix / path).exists(), path)

    def test_windows_retains_exe_suffix_and_no_linux_desktop(self):
        with tempfile.TemporaryDirectory() as temp:
            temp = Path(temp)
            binary = temp / "fixture.exe"
            binary.write_bytes(b"MZ fixture")
            packager.package("1.2.0", "x86_64-windows-gnu", binary, temp / "out", portable_only=True)
            with zipfile.ZipFile(next((temp / "out").glob("*.zip"))) as archive:
                self.assertEqual(archive.read("velocitty-1.2.0-x86_64-windows-gnu/velocitty.exe"), b"MZ fixture")
                self.assertFalse(any(name.endswith(".desktop") for name in archive.namelist()))

    def test_mac_bundle_metadata_and_icon(self):
        with tempfile.TemporaryDirectory() as temp:
            temp = Path(temp)
            binary = temp / "binary"
            binary.write_bytes(b"Mach-O fixture")
            packager.package("1.2.0", "universal-macos", binary, temp / "out", app_only=True)
            app = temp / "out/Velocitty.app/Contents"
            info = plistlib.loads((app / "Info.plist").read_bytes())
            self.assertEqual(info["CFBundleExecutable"], "velocitty")
            self.assertEqual(info["CFBundleShortVersionString"], "1.2.0")
            self.assertTrue((app / "Resources/velocitty.icns").read_bytes().startswith(b"icns"))
            self.assertEqual((app / "MacOS/velocitty").stat().st_mode & 0o777, 0o755)


class BuildAgreement(unittest.TestCase):
    def test_hand_written_versions_match_build_zig_zon(self):
        version = release_info.version()
        man = (ROOT / "velocitty.1").read_text().splitlines()[0]
        self.assertIn(f'"velocitty {version}"', man)
        manifest = (ROOT / "assets/velocitty.manifest").read_text()
        identity = re.search(r'<assemblyIdentity version="([^"]+)"', manifest)[1]
        self.assertEqual(identity, release_info.assembly_version(version))
        readme = re.search(r"^\s*VERSION=(\S+)", (ROOT / "README.md").read_text(), re.M)[1]
        self.assertEqual(readme, version)

    def test_release_assets_follow_build_zig_targets(self):
        self.assertEqual(publish_release.expected_assets("9.8.7", release_info.build_targets()), {
            "velocitty-9.8.7-x86_64-linux-gnu.tar.gz", "velocitty-9.8.7-x86_64-linux-musl.tar.gz",
            "velocitty-9.8.7-aarch64-linux-gnu.tar.gz", "velocitty-9.8.7-aarch64-linux-musl.tar.gz",
            "velocitty-9.8.7-x86_64-windows-gnu.zip", "velocitty-9.8.7-x86_64-windows-gnu-setup.exe",
            "velocitty-9.8.7-universal-macos.dmg",
        })

    def test_linux_layout_matches_build_zig_and_install_usr(self):
        build = {dest: source for source, dest in
                 re.findall(r'b\.installFile\("([^"]+)",\s*"([^"]+)"\)', (ROOT / "build.zig").read_text())}
        self.assertEqual(build, packager.LINUX_SHARE)
        script = (ROOT / "scripts/install-usr.sh").read_text()
        installed = set(re.findall(r"^install -Dm\d+ \S+ /usr/(\S+)$", script, re.M))
        self.assertEqual(installed, {"bin/velocitty", *packager.LINUX_SHARE})


if __name__ == "__main__":
    unittest.main()
