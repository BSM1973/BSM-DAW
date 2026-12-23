#!/usr/bin/env python3
"""Build the portable MUSES speech helper and model inside the native DAW package."""
from pathlib import Path
import argparse
import hashlib
import http.client
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import time
import urllib.error
import urllib.request
import wave

PIPER_VERSION = "1.9.2"
PIPER_SOURCE_REVISION = "d38c23a6bfcd8f35341a01f44136883a622402bd"
ESPEAK_SOURCE_REVISION = "724808c5a83f9ef95fdd0db886ba7ba537ff224a"
PYINSTALLER_VERSION = "6.17.0"
# Same inference dependencies as the successful preceding native MUSES QA.
RUNTIME_LOCK = (
    "piper-tts==1.9.2", "onnxruntime==1.32.0", "numpy==2.4.6",
    "flatbuffers==26.12.11", "packaging==26.4", "pathvalidate==3.3.1",
    "protobuf==7.37.1",
)
# Immutable catalog. MLS is rejected; these models remain candidates until the
# independent native speech gate passes all five identities on both platforms.
REVISION = "f91ed70ea42ea6cd64ed84e69e1d005dade0b9d7"
REPO = f"https://huggingface.co/rhasspy/piper-voices/resolve/{REVISION}/"
VOICE_MAP = (
    ("LUMA", "fr_FR-siwis-medium", 0, 22050),
    ("PULSE", "fr_FR-tiny-voca", 1, 24000),
    ("ARIA", "fr_FR-upmc-medium", 0, 22050),
    ("ATLAS", "fr_FR-upmc-medium", 1, 22050),
    ("NEXUS", "fr_FR-tom-medium", 0, 44100),
)

MODEL_SHA256 = {
    "fr_FR-siwis-medium": "b1d946fd68d0347155fa59bce0a018924abbef3c1561181db45ca463d83963ef",
    "fr_FR-upmc-medium": "5fb1f33170653efe62f5d209d7c89743c5402e24e6010cb0b66cd39ec836e315",
    "fr_FR-gilles-low": "5cd711846720e261c2a176f6924c198a7424d0a75dd4b0a5357a5fb9cb739285",
    "fr_FR-tom-medium": "bf65074ccdeeeeaa832e75edb1c0a513c01c9a972bdf085ff8a6e71ea234fd41",
}

def checked_download(url, path, limit, hashes=(), exact_size=None, timeout=90):
    """Retry transient network failures, never accept unverified model bytes."""
    if not url.startswith("https://"):
        raise RuntimeError("HTTPS required")
    partial = path.with_name(path.name + ".part")
    for attempt in range(4):
        try:
            digests = {name: hashlib.new(name) for name, _ in hashes}
            count = 0
            with urllib.request.urlopen(url, timeout=timeout) as response, partial.open("wb") as file:
                while chunk := response.read(1024 * 1024):
                    count += len(chunk)
                    if count > limit:
                        raise RuntimeError(f"Oversized download: {url}")
                    for digest in digests.values():
                        digest.update(chunk)
                    file.write(chunk)
            # A truncated transport may return EOF without raising an error.
            if not count or (exact_size is not None and count < exact_size):
                raise http.client.IncompleteRead(b"", (exact_size or 1) - count)
            if exact_size is not None and count != exact_size:
                raise RuntimeError(f"Incorrect pinned size: {url}")
            for name, expected in hashes:
                if digests[name].hexdigest() != expected:
                    raise RuntimeError(f"Incorrect pinned {name}: {url}")
            partial.replace(path)
            return
        except urllib.error.HTTPError as error:
            if error.code not in (408, 429, 500, 502, 503, 504) or attempt == 3:
                raise
            print(f"Transient HTTP {error.code}, download retry {attempt+1}/3: {url}", flush=True)
        except (urllib.error.URLError, TimeoutError, ConnectionError, http.client.IncompleteRead) as error:
            if attempt == 3:
                raise
            print(f"Transient download error ({type(error).__name__}), retry {attempt+1}/3: {url}", flush=True)
        finally:
            partial.unlink(missing_ok=True)
        time.sleep(5 * (2 ** attempt))

