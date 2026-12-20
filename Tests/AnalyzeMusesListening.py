#!/usr/bin/env python3
"""Independent WAV validation, not a human listening or hardware measurement."""
from array import array
import hashlib
import json
import math
from pathlib import Path
import sys
import wave

IDENTITIES = ("LUMA","PULSE","ARIA","ATLAS","NEXUS")

def inspect(path, expected_rate):
    with wave.open(str(path), "rb") as wav:
        if (wav.getframerate(), wav.getnchannels(), wav.getsampwidth(), wav.getcomptype()) != (expected_rate, 2, 2, "NONE"):
            raise ValueError(f"{path.name}: unexpected PCM format")
        frames = wav.getnframes()
        if not expected_rate <= frames <= expected_rate * 45:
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
    return {"frames": frames, "sample_rate_hz": expected_rate, "channels": 2, "duration_seconds": round(frames / expected_rate, 3),
            "peak_dbfs": round(20 * math.log10(peak / 32768), 3),
            "rms_dbfs": round(20 * math.log10(rms), 3),
            "clipped_samples": clipping, "pcm_sha256": hashlib.sha256(pcm).hexdigest()}

def main():
    directory = Path(sys.argv[1])
    manifest=json.loads((directory/"voice-manifest.json").read_text(encoding="utf-8"))
    voices=manifest["voices"]
    if manifest["schema"]!=2 or tuple(v["identity"] for v in voices)!=IDENTITIES or len({(v["model"],v["speaker"]) for v in voices})!=5:
        raise ValueError("Invalid voice identity manifest")
    records={v["identity"]:{**v,**inspect(directory/(v["identity"]+".wav"),v["sample_rate"]),
              "second_phrase":inspect(directory/(v["identity"]+"-MAO.wav"),v["sample_rate"])} for v in voices}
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
        + "\n".join(f"{name};{records[name]['model']}:{records[name]['speaker']};;;;;;" for name in IDENTITIES) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    print("Five distinct native PCM exports validated; human intelligibility and physical interface NOT tested.")

if __name__ == "__main__":
    main()
