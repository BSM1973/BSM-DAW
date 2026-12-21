#!/usr/bin/env python3
"""Independent offline gate; fixed French references, twenty native renders, no prompt bias."""
import hashlib, json, re, unicodedata, wave, math, sys, os, subprocess, shutil
from scipy.signal import resample_poly
import numpy as np
from pathlib import Path
from faster_whisper import WhisperModel
out = Path("evidence")
# Independent multilingual recognizer, with a fixed model revision.
asr = WhisperModel("asr-weights", device="cpu", compute_type="int8", cpu_threads=2)
def words(s):
    s = "".join(c for c in unicodedata.normalize("NFKD", s.lower()) if not unicodedata.combining(c))
    return [{"3":"trois","4":"quatre"}.get(w,w) for w in re.findall(r"[a-z0-9]+", s)]
def distance(a, b):
    row = list(range(len(b)+1))
    for i, x in enumerate(a, 1):
        nxt = [i]
        for j, y in enumerate(b, 1):
            nxt.append(min(row[j]+1, nxt[-1]+1, row[j-1]+(x!=y)))
        row = nxt
    return row[-1]
assert distance(["a","b"],["a","c"]) == 1
assert words("À l’écoute, vélocité !") == ["a","l","ecoute","velocite"]
def assess(path, expected, required):
    # No reference prompt: avoid biasing the recognition toward expected text.
    with wave.open(str(path),"rb") as wav:
        assert wav.getsampwidth()==2 and wav.getcomptype()=="NONE"
        rate, channels = wav.getframerate(), wav.getnchannels()
        samples=np.frombuffer(wav.readframes(wav.getnframes()),dtype="<i2").reshape(-1,channels).mean(axis=1).astype(np.float32)/32768
    common=math.gcd(rate,16000)
    samples=resample_poly(samples,16000//common,rate//common).astype(np.float32)
    auto, info = asr.transcribe(samples, beam_size=3, condition_on_previous_text=False)
    auto_text = " ".join(s.text.strip() for s in auto)
    french, _ = asr.transcribe(samples, language="fr", beam_size=5, condition_on_previous_text=False)
    actual = " ".join(s.text.strip() for s in french)
    truth, got = words(expected), words(actual)
    wer = distance(truth, got) / len(truth)
    auto_wer = distance(truth, words(auto_text)) / len(truth)
    missing = sorted(set(required)-set(got))
    with wave.open(str(path), "rb") as wav:
        seconds = wav.getnframes()/wav.getframerate()
    record = dict(text=actual, auto_text=auto_text, detected_language=info.language,
        language_probability=round(info.language_probability, 4), wer=round(wer, 4),
        auto_wer=round(auto_wer, 4), missing_terms=missing, duration=round(seconds, 3),
        pass_gate=info.language=="fr" and info.language_probability>=0.60 and wer<=0.15
            and auto_wer<=0.20 and not missing and 2<=seconds<=20)
    print(path, json.dumps(record, ensure_ascii=False), flush=True)
    return record
records={}
for platform in ("mac","win"):
    folder=Path("candidate-"+platform)
    expected=(folder/"reference.txt").read_text(encoding="utf-8").strip()
    assert words(expected)==words("À quatre temps, j’écoute la mélodie. Réglez la vélocité, les trois accords et le décalage. Le projet est prêt.")
    expected2=(folder/"reference-mao.txt").read_text(encoding="utf-8").strip()
    assert words(expected2)==words("Bonjour, enregistrez une piste audio. Écoutez le rythme et réglez la latence du moteur sonore.")
    for name in ("LUMA","PULSE","ARIA","ATLAS","NEXUS"):
        records[f"{platform}/{name}/1"]=assess(folder/(name+".wav"),expected,["melodie","velocite","accords","decalage"])
        records[f"{platform}/{name}/2"]=assess(folder/(name+"-MAO.wav"),expected2,["piste","audio","rythme","latence"])
passed=all(r["pass_gate"] for r in records.values()) and len(records)==20
(out/"native-intelligibility.json").write_text(json.dumps({"automatic_gate":passed,"human_listening":"pending","voices":records},ensure_ascii=False,indent=2),encoding="utf-8")
if not passed:
    raise SystemExit("Native French intelligibility gate failed: do not promote package.")
