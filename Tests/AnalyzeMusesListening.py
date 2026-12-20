#!/usr/bin/env python3
"""Independent WAV validation, not a human listening or hardware measurement."""
from array import array
import hashlib
import json
import math
from pathlib import Path
import sys
import wave

IDENTITIES = {"LUMA": 0, "PULSE": 25, "ARIA": 50, "ATLAS": 75, "NEXUS": 100}

def inspect(path):
    with wave.open(str(path), "rb") as wav:
        if (wav.getframerate(), wav.getnchannels(), wav.getsampwidth(), wav.getcomptype()) != (22050, 2, 2, "NONE"):
            raise ValueError(f"{path.name}: unexpected PCM format")
        frames = wav.getnframes()
        if not 22050 <= frames <= 22050 * 45:
            raise ValueError(f"{path.name}: unexpected duration")
        pcm = wav.readframes(frames)
    if len(pcm) != frames * 4:
        raise ValueError(f"{path.name}: truncated WAV")
    samples = array("h")
    samples.frombytes(pcm)
    if sys.byteorder != "little":
        samples.byteswap()
    peak = max(abs(s) for s in samples)
    rms = math.sqrt(sum(s * s for s in samples) / len(samples)) / 32768
    clipping = sum(abs(s) >= 32767 for s in samples)
    if clipping or not 0.001 <= rms <= 0.76 or not 0.001 <= peak / 32768 <= 0.76:
        raise ValueError(f"{path.name}: silence, excessive level or clipping")
    return {"frames": frames, "sample_rate_hz": 22050, "channels": 2, "duration_seconds": round(frames / 22050, 3),
            "peak_dbfs": round(20 * math.log10(peak / 32768), 3),
            "rms_dbfs": round(20 * math.log10(rms), 3),
            "clipped_samples": clipping, "pcm_sha256": hashlib.sha256(pcm).hexdigest()}

def main():
    directory = Path(sys.argv[1])
    records = {name: {"speaker": speaker, **inspect(directory / (name + ".wav"))}
               for name, speaker in IDENTITIES.items()}
    if len({r["pcm_sha256"] for r in records.values()}) != len(IDENTITIES):
        raise ValueError("Identical PCM between candidate voices")
    report = {
        "native_pcm_checks": "pass",
        "human_listening": "pending",
        "physical_audio_interface": "pending",
        "intelligibility": "not_measured",
        "voices": records,
    }
    (directory / "PCM-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    (directory / "Validation-ecoute.csv").write_text(
        "Voix;Locuteur;Mots compris (%);Termes musicaux compris;Naturalite (/5);Saturation audible;Sortie physique;Notes\n"
        + "\n".join(f"{name};{speaker};;;;;;" for name, speaker in IDENTITIES.items()) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    print("Five distinct native PCM exports validated; human intelligibility and physical interface NOT tested.")

if __name__ == "__main__":
    main()
