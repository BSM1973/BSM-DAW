"""Synthetic local Git checkouts and binary headers; not native build evidence."""
import importlib.util
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

spec = importlib.util.spec_from_file_location(
    "provenance", Path(__file__).resolve().parents[1] / "Scripts" / "base_candidate_provenance.py")
p = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p)


def checkout(path):
    path.mkdir(parents=True)
    subprocess.run(["git", "init", "-q", str(path)], check=True)
    (path / "tracked.txt").write_text("test-only\n", encoding="utf-8")
    subprocess.run(["git", "-C", str(path), "add", "tracked.txt"], check=True)
    subprocess.run(["git", "-C", str(path), "-c", "user.name=Fixture",
                    "-c", "user.email=fixture@example.invalid", "commit", "-qm", "Synthetic fixture"], check=True)
    return p.git(path, "rev-parse", "HEAD")


class Smoke(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.source = self.root / "source"
        self.revision = checkout(self.source)
        self.build = self.root / "build"
        for name in ("juce", "signalsmith-stretch", "signalsmith-linear", "liberty_factory_drums"):
            checkout(self.build / "_deps" / (name + "-src"))
        self.cache = self.build / "CMakeCache.txt"
        self.config = """LIBERTY_DAW_EDITION:STRING=BASE
LIBERTY_NATIVE_PREVIEW:BOOL=OFF
LIBERTY_MUSES_HOSTED_QA:BOOL=OFF
CMAKE_OSX_ARCHITECTURES:STRING=arm64
CMAKE_BUILD_TYPE:STRING=Release
CMAKE_GENERATOR_PLATFORM:INTERNAL=x64
"""
        self.cache.write_text(self.config, encoding="utf-8")
        self.mac = self.build / "BSM_DAW_artefacts/Release/Liberty.app/Contents/MacOS/Liberty"
        self.mac.parent.mkdir(parents=True)
        self.mac.write_bytes(b"\xcf\xfa\xed\xfe" + struct.pack("<I", 0x0100000C) + b"\0"*56)
        self.win = self.build / "BSM_DAW_artefacts/Release/Liberty.exe"
        header = bytearray(90)
        header[:2] = b"MZ"
        struct.pack_into("<I", header, 60, 64)
        header[64:68] = b"PE\0\0"
        struct.pack_into("<H", header, 68, 0x8664)
        struct.pack_into("<H", header, 88, 0x20B)
        self.win.write_bytes(header)

    def collect(self, binary=None, platform="macOS-arm64", revision=None):
        return p.collect(self.source, self.build, binary or self.mac, platform, revision or self.revision)

    def test_base_both_architectures(self):
        for binary, platform in ((self.mac, "macOS-arm64"), (self.win, "Windows-x64")):
            result = self.collect(binary, platform)
            self.assertEqual(result["source"]["commit"], self.revision)
            self.assertEqual(len(result["dependencies"]), 4)
            self.assertEqual(result["binary"]["sha256"], p.sha256(binary))
            self.assertEqual(result["master_approval"], "NOT_GRANTED")
            self.assertFalse(result["notarized"])

    def test_preview_and_wrong_edition_rejected(self):
        for before, after in (("PREVIEW:BOOL=OFF", "PREVIEW:BOOL=ON"),
                              ("EDITION:STRING=BASE", "EDITION:STRING=ULTIMATE"),
                              ("HOSTED_QA:BOOL=OFF", "HOSTED_QA:BOOL=ON"),
                              ("ARCHITECTURES:STRING=arm64", "ARCHITECTURES:STRING=x86_64"),
                              ("BUILD_TYPE:STRING=Release", "BUILD_TYPE:STRING=Debug")):
            with self.subTest(after=after):
                self.cache.write_text(self.config.replace(before, after), encoding="utf-8")
                with self.assertRaises(p.AuditError):
                    self.collect()

    def test_wrong_revision(self):
        with self.assertRaises(p.AuditError):
            self.collect(revision="0"*40)

    def test_dirty_source(self):
        (self.source / "tracked.txt").write_text("different", encoding="utf-8")
        with self.assertRaises(p.AuditError):
            self.collect()

    def test_dirty_dependency(self):
        (self.build / "_deps/juce-src/tracked.txt").write_text("different", encoding="utf-8")
        with self.assertRaises(p.AuditError):
            self.collect()

    def test_missing_dependency(self):
        (self.build / "_deps/signalsmith-linear-src").rename(self.build / "missing")
        with self.assertRaises(p.AuditError):
            self.collect()

    def test_preview_checkout_rejected(self):
        checkout(self.build / "_deps/liberty_freespirit-src")
        with self.assertRaises(p.AuditError):
            self.collect()

    def test_wrong_binary_architecture(self):
        self.mac.write_bytes(b"\xcf\xfa\xed\xfe" + struct.pack("<I", 0x01000007))
        with self.assertRaises(p.AuditError):
            self.collect()
        header = bytearray(self.win.read_bytes())
        struct.pack_into("<H", header, 68, 0x014C)
        self.win.write_bytes(header)
        with self.assertRaises(p.AuditError):
            self.collect(self.win, "Windows-x64")

    def test_duplicate_cache_field(self):
        self.cache.write_text(self.config + "LIBERTY_NATIVE_PREVIEW:BOOL=ON\n", encoding="utf-8")
        with self.assertRaises(p.AuditError):
            self.collect()

    def lock_for(self, evidence):
        return {"schema": 1, "dependencies": {
            name: {"commit": dep["commit"], "submodules": {}}
            for name, dep in evidence["dependencies"].items()}}

    def test_dependency_lock_accepts_matching_revisions(self):
        evidence = self.collect()
        self.assertTrue(p.verify_dependency_lock(evidence, self.lock_for(evidence)))

    def test_dependency_lock_rejects_mismatched_sha(self):
        evidence = self.collect()
        lock = self.lock_for(evidence)
        lock["dependencies"]["signalsmith-stretch"]["commit"] = "0"*40
        with self.assertRaises(p.AuditError):
            p.verify_dependency_lock(evidence, lock)

    def test_dependency_lock_rejects_unexpected_or_missing_dependency(self):
        evidence = self.collect()
        lock = self.lock_for(evidence)
        del lock["dependencies"]["juce"]
        with self.assertRaises(p.AuditError):
            p.verify_dependency_lock(evidence, lock)
        lock = self.lock_for(evidence)
        lock["dependencies"]["unexpected"] = {"commit": "1"*40, "submodules": {}}
        with self.assertRaises(p.AuditError):
            p.verify_dependency_lock(evidence, lock)

    def test_dependency_lock_checks_submodule_commits_not_descriptions(self):
        evidence = self.collect()
        lock = self.lock_for(evidence)
        submodule = "2"*40
        evidence["dependencies"]["signalsmith-stretch"]["submodules"] = [
            " " + submodule + " cmd/util (platform-specific-tag)"]
        lock["dependencies"]["signalsmith-stretch"]["submodules"] = {"cmd/util": submodule}
        self.assertTrue(p.verify_dependency_lock(evidence, lock))
        lock["dependencies"]["signalsmith-stretch"]["submodules"]["cmd/util"] = "3"*40
        with self.assertRaises(p.AuditError):
            p.verify_dependency_lock(evidence, lock)

    def test_dependency_lock_rejects_invalid_schema_and_mutable_ref(self):
        evidence = self.collect()
        lock = self.lock_for(evidence)
        lock["schema"] = 2
        with self.assertRaises(p.AuditError):
            p.verify_dependency_lock(evidence, lock)
        lock = self.lock_for(evidence)
        lock["dependencies"]["juce"]["commit"] = "main"
        with self.assertRaises(p.AuditError):
            p.verify_dependency_lock(evidence, lock)

    def test_wrong_binary_path(self):
        with self.assertRaises(p.AuditError):
            self.collect(self.win, "macOS-arm64")


if __name__ == "__main__":
    unittest.main(verbosity=2)
