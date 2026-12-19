#!/usr/bin/env python3
"""Read-only evidence review for the v1 physical qualification kit.

Never issues MASTER APPROVAL. Text and hashes are operator-submitted evidence,
not an attestation of real hardware or of the machine running the executable.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path, PurePosixPath
import re
import sys
import zipfile

REVISION = "2b9b3da2541bfbc8d1b6bf441bebd71335836546"
ARTIFACTS = {
    "17306315956": ("macOS-arm64", "CoreAudio",
                    "87391479eacfcc7c14d2518f969149fdd4b9149dfe5971afd3a452af38e0d045",
                    "b5d452a8f327d60c2871f8187d41798d2c8ce77ff42be5d2c7e42788f8b171de"),
    "17306257583": ("Windows-x64", "ASIO",
                    "c95e22a768a067e61bff0fed095c5d8a048873b7410da1feb5272702028ab317",
                    "1a58ee5427259d9928116a491bdd9ed41ae3d2b902b8037c057b73126c05371f"),
}
MAC_INNER = "d316b5f537eb8b342b65124e27a57019cc544628d4d87416189f44aec8fe7569"
FILES = {"contexte.txt", "peripheriques.txt", "preflight.txt", "endurance.txt"}
RATES = {44100, 48000, 96000, 192000}
BUFFERS = {32, 64, 128, 256, 512, 1024}
MODES = {"sparse", "dense", "pdc"}
LIMIT = 1024 * 1024


class EvidenceError(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise EvidenceError(message)


def parse(text, context=False):
    lines = text.splitlines()
    data, statuses, progress = {}, [], []
    if not context:
        require(lines and lines[0] == "LIBERTY PHYSICAL AUDIO QUALIFICATION v1",
                "En-tête de rapport absent ou inconnu")
        lines = lines[1:]
    for line in lines:
        if not line.strip():
            continue
        if not context and line.startswith("progress_seconds="):
            match = re.fullmatch(r"progress_seconds=(\d+(?:\.\d+)?),rendered_frames=(\d+)", line)
            require(match is not None and statuses == ["PREPARING"] and data.get("measurement") == "STARTED",
                    "Progression invalide ou hors mesure")
            p = (float(match.group(1)), int(match.group(2)))
            require(not progress or (p[0] > progress[-1][0] and p[1] >= progress[-1][1]),
                    "Progression non monotone")
            progress.append(p)
            continue
        if context and "=" not in line:  # uname / sw_vers on Mac
            continue
        key, sep, value = line.partition("=")
        require(sep and re.fullmatch(r"[a-zA-Z_][a-zA-Z_0-9]*", key) is not None,
                "Ligne de rapport invalide")
        if not context and key == "status":
            statuses.append(value)
            continue
        require(key not in data, f"Champ dupliqué : {key}")
        data[key] = value
    return data, statuses, progress


def integer(data, key, minimum=0):
    raw = data.get(key, "")
    require(re.fullmatch(r"-?\d{1,20}", raw) is not None, f"Entier absent/invalide : {key}")
    value = int(raw)
    require(minimum <= value <= 2**63 - 1, f"Entier hors limites : {key}")
    return value


def number(data, key):
    raw = data.get(key, "")
    require(re.fullmatch(r"\d{1,20}(?:\.\d{1,12})?", raw) is not None,
            f"Nombre absent/invalide : {key}")
    value = float(raw)
    require(math.isfinite(value), f"Nombre non fini : {key}")
    return value


def value_is(data, key, expected):
    require(data.get(key) == expected, f"{key} : attendu {expected!r}, reçu {data.get(key)!r}")


def read_bundle(path):
    # No extraction, no arbitrary paths, no unbounded decompression.
    require(Path(path).stat().st_size <= 8 * LIMIT, "Archive trop grande")
    with zipfile.ZipFile(path) as archive:
        entries = archive.infolist()
        require(len(entries) <= 16, "Archive trop volumineuse (entrées)")
        selected = {}
        parents = set()
        for item in entries:
            name = PurePosixPath(item.filename)
            require(not name.is_absolute() and ".." not in name.parts and "\\" not in item.filename,
                    "Chemin d'archive interdit")
            if item.is_dir():
                require(len(name.parts) == 1, "Dossier inattendu")
                continue
            require(name.name in FILES and len(name.parts) in (1, 2),
                    "Fichier d'archive inattendu")
            require(name.name not in selected and item.file_size <= LIMIT,
                    "Fichier dupliqué ou trop grand")
            parents.add(name.parent)
            with archive.open(item) as handle:
                raw = handle.read(LIMIT + 1)
            require(len(raw) <= LIMIT, "Fichier trop grand")
            selected[name.name] = raw.decode("utf-8-sig")
        require(len(parents) == 1, "Rapports provenant de dossiers différents")
        require(FILES == selected.keys(), "Préflight, endurance, contexte ou inventaire absent")
        return selected


def review_measurement(text, backend, seconds):
    data, statuses, progress = parse(text)
    require(statuses == ["PREPARING", "CALLBACK_PASS"],
            "Mesure échouée, interrompue, XRUN inconnu ou status terminal ambigu : " + str(statuses))
    for key, expected in {
        "revision_label_unverified": REVISION, "backend": backend, "measurement": "STARTED",
        "reason": "", "continuous_signal": "yes", "physical_loopback": "NOT_MEASURED",
        "listening_review": "REQUIRED", "master_approval": "NOT_GRANTED",
    }.items():
        value_is(data, key, expected)
    rate = integer(data, "requested_rate")
    frames = integer(data, "requested_frames")
    lanes = integer(data, "lanes")
    mode = data.get("mode")
    require(rate in RATES and frames in BUFFERS and lanes in {32, 64, 128} and mode in MODES,
            "Configuration hors périmètre")
    require(integer(data, "requested_seconds") == seconds, "Durée cible incorrecte")
    require(number(data, "actual_rate") == rate and integer(data, "actual_frames") == frames,
            "Paramètres réellement négociés différents")
    output = data.get("requested_output", "")
    require(output and data.get("actual_output") == output, "Périphérique différent ou absent")
    require(data.get("cpu") and data.get("os"), "CPU/système absent")
    require(integer(data, "output_channels") == 2 and integer(data, "input_channels") == 0,
            "Configuration de canaux incorrecte")
    require(integer(data, "active_fixture_lanes") == (4 if mode == "sparse" else lanes),
            "Fixture incompatible avec le scénario")
    integer(data, "reported_output_latency_samples")
    wall = number(data, "wall_seconds")
    rendered = integer(data, "rendered_frames", 1)
    require(seconds <= wall <= seconds + 6 and rendered >= seconds * rate, "Durée ou trames insuffisantes/incohérentes")
    require(abs(number(data, "rendered_seconds") - rendered / rate) <= .001,
            "Durée PCM incohérente")
    blocks = integer(data, "callback_blocks", 1)
    budget = integer(data, "callback_budget_ns", 1)
    elapsed = integer(data, "callback_elapsed_ns", 1)
    require(budget == blocks * (1_000_000_000 * frames // rate),
            "Budget total incompatible avec les callbacks")
    require(abs(budget / 1e9 - rendered / rate) <= 1, "Budget callback incohérent")
    avg = number(data, "callback_average_percent")
    peak = number(data, "callback_peak_percent")
    require(abs(avg - (100 * elapsed / budget)) <= .0001 and avg <= peak + .01 and peak <= 100,
            "Pourcentages callback incohérents")
    for key in ("callback_overruns", "oversized_callbacks", "native_xrun_delta", "known_xruns_before_gap"):
        require(integer(data, key) == 0, f"Incident temps réel : {key}")
    require(integer(data, "native_xrun_start") == integer(data, "native_xrun_end"),
            "Compteur natif XRUN absent ou discontinu")
    require(number(data, "peak_left") > .001 and number(data, "peak_right") > .001,
            "Signal interne non démontré")
    latency = integer(data, "pdc_latency_samples")
    fallbacks = integer(data, "pdc_fallbacks")
    if mode == "pdc":
        require(latency == 37 and fallbacks == 0, "Compensation PDC invalide")
    require(progress and progress[0][0] <= 2 and wall - progress[-1][0] <= 62,
            "Journal de progression absent ou tronqué")
    require(all(b[0] - a[0] <= 62 for a, b in zip(progress, progress[1:])),
            "Journal de progression discontinu")
    require(progress[-1][0] <= wall and progress[-1][1] <= rendered,
            "Journal de progression dépasse le bilan")
    return (rate, frames, lanes, mode, output, data["os"], data["cpu"]), avg, peak


def review_bundle(path):
    evidence = read_bundle(path)
    context, _, _ = parse(evidence["contexte.txt"], context=True)
    artifact = context.get("artifact_id")
    require(artifact in ARTIFACTS, "Artefact de référence inconnu")
    platform, backend, binary, outer = ARTIFACTS[artifact]
    for key, expected in {
        "revision_label": REVISION, "binary_sha256": binary, "artifact_outer_sha256": outer,
        "launcher_exit_code": "0", "observation_ecoute": "non", "master_approval": "NOT_GRANTED",
    }.items():
        value_is(context, key, expected)
    if platform == "macOS-arm64":
        value_is(context, "inner_zip_sha256", MAC_INNER)
        require("arm64" in evidence["contexte.txt"].splitlines(), "Architecture Mac non documentée")
    before, _, _ = review_measurement(evidence["preflight.txt"], backend, 10)
    after, avg, peak = review_measurement(evidence["endurance.txt"], backend, 3600)
    require(before == after, "Configuration/machine différente entre préflight et endurance")
    rate, frames, lanes, mode, output, os_name, cpu = after
    require(f"backend={backend} | output={output}" in evidence["peripheriques.txt"].splitlines(),
            "Périphérique absent de l'inventaire")
    require(not any(term in output.casefold() for term in ("bluetooth", "virtual", "virtuel", "blackhole", "loopback")),
            "Sortie non physique ou suspecte")
    return dict(platform=platform, rate=rate, frames=frames, lanes=lanes, mode=mode,
                output=output, os=os_name, cpu=cpu, average_percent=avg, peak_percent=peak,
                evidence_sha256=hashlib.sha256(Path(path).read_bytes()).hexdigest())


# Proposed minimum callback review, NOT a certification. Other rates, larger
# sessions, real project/plugin/transport tests and loopback remain manual.
REQUIRED = {(p[0], 48000, frames, 32, mode) for p in ARTIFACTS.values()
            for frames in (32, 64) for mode in MODES}


def cell(row):
    return tuple(row[k] for k in ("platform", "rate", "frames", "lanes", "mode"))


def audit(paths):
    valid, rejected = [], []
    seen = set()
    for path in paths:
        try:
            row = review_bundle(path)
            require(row["evidence_sha256"] not in seen, "Archive répétée")
            seen.add(row["evidence_sha256"])
            valid.append(row)
        except (EvidenceError, OSError, UnicodeError, zipfile.BadZipFile, RuntimeError, OverflowError) as error:
            rejected.append({"file": str(path), "reason": str(error)})
    missing = sorted(REQUIRED - {cell(r) for r in valid})
    conflicts = []
    for platform in sorted({p[0] for p in REQUIRED}):
        rigs = {(r["output"], r["os"], r["cpu"]) for r in valid
                if r["platform"] == platform and cell(r) in REQUIRED}
        if len(rigs) > 1:
            conflicts.append(platform)
    return dict(revision=REVISION, accepted=valid, rejected=rejected, missing=missing,
                configuration_conflicts=conflicts,
                gate="REVIEW_READY" if not rejected and not missing and not conflicts else "NOT_READY",
                master_approval="NOT_GRANTED", physical_attestation="OPERATOR_EVIDENCE_ONLY",
                manual_review=["Interface/driver identity and physical observation",
                               "Real project, transport, third-party plugins and high-density sessions",
                               "Additional supported rates/buffers and physical loopback latency",
                               "Baseline comparison, platform and release approval"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reports", nargs="*", type=Path)
    args = parser.parse_args()
    result = audit(args.reports)
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 17 if result["rejected"] or result["configuration_conflicts"] else 18 if result["missing"] else 0


if __name__ == "__main__":
    sys.exit(main())