def fetch(path, relative, limit, hashes=(), exact_size=None):
    checked_download(REPO + relative, path, limit, hashes, exact_size, timeout=90)

def run(args, **kwargs):
    return subprocess.run([str(x) for x in args], check=True, **kwargs)

def download_https(url, path, limit, sha256=None):
    hashes = (("sha256", sha256),) if sha256 else ()
    checked_download(url, path, limit, hashes, timeout=120)

def archive_git_source(root, source, name, url, revision):
    """Fetch the exact public upstream commit and nested source dependencies."""
    checkout = root / (name + "-source")
    run(["git", "init", checkout], timeout=30)
    run(["git", "-C", checkout, "remote", "add", "origin", url], timeout=30)
    run(["git", "-C", checkout, "fetch", "--depth", "1", "origin", revision], timeout=180)
    run(["git", "-C", checkout, "checkout", "--detach", "FETCH_HEAD"], timeout=60)
    actual = run(["git", "-C", checkout, "rev-parse", "HEAD"], capture_output=True, text=True, timeout=30).stdout.strip()
    if actual != revision:
        raise RuntimeError(f"Incorrect source revision: {name}")
    run(["git", "-C", checkout, "submodule", "update", "--init", "--recursive", "--depth", "1"], timeout=180)
    with tarfile.open(source / f"{name}-{revision}.tar.gz", "w:gz") as archive:
        archive.add(checkout, arcname=f"{name}-{revision}",
                    filter=lambda member: None if ".git" in Path(member.name).parts else member)
    return checkout

def espeak_revision_from_recipe(text):
    match = re.search(r'GIT_REPOSITORY\s+"?https://github\.com/espeak-ng/espeak-ng(?:\.git)?"?[\s\S]{0,256}?GIT_TAG\s+"?([0-9a-f]{40})\b', text)
    if not match:
        raise RuntimeError("Cannot identify the matching eSpeak source revision in the official Piper recipe")
    return match.group(1)

