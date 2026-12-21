#!/usr/bin/env python3
"""Portable local MUSES helper: upstream Piper or the reviewed French ONNX model."""
import argparse
import json
import os
from pathlib import Path
import re
import sys
import unicodedata
import wave

def tiny_main(argv):
    import numpy as np
    import onnxruntime as ort
    from piper_tts import espeakbridge
    from piper_tts.phonemize_espeak import EspeakPhonemizer, ESPEAK_LOCK
    os.environ["TINY_VOCA_LANGUAGE"] = "fr"
    os.environ["TINY_VOCA_FRONTEND"] = "espeak"
    import tiny_frontend as frontend
    parser = argparse.ArgumentParser()
    parser.add_argument("-m", "--model", type=Path, required=True)
    parser.add_argument("-f", "--output-file", type=Path, required=True)
    parser.add_argument("--input-file", type=Path, required=True)
    parser.add_argument("--speaker", type=int, required=True)
    parser.add_argument("--length-scale", type=float, default=1.0)
    parser.add_argument("--sentence-silence", type=float, default=0.18)
    args = parser.parse_args(argv)
    if not 0.75 <= args.length_scale <= 1.5 or args.speaker not in (0, 1):
        raise ValueError("Invalid French synthesis controls")
    data = json.loads(Path(str(args.model) + ".json").read_text(encoding="utf-8"))
    if data["engine"] != "tiny-voca-fr-onnx" or list(frontend.SYMBOLS) != data["symbols"] or list(data["voices"]) != ["FR_F1", "FR_M1"]:
        raise ValueError("Unexpected French ONNX metadata")
    # Use the same embedded eSpeak data as the qualified Piper executable.
    phonemizer = EspeakPhonemizer()
    def espeak_words(piece):
        with ESPEAK_LOCK:
            # Piper's embedded voice identifier is fr, unlike some eSpeak CLI builds.
            espeakbridge.set_voice("fr")
            clauses = espeakbridge.get_phonemes(piece)
        words = []
        for ipa, _, _ in clauses:
            for word in re.sub(r"\([^)]*\)", "", ipa).split():
                units = []
                stress = 0
                for ch in unicodedata.normalize("NFD", word):
                    if ch in frontend.STRESS_MARKS:
                        stress = frontend.STRESS_MARKS[ch]
                        continue
                    if ch in ("-", "͡", "͜") or unicodedata.category(ch) == "Cf":
                        continue
                    if (unicodedata.combining(ch) or ch in ("ː", "ˑ")) and units:
                        phone, level = units[-1]
                        units[-1] = (unicodedata.normalize("NFC", phone + ch), level)
                        continue
                    units.append((ch, stress))
                    stress = 0
                if units:
                    words.append(units)
        return words
    frontend.espeak_words = espeak_words
    text = args.input_file.read_text(encoding="utf-8").strip()
    if not text or len(text) > 4000:
        raise ValueError("Invalid synthesis text length")
    opts = ort.SessionOptions()
    opts.intra_op_num_threads = 2
    opts.inter_op_num_threads = 1
    session = ort.InferenceSession(str(args.model), sess_options=opts, providers=["CPUExecutionProvider"])
    sequence = frontend.phonemize(text)
    inputs = {"tokens": np.asarray([sequence.ids], dtype=np.int64),
              "stress": np.asarray([sequence.stress], dtype=np.int64),
              "voice": np.asarray([args.speaker], dtype=np.int64),
              "speed": np.asarray([1.0 / args.length_scale], dtype=np.float32),
              "pitch_shift": np.asarray([0.0], dtype=np.float32),
              "pitch_range": np.asarray([1.0], dtype=np.float32)}
    audio = session.run(["audio"], inputs)[0].reshape(-1)
    if not np.isfinite(audio).all() or not 1 <= len(audio) <= 24000 * 300:
        raise ValueError("Invalid French PCM")
    audio = np.clip(audio * min(1.0, .75 / max(float(np.max(np.abs(audio))), 1e-6)), -1, 1)
    with wave.open(str(args.output_file), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(24000)
        w.writeframes((audio * 32767).astype("<i2").tobytes())

def main():
    argv = sys.argv[1:]
    model = next((argv[i+1] for i, x in enumerate(argv[:-1]) if x in ("-m", "--model")), "")
    if Path(model).name == "fr_FR-tiny-voca.onnx":
        tiny_main(argv)
    else:
        from piper_tts.__main__ import main as piper_main
        piper_main()

if __name__ == "__main__":
    main()
