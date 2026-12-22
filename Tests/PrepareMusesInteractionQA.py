#!/usr/bin/env python3
"""Build native, CPU-only, relocatable French ASR + dialogue engines for MUSES."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import urllib.request

ENGINES = (
    ("whisper", "https://github.com/ggml-org/whisper.cpp.git", "a8d002cfd879315632a579e73f0148d06959de36", "whisper-cli"),
    ("llama", "https://github.com/ggml-org/llama.cpp.git", "d3bd7193ba66c15963fd1c59448f22019a8caf6e", "llama-cli"),
)
MODELS = (
    ("ggml-base.bin", "https://huggingface.co/ggerganov/whisper.cpp/resolve/0b364b566045a405be7225ee1e415a073e04da77/ggml-base.bin", "60ed5bc3dd14eea856493d334349b405782ddcaf0028d4b5df4088345fba2efe", 160_000_000),
    ("qwen2.5-1.5b-instruct-q4_k_m.gguf", "https://huggingface.co/Qwen/Qwen2.5-1.5B-Instruct-GGUF/resolve/main/qwen2.5-1.5b-instruct-q4_k_m.gguf", "6a1a2eb6d15622bf3c96857206351ba97e1af16c30d7a74ee38970e434e9407e", 1_300_000_000),
)

def run(args, **kw):
    return subprocess.run([str(x) for x in args], check=True, **kw)

def download(url, dest, sha, limit):
    digest = hashlib.sha256()
    size = 0
    with urllib.request.urlopen(url, timeout=180) as src, dest.open("wb") as out:
        while chunk := src.read(1024 * 1024):
            size += len(chunk)
            if size > limit:
                raise RuntimeError("Oversized model")
            digest.update(chunk)
            out.write(chunk)
    if not size or digest.hexdigest() != sha:
        raise RuntimeError("Model SHA-256 mismatch: " + dest.name)

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--app", type=Path, required=True)
    args = parser.parse_args()
    app = args.app.resolve(strict=True)
    dest = (app.parent.parent / "Resources" if sys.platform == "darwin" else app.parent) / "MusesInteraction"
    dest.mkdir()
    buildroot = Path(os.environ["RUNNER_TEMP"]) / "muses-interaction"
    buildroot.mkdir()
    notices = dest / "Notices"
    notices.mkdir()
    for name, url, revision, target in ENGINES:
        src = buildroot / name
        run(["git", "init", src])
        run(["git", "-C", src, "remote", "add", "origin", url])
        run(["git", "-C", src, "fetch", "--depth", "1", "origin", revision], timeout=180)
        run(["git", "-C", src, "checkout", "--detach", "FETCH_HEAD"])
        assert run(["git", "-C", src, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip() == revision
        build = buildroot / (name + "-build")
        options = ["-DBUILD_SHARED_LIBS=OFF", "-DGGML_NATIVE=OFF", "-DGGML_METAL=OFF",
                   "-DGGML_OPENMP=OFF", "-DGGML_BLAS=OFF", "-DCMAKE_BUILD_TYPE=Release"]
        if name == "whisper":
            options += ["-DWHISPER_BUILD_TESTS=OFF", "-DWHISPER_BUILD_EXAMPLES=ON", "-DWHISPER_BUILD_SERVER=OFF"]
        else:
            options += ["-DLLAMA_BUILD_TESTS=OFF", "-DLLAMA_BUILD_EXAMPLES=ON", "-DLLAMA_BUILD_SERVER=OFF", "-DLLAMA_CURL=OFF"]
        if sys.platform == "darwin":
            options += ["-DCMAKE_OSX_ARCHITECTURES=arm64", "-DCMAKE_OSX_DEPLOYMENT_TARGET=11.0"]
        elif os.name == "nt":
            options += ["-G", "Visual Studio 17 2022", "-A", "x64"]
        run(["cmake", "-S", src, "-B", build, *options], timeout=180)
        run(["cmake", "--build", build, "--config", "Release", "--target", target, "--parallel", "4" if sys.platform == "darwin" else "2"], timeout=1800)
        filename = target + (".exe" if os.name == "nt" else "")
        candidates = [p for p in build.rglob(filename) if p.is_file()]
        if len(candidates) != 1:
            raise RuntimeError(f"Unexpected {target} paths: {candidates}")
        shutil.copy2(candidates[0], dest / filename)
        shutil.copy2(src / "LICENSE", notices / (name + "-LICENSE.txt"))
        print(f"Bundled native {target}: {revision}", flush=True)
    for name, url, sha, limit in MODELS:
        download(url, dest/name, sha, limit)
    # Preserve the upstream terms and model cards; commercial review is separate.
    for name, url in (
        ("QWEN-README.md", "https://huggingface.co/Qwen/Qwen2.5-1.5B-Instruct-GGUF/resolve/main/README.md"),
        ("QWEN-LICENSE.txt", "https://huggingface.co/Qwen/Qwen2.5-1.5B-Instruct/resolve/main/LICENSE"),
        ("WHISPER-LICENSE.txt", "https://raw.githubusercontent.com/openai/whisper/main/LICENSE"),
    ):
        with urllib.request.urlopen(url, timeout=60) as response:
            data = response.read(500_001)
        if not data or len(data)>500_000:
            raise RuntimeError("Invalid notice")
        (notices/name).write_bytes(data)
    (notices/"PROVENANCE.txt").write_text("\n".join(f"{n} {u} {rev}" for n,u,rev,_ in ENGINES)+"\n"+"\n".join(f"{n} {sha} {u}" for n,u,sha,_ in MODELS)+"\n", encoding="utf-8")
    if os.environ.get("GITHUB_ENV"):
        with Path(os.environ["GITHUB_ENV"]).open("a", encoding="utf-8") as f:
            f.write("LIBERTY_MUSES_REQUIRE_INTERACTION=1\n")

if __name__ == "__main__":
    main()
