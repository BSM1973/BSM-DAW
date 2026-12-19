#!/usr/bin/env python3
"""Read-only evidence for a BASE candidate; never grants release approval."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys


class AuditError(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise AuditError(message)


def git(repo, *args):
    return subprocess.check_output(
        ["git", "-C", str(repo), *args], text=True, encoding="utf-8",
        stderr=subprocess.STDOUT).strip()


def snapshot(repo):
    repo = repo.resolve()
    git_root = Path(git(repo, "rev-parse", "--show-toplevel")).resolve()
    require(git_root == repo, f"Not a dedicated Git checkout: {repo.name}")
    sha = git(repo, "rev-parse", "HEAD")
    require(re.fullmatch(r"[a-f0-9]{40}|[a-f0-9]{64}", sha) is not None, "Invalid Git SHA")
    require(not git(repo, "status", "--porcelain", "--untracked-files=no"),
            f"Tracked content modified: {repo.name}")
    # Preserve the leading status character instead of stripping it from the
    # first submodule line; '-'/'+'/'U' is not a locked checkout.
    subs = subprocess.check_output(
        ["git", "-C", str(repo), "submodule", "status", "--recursive"],
        text=True, encoding="utf-8", stderr=subprocess.STDOUT).splitlines()
    require(all(line.startswith(" ") for line in subs), f"Submodule not locked: {repo.name}")
    return {"commit": sha, "submodules": subs}


def load_cache(build):
    values = {}
    for line in (build / "CMakeCache.txt").read_text(encoding="utf-8").splitlines():
        if line.startswith(("#", "//")) or "=" not in line or ":" not in line.partition("=")[0]:
            continue
        left, _, value = line.partition("=")
        key = left.partition(":")[0]
        require(key not in values, f"Duplicate CMake cache key: {key}")
        values[key] = value
    return values


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def inspect_architecture(path, platform):
    with path.open("rb") as f:
        header = f.read(64)
        if platform == "macOS-arm64":
            require(len(header) >= 8 and header[:4] == b"\xcf\xfa\xed\xfe"
                    and struct.unpack_from("<I", header, 4)[0] == 0x0100000C,
                    "Expected thin Mach-O ARM64")
        elif platform == "Windows-x64":
            require(len(header) >= 64 and header[:2] == b"MZ", "Missing PE header")
            offset = struct.unpack_from("<I", header, 60)[0]
            require(64 <= offset <= 1024 * 1024, "Invalid PE header offset")
            f.seek(offset)
            pe = f.read(26)
            require(len(pe) == 26 and pe[:4] == b"PE\0\0"
                    and struct.unpack_from("<H", pe, 4)[0] == 0x8664
                    and struct.unpack_from("<H", pe, 24)[0] == 0x20B,
                    "Expected PE32+ x86-64")
        else:
            raise AuditError("Unsupported platform")


def collect(source, build, binary, platform, expected_sha):
    source, build, binary = map(lambda p: p.resolve(), (source, build, binary))
    code = snapshot(source)
    require(code["commit"] == expected_sha, "Checkout does not match the CI revision")
    cache = load_cache(build)
    require(cache.get("LIBERTY_DAW_EDITION") == "BASE", "Not the BASE edition")
    require(cache.get("LIBERTY_NATIVE_PREVIEW") == "OFF", "Native preview must be OFF")
    require(cache.get("LIBERTY_MUSES_HOSTED_QA") == "OFF", "Hosted QA fixture must be OFF")
    if platform == "macOS-arm64":
        require(cache.get("CMAKE_OSX_ARCHITECTURES") == "arm64", "Not configured for ARM64")
        require(cache.get("CMAKE_BUILD_TYPE") == "Release", "Not a Release build")
        relative = Path("BSM_DAW_artefacts/Release/Liberty.app/Contents/MacOS/Liberty")
    elif platform == "Windows-x64":
        require(cache.get("CMAKE_GENERATOR_PLATFORM") == "x64", "Not configured for x64")
        relative = Path("BSM_DAW_artefacts/Release/Liberty.exe")
    else:
        raise AuditError("Unsupported platform")
    require(binary == (build / relative).resolve(), "Unexpected executable path")
    inspect_architecture(binary, platform)
    dependencies = {}
    deps = build / "_deps"
    for directory in sorted(deps.glob("*-src")):
        if directory.is_dir():
            name = directory.name.removesuffix("-src")
            require(name not in {"liberty_freespirit", "liberty_loveeq"},
                    "Preview-only source found in BASE build")
            dependencies[name] = snapshot(directory)
    require({"juce", "signalsmith-stretch", "signalsmith-linear", "liberty_factory_drums"} <= dependencies.keys(),
            "Required dependency revision missing")
    return {
        "schema": 1, "edition": "BASE", "platform": platform,
        "source": code, "dependencies": dependencies,
        "binary": {"path": relative.as_posix(), "bytes": binary.stat().st_size,
                   "sha256": sha256(binary)},
        "configuration": {"native_preview": False, "hosted_qa_fixture": False},
        "status": "INTERNAL_BASE_CANDIDATE_ONLY", "master_approval": "NOT_GRANTED",
        "notarized": False, "physical_qualification": "NOT_ATTESTED_BY_CI",
    }


def verify_dependency_lock(evidence, lock):
    require(isinstance(lock, dict) and lock.get("schema") == 1, "Unsupported dependency lock schema")
    expected = lock.get("dependencies")
    actual = evidence.get("dependencies")
    require(isinstance(expected, dict) and isinstance(actual, dict)
            and expected.keys() == actual.keys(), "Dependency set differs from lock")
    for name, reference in expected.items():
        resolved = actual[name]
        require(isinstance(reference, dict) and isinstance(reference.get("commit"), str)
                and isinstance(reference.get("submodules"), dict), f"Invalid lock entry: {name}")
        require(re.fullmatch(r"[a-f0-9]{40}", reference.get("commit", "")) is not None
                and resolved["commit"] == reference["commit"],
                f"Dependency revision differs from lock: {name}")
        submodules = {}
        for line in resolved["submodules"]:
            match = re.fullmatch(r" ([a-f0-9]{40}) (.+?)(?: \(.*\))?", line)
            require(match is not None and match[2] not in submodules,
                    f"Malformed submodule status: {name}")
            submodules[match[2]] = match[1]
        require(submodules == reference.get("submodules"),
                f"Submodule revision differs from lock: {name}")
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=Path("."))
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--platform", choices=("macOS-arm64", "Windows-x64"), required=True)
    parser.add_argument("--revision", required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--lock", type=Path, default=Path("cmake/LibertyDependencyLock.json"))
    args = parser.parse_args()
    try:
        evidence = collect(args.source, args.build, args.binary, args.platform, args.revision)
        lock = json.loads(args.lock.read_text(encoding="utf-8"))
        verify_dependency_lock(evidence, lock)
        evidence["dependency_lock"] = {"status": "MATCHED", "sha256": sha256(args.lock)}
        with args.output.open("x", encoding="utf-8") as f:
            json.dump(evidence, f, indent=2)
            f.write("\n")
    except (OSError, AuditError, json.JSONDecodeError, subprocess.CalledProcessError) as err:
        print(f"BASE candidate rejected: {err}", file=sys.stderr)
        return 17
    print("BASE provenance recorded; MASTER APPROVAL not granted.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
