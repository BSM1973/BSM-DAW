#!/usr/bin/env python3
"""CI-only Piper qualification assets. Never copied into Liberty packages."""
from pathlib import Path
import hashlib
import os
import subprocess
import sys
import urllib.request

PIPER_VERSION = "1.4.2"
REVISION = "0c9c5d340496a47205a799eb046aab69334a88e9"
BASE = f"https://huggingface.co/rhasspy/piper-voices/resolve/{REVISION}/fr/fr_FR/siwis/low/"
MODEL = "fr_FR-siwis-low.onnx"
FILES = (
    (MODEL, 28130791, "sha256", "a7b7dcaf87229b32af8275cb1a719371234ea677bc0313d2289d5c50ab0ac53d"),
    (MODEL + ".json", 4157, "md5", "5222111c6eaa632c7ea01a5a8938e5e1"),
)

def fetch(path, filename, expected_size, algorithm, expected_hash):
    digest = hashlib.new(algorithm)
    count = 0
    with urllib.request.urlopen(BASE + filename, timeout=90) as response, path.open("wb") as file:
        while chunk := response.read(1024 * 1024):
            count += len(chunk)
            if count > expected_size:
                raise RuntimeError(f"Oversized test asset: {filename}")
            digest.update(chunk)
            file.write(chunk)
    if count != expected_size or digest.hexdigest() != expected_hash:
        raise RuntimeError(f"Incorrect pinned test asset: {filename}")

def main():
    root = Path(os.environ["RUNNER_TEMP"]) / "liberty-piper-qa"
    voice = root / "Voix françaises"
    voice.mkdir(parents=True, exist_ok=True)
    env_dir = root / "venv"
    subprocess.run([sys.executable, "-m", "venv", str(env_dir)], check=True)
    scripts = env_dir / ("Scripts" if os.name == "nt" else "bin")
    python = scripts / ("python.exe" if os.name == "nt" else "python")
    piper = scripts / ("piper.exe" if os.name == "nt" else "piper")
    subprocess.run([str(python), "-m", "pip", "install", "--only-binary=:all:",
                    f"piper-tts=={PIPER_VERSION}"], check=True, timeout=300)
    # This is the documented file-input interface, not legacy stdin-only Piper.
    help_result = subprocess.run([str(piper), "--help"], check=True, capture_output=True, timeout=30)
    if b"--input-file" not in help_result.stdout or b"--length-scale" not in help_result.stdout:
        raise RuntimeError("Incompatible Piper CLI")
    for filename, size, algorithm, digest in FILES:
        fetch(voice / filename, filename, size, algorithm, digest)
    # Installed dependency versions are reported, not vendored into the DAW.
    subprocess.run([str(python), "-m", "pip", "freeze"], check=True)
    with Path(os.environ["GITHUB_ENV"]).open("a", encoding="utf-8") as file:
        file.write(f"LIBERTY_MUSES_PIPER_EXE={piper}\n")
        file.write(f"LIBERTY_MUSES_PIPER_MODEL={voice / MODEL}\n")
    print("Piper QA runtime and pinned French model prepared. No production model is packaged.")

if __name__ == "__main__":
    main()