def install_source_notices(python, root, notices):
    # Keep the independent GPL speech program replaceable. Ship its matching
    # published source, eSpeak's exact source (with submodules), build recipe
    # and dependency notices alongside the binary; no linkage to Liberty.
    notices.mkdir(parents=True, exist_ok=True)
    source = notices / "source"
    source.mkdir()
    metadata = root / "piper-pypi.json"
    download_https(f"https://pypi.org/pypi/piper-tts/{PIPER_VERSION}/json", metadata, 4_000_000)
    release = json.loads(metadata.read_text(encoding="utf-8"))
    entry = next(x for x in release["urls"] if x["packagetype"] == "sdist")
    sdist = source / f"piper_tts-{PIPER_VERSION}.tar.gz"
    download_https(entry["url"], sdist, 100_000_000, entry["digests"]["sha256"])
    # The published PyPI sdist need not contain the top-level CMake recipe.
    # The official release tag v1.9.2 resolves to this immutable Git commit.
    # Verify its recipe against the locked eSpeak revision, ship both exact
    # source trees and retain the original checked PyPI sdist.
    piper = archive_git_source(root, source, "piper-upstream",
                               "https://github.com/OHF-Voice/piper1-gpl.git", PIPER_SOURCE_REVISION)
    recipe = piper / "CMakeLists.txt"
    commit = espeak_revision_from_recipe(recipe.read_text(encoding="utf-8"))
    if commit != ESPEAK_SOURCE_REVISION:
        raise RuntimeError("Piper source recipe disagrees with locked eSpeak revision")
    shutil.copy2(recipe, source / "Piper-v1.9.2-CMakeLists.txt")
    archive_git_source(root, source, "espeak-ng", "https://github.com/espeak-ng/espeak-ng.git", commit)
    shutil.copy2(Path(__file__), source / Path(__file__).name)
    shutil.copy2(root / "muses_voice_entry.py", source / "muses_voice_entry.py")
    packages = run([python, "-m", "pip", "freeze"], capture_output=True, text=True, timeout=30).stdout
    (notices / "requirements-built.txt").write_text(packages, encoding="utf-8")
    (notices / "README.txt").write_text(
        "Independent MUSES speech executable: Piper 1.9.2 (GPL-3.0-or-later).\n"
        "The program is invoked as a separate process with standard CLI arguments and PCM WAV files.\n"
        "Matching Piper source and eSpeak source are in source/, with the helper entry point and build recipe.\n"
        "Piper: https://github.com/OHF-Voice/piper1-gpl ; eSpeak: https://github.com/espeak-ng/espeak-ng\n"
        f"Piper revision: {PIPER_SOURCE_REVISION}\n"
        f"eSpeak revision: {commit}\n"
        "Other notices are copied from installed distributions. The original model card is in voices/.\n",
        encoding="utf-8")
    run([python, "-c", '''
import importlib.metadata as md
from pathlib import Path
import shutil, sys
dest = Path(sys.argv[1])
for dist in md.distributions():
    name = dist.metadata.get("Name", "unknown")
    for item in dist.files or []:
        parts = [p.lower() for p in item.parts]
        filename = parts[-1]
        if filename.startswith(("license", "copying", "notice", "copyright")) or "licenses" in parts:
            path = Path(dist.locate_file(item))
            if path.is_file():
                relative = Path(*item.parts) if ".." not in item.parts else Path(path.name)
                out = dest / name / relative
                out.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(path, out)
''', notices / "dependencies"], timeout=60)
    download_https(f"https://raw.githubusercontent.com/python/cpython/v{platform.python_version()}/LICENSE",
                   notices / "PYTHON-LICENSE.txt", 500_000)

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--app", type=Path, required=True, help="Path to actual Liberty executable")
    parser.add_argument("--listening", action="store_true", help="Export native QA evidence on the next smoke test")
    args = parser.parse_args()
    app = args.app.resolve(strict=True)
    if sys.platform == "darwin" and platform.machine() != "arm64":
        raise RuntimeError("MUSES macOS package requires native ARM64 Python")
    if os.name == "nt" and platform.machine().lower() not in ("amd64", "x86_64"):
        raise RuntimeError("MUSES Windows package requires x64 Python")
    destination = (app.parent.parent / "Resources" if sys.platform == "darwin" else app.parent) / "MusesVoice"
    if destination.exists():
        raise RuntimeError(f"Refusing to overwrite an existing package: {destination}")
    root = Path(os.environ["RUNNER_TEMP"]) / "liberty-piper-qa"
    # All downloads and Python tooling are build-time only.
    root.mkdir(parents=True, exist_ok=True)
    stage = root / "MusesVoice"
    voice = stage / "voices"
    audio = root / "Ecoute"
    voice.mkdir(parents=True, exist_ok=False)
    audio.mkdir(parents=True, exist_ok=True)
    env_dir = root / "venv"
    run([sys.executable, "-m", "venv", env_dir], timeout=90)
    scripts = env_dir / ("Scripts" if os.name == "nt" else "bin")
    python = scripts / ("python.exe" if os.name == "nt" else "python")
    run([python, "-m", "pip", "install", "--only-binary=:all:", *RUNTIME_LOCK,
         f"pyinstaller=={PYINSTALLER_VERSION}"], timeout=300)
    # The independent helper uses the already-qualified upstream CLI.
    entry = root / "muses_voice_entry.py"
    shutil.copy2(Path(__file__).with_name("MusesVoiceEntry.py"), entry)
    tiny_source = "https://raw.githubusercontent.com/DanielSuncost/tiny-voca-fr/4cc26ab23d934e3d33796eb06bf11f23f4c9ab34/"
    download_https(tiny_source + "src/tiny_voca/text.py", root / "tiny_frontend.py", 1_000_000)
    pyinstaller = [python, "-m", "PyInstaller", "--noconfirm", "--clean", "--onedir",
                   "--name", "MusesVoice", "--distpath", root / "dist", "--workpath", root / "work",
                   "--specpath", root, "--collect-all", "piper_tts", "--collect-all", "onnxruntime"]
    if sys.platform == "darwin":
        pyinstaller += ["--target-architecture", "arm64"]
    run([*pyinstaller, entry], timeout=420)
    shutil.move(str(root / "dist" / "MusesVoice"), str(stage / "runtime"))
    install_source_notices(python, root, stage / "Notices")
    shutil.copy2(root / "tiny_frontend.py", stage / "Notices" / "source" / "tiny_frontend.py")
    download_https(tiny_source + "LICENSE", stage / "Notices" / "tiny-voca-LICENSE.txt", 100_000)
    # Companion hashes and sizes from the same immutable upstream catalog.
    catalog_file = root / "voices.json"
    fetch(catalog_file, "voices.json", 4_000_000)
    catalog = json.loads(catalog_file.read_text(encoding="utf-8"))
    models = {}
    for identity, key, speaker, rate in VOICE_MAP:
        if key == "fr_FR-tiny-voca":
            base = "https://huggingface.co/DanielSuncost/tiny-voca-fr/resolve/d64bedcddfbe06f6d7f74f127fef29499a58e0c0/"
            download_https(base+"onnx/model.onnx", voice/(key+".onnx"), 100_000_000,
                           "698249cf63768ecd6011d9ddc4137ed16b4d2856a3bc3ba1ab7e1e4e153fc727")
            meta = voice/(key+".onnx.json")
            download_https(base+"onnx/model.json", meta, 1_048_576)
            config = json.loads(meta.read_text(encoding="utf-8"))
            if list(config["voices"]) != ["FR_F1", "FR_M1"] or speaker != 1 or rate != 24000:
                raise RuntimeError("Unexpected alternative French ONNX catalog")
            config.update(engine="tiny-voca-fr-onnx", language={"code":"fr_FR"},
                          espeak={"voice":"fr"}, num_speakers=2, audio={"sample_rate":24000})
            meta.write_text(json.dumps(config,ensure_ascii=False,indent=2),encoding="utf-8")
            download_https(base+"README.md", voice/(key+"-MODEL_CARD.txt"), 128_000)
            models[key]=config
            continue
        record = catalog[key]
        if record["language"]["code"]!="fr_FR" or not 0<=speaker<record["num_speakers"]:
            raise RuntimeError(f"Unexpected French catalog entry: {key}")
        if key in models:
            continue
        model_name=key+".onnx"
        model_dir=f"fr/fr_FR/{record['name']}/{record['quality']}/"
        for filename, limit in ((model_name, 100_000_000), (model_name+".json", 1_048_576), ("MODEL_CARD", 16_384)):
            relative=model_dir+filename
            info=record["files"][relative]
            target=voice/(key+"-MODEL_CARD.txt" if filename=="MODEL_CARD" else filename)
            hashes=[("md5",info["md5_digest"])]
            if filename==model_name: hashes.append(("sha256",MODEL_SHA256[key]))
            fetch(target,relative,limit,hashes,info["size_bytes"])
        config=json.loads((voice/(model_name+".json")).read_text(encoding="utf-8"))
        if config["num_speakers"]!=record["num_speakers"] or config["audio"]["sample_rate"]!=rate or config["espeak"]["voice"] not in ("fr","fr-fr","fr_FR"):
            raise RuntimeError(f"Invalid French model properties: {key}")
        models[key]=config
    manifest = voice/"manifest.json"
    manifest.write_text(json.dumps({"schema":2,"pack":"liberty-muses-fr-multimodel-v2","voices":[
        {"identity":identity,"model":key+".onnx","speaker":speaker,"sample_rate":rate}
        for identity,key,speaker,rate in VOICE_MAP]},indent=2)+"\n",encoding="utf-8")
    shutil.copy2(manifest,audio/"voice-manifest.json")
    fetch(voice/"UPSTREAM_README.md","README.md",128_000)
    (voice/"Lisez-moi.txt").write_text(
        "LIBERTY MUSES — pack français multimodèle v2 (qualification privée)\n\n"
        "Chaque modèle conserve sa carte originale et ses références de licence. "
        "Ne séparez pas ces fichiers du paquet MusesVoice. "
        "PULSE : modèle français Tiny-Voca ONNX, locuteur FR_M1 ; qualification native requise. NEXUS : profil stable, bruit nul. "
        "La validation technique ne vaut pas validation physique ou autorisation de distribution commerciale.\n\n"
        +"\n".join(f"{name} : {key}, locuteur {num}, {rate} Hz" for name,key,num,rate in VOICE_MAP)
        +f"\n\nRévision originale : {REPO}\n"
        "Voir les cartes de modèles et notices pour les attributions et conditions distinctes.\n"
        "Moteur autonome inclus : https://github.com/OHF-Voice/piper1-gpl\n",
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
    # Prove the packaged runtime has no dependency on the builder venv.
    shutil.rmtree(env_dir)
    # Move the entire dependency tree to its final installation-relative path
    # before running any qualification. No Python/Piper from PATH is used.
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.move(str(stage), str(destination))
    helper = destination / "runtime" / ("MusesVoice.exe" if os.name == "nt" else "MusesVoice")
    installed_model = destination / "voices" / (VOICE_MAP[0][1]+".onnx")
    local_env = os.environ.copy()
    local_env.pop("PYTHONHOME", None)
    local_env.pop("PYTHONPATH", None)
    local_env["PYTHONNOUSERSITE"] = "1"
    local_env["PATH"] = str(Path(os.environ["SystemRoot"]) / "System32") if os.name == "nt" else "/usr/bin:/bin"
    help_result = run([helper, "--help"], cwd=audio, env=local_env, capture_output=True, timeout=45)
    for option in (b"--input-file", b"--length-scale", b"--speaker", b"--sentence-silence"):
        if option not in help_result.stdout:
            raise RuntimeError(f"Incompatible standalone helper: {option}")
    phrase = root / "Texte français.txt"
    phrase.write_text("Bonjour, la synthèse intégrée fonctionne.", encoding="utf-8")
    probe = root / "probe.wav"
    run([helper, "-m", installed_model, "-f", probe, "--input-file", phrase, "--length-scale", "1.0", "--sentence-silence", "0.18"],
        cwd=audio, env=local_env, timeout=60)
    with wave.open(str(probe), "rb") as wav:
        if wav.getframerate() != 22050 or wav.getnframes() < 22050:
            raise RuntimeError("Integrated helper did not generate valid native PCM")
    # Exercise the new portable French branch before the native DAW suite.
    tiny_model = destination / "voices" / "fr_FR-tiny-voca.onnx"
    tiny_probe = root / "probe-tiny.wav"
    run([helper, "-m", tiny_model, "-f", tiny_probe, "--input-file", phrase,
         "--length-scale", "1.0", "--speaker", "1", "--sentence-silence", "0.18"],
        cwd=audio, env=local_env, timeout=60)
    with wave.open(str(tiny_probe), "rb") as wav:
        if wav.getframerate() != 24000 or wav.getnframes() < 24000:
            raise RuntimeError("Integrated alternative French helper did not generate valid native PCM")
    if os.environ.get("GITHUB_ENV"):
        with Path(os.environ["GITHUB_ENV"]).open("a", encoding="utf-8") as file:
            file.write("LIBERTY_MUSES_REQUIRE_BUNDLE=1\n")
            if args.listening:
                file.write(f"LIBERTY_MUSES_PIPER_AUDIO={audio}\n")
    print(f"MUSES embedded helper and candidate five-voice pack successfully probed: {destination}")

if __name__ == "__main__":
    main()
