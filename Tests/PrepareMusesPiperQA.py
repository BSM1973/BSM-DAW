#!/usr/bin/env python3
"""CI-only local Piper qualification and importable model data (no runtime vendoring)."""
from pathlib import Path
import hashlib
import json
import os
import subprocess
import sys
import urllib.request

PIPER_VERSION = "1.4.2"
# Immutable upstream revision containing the unchanged original French MLS voice.
REVISION = "10eb5c756ae21b759c8344d54aef86f9399ae92d"
REPO = f"https://huggingface.co/rhasspy/piper-voices/resolve/{REVISION}/"
DIRECTORY = "fr/fr_FR/mls/medium/"
MODEL = "fr_FR-mls-medium.onnx"
MODEL_SHA256 = "0ed223f78466917f2bae05ee90096ce69ab1fdeb251f55590d0e7422d234e162"
SPEAKERS = [0, 25, 50, 75, 100]
IDENTITIES = ["LUMA", "PULSE", "ARIA", "ATLAS", "NEXUS"]

def fetch(path, relative, limit, hashes=(), exact_size=None):
    digests = {name: hashlib.new(name) for name, _ in hashes}
    count = 0
    with urllib.request.urlopen(REPO + relative, timeout=90) as response, path.open("wb") as file:
        while chunk := response.read(1024 * 1024):
            count += len(chunk)
            if count > limit:
                raise RuntimeError(f"Oversized test asset: {relative}")
            for digest in digests.values():
                digest.update(chunk)
            file.write(chunk)
    if not count or (exact_size is not None and count != exact_size):
        raise RuntimeError(f"Incorrect pinned size: {relative}")
    for name, expected in hashes:
        if digests[name].hexdigest() != expected:
            raise RuntimeError(f"Incorrect pinned {name}: {relative}")

def main():
    root = Path(os.environ["RUNNER_TEMP"]) / "liberty-piper-qa"
    voice = root / "Voix françaises"
    audio = root / "Ecoute"
    voice.mkdir(parents=True, exist_ok=True)
    audio.mkdir(parents=True, exist_ok=True)
    env_dir = root / "venv"
    subprocess.run([sys.executable, "-m", "venv", str(env_dir)], check=True)
    scripts = env_dir / ("Scripts" if os.name == "nt" else "bin")
    python = scripts / ("python.exe" if os.name == "nt" else "python")
    piper = scripts / ("piper.exe" if os.name == "nt" else "piper")
    subprocess.run([str(python), "-m", "pip", "install", "--only-binary=:all:",
                    f"piper-tts=={PIPER_VERSION}"], check=True, timeout=300)
    help_result = subprocess.run([str(piper), "--help"], check=True, capture_output=True, timeout=30)
    for option in (b"--input-file", b"--length-scale", b"--speaker"):
        if option not in help_result.stdout:
            raise RuntimeError(f"Incompatible Piper CLI: {option}")
    # Companion hashes and sizes from the same immutable upstream catalog.
    catalog_file = root / "voices.json"
    fetch(catalog_file, "voices.json", 4_000_000)
    catalog = json.loads(catalog_file.read_text(encoding="utf-8"))["fr_FR-mls-medium"]
    if catalog["num_speakers"] != 125 or not set(SPEAKERS).issubset(catalog["speaker_id_map"].values()):
        raise RuntimeError("Unexpected upstream speaker catalog")
    for filename, limit in ((MODEL, 100_000_000), (MODEL + ".json", 1_048_576), ("MODEL_CARD", 16_384)):
        relative = DIRECTORY + filename
        record = catalog["files"][relative]
        hashes = [("md5", record["md5_digest"])]
        if filename == MODEL:
            hashes.append(("sha256", MODEL_SHA256))
        fetch(voice / filename, relative, limit, hashes, record["size_bytes"])
    config = json.loads((voice / (MODEL + ".json")).read_text(encoding="utf-8"))
    if config["num_speakers"] != 125 or config["audio"]["sample_rate"] != 22050 or config["espeak"]["voice"] != "fr":
        raise RuntimeError("Unexpected French MLS model properties")
    if not set(SPEAKERS).issubset(config["speaker_id_map"].values()):
        raise RuntimeError("Missing selected model speaker")
    manifest = voice / "manifest.json"
    manifest.write_text(json.dumps({"schema": 1, "pack": "liberty-muses-fr-mls-medium-v1",
                                    "speakers": SPEAKERS}, indent=2) + "\n", encoding="utf-8")
    fetch(voice / "UPSTREAM_README.md", "README.md", 128_000)
    (voice / "Lisez-moi.txt").write_text(
        "LIBERTY MUSES — pack de qualification français v1\n\n"
        "Dans Réglages locaux MUSES, cliquez sur Importer le pack et choisissez manifest.json. "
        "Conservez les fichiers ONNX et JSON ensemble dans un emplacement permanent. "
        "Sélectionnez un exécutable Piper 1.4.2 installé séparément puis Enregistrer.\n"
        "Piper n’est pas inclus dans ce pack. Les cinq locuteurs sont des candidats à l’écoute, "
        "pas des voix dont l’intelligibilité humaine a déjà été approuvée.\n\n"
        + "\n".join(f"{name} : locuteur {num}" for name, num in zip(IDENTITIES, SPEAKERS))
        + f"\n\nModèle original non modifié : {REPO}{DIRECTORY}{MODEL}\n"
        "Auteur/distribution : Rhasspy / Michael Hansen ; voir MODEL_CARD et UPSTREAM_README.md.\n"
        "Jeu de données : Multilingual LibriSpeech (MLS), OpenSLR 94, CC BY 4.0 : "
        "https://www.openslr.org/94/ ; https://creativecommons.org/licenses/by/4.0/\n"
        "Moteur externe : https://github.com/OHF-Voice/piper1-gpl\n",
        encoding="utf-8")
    (audio / "Ecoute-qualification.txt").write_text(
        "QUALIFICATION PHYSIQUE — à effectuer par un auditeur francophone.\n\n"
        "Écoutez les cinq WAV au même volume, d’abord sans lire reference.txt. "
        "Pour chaque voix, retranscrivez les mots compris, puis comparez à la référence. "
        "Notez les erreurs, les syllabes déformées et les pauses. Notez la naturalité de 1 à 5. "
        "Objectif proposé : tous les termes techniques compris, au moins 95 % des mots corrects, "
        "aucune saturation audible et une note de naturalité de 4/5 minimum pour chacune des cinq voix.\n"
        "Répétez dans le DAW en sortie de l’interface physique, avec lecture d’un projet et arrêt de la voix. "
        "Ce dossier contient des rendus PCM natifs, pas une mesure de la sortie physique ni un score d’écoute.\n",
        encoding="utf-8")
    subprocess.run([str(python), "-m", "pip", "freeze"], check=True)
    with Path(os.environ["GITHUB_ENV"]).open("a", encoding="utf-8") as file:
        file.write(f"LIBERTY_MUSES_PIPER_EXE={piper}\n")
        file.write(f"LIBERTY_MUSES_PIPER_MANIFEST={manifest}\n")
        file.write(f"LIBERTY_MUSES_PIPER_AUDIO={audio}\n")
    print("Piper QA runtime, pinned French MLS model, five speaker IDs and listening package prepared.")

if __name__ == "__main__":
    main()
