"""Synthetic reports ONLY; never distribute or record as hardware evidence."""
import importlib.util
import itertools
from pathlib import Path
import tempfile
import unittest
import zipfile

spec = importlib.util.spec_from_file_location(
    "gate", Path(__file__).resolve().parents[1] / "Scripts" / "physical_qualification_gate.py")
gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gate)


def report(backend, output, rate, frames, lanes, mode, seconds):
    rendered = seconds * rate
    blocks = (rendered + frames - 1) // frames
    budget = blocks * (1_000_000_000 * frames // rate)
    progress = "".join(f"progress_seconds={i + .25:.3f},rendered_frames={int((i + .25)*rate)}\n"
                       for i in range(0, seconds, 60))
    return f"""LIBERTY PHYSICAL AUDIO QUALIFICATION v1
status=PREPARING
revision_label_unverified={gate.REVISION}
os=SYNTHETIC TEST OS
cpu=SYNTHETIC TEST CPU
backend={backend}
requested_output={output}
requested_rate={rate}
requested_frames={frames}
lanes={lanes}
mode={mode}
requested_seconds={seconds}
actual_output={output}
actual_rate={rate}.00
actual_frames={frames}
output_channels=2
input_channels=0
reported_output_latency_samples=32
active_fixture_lanes={4 if mode == "sparse" else lanes}
measurement=STARTED
{progress}status=CALLBACK_PASS
reason=
wall_seconds={seconds}.250
rendered_frames={rendered}
rendered_seconds={seconds}.000
callback_blocks={blocks}
callback_budget_ns={budget}
callback_elapsed_ns={budget // 4}
callback_average_percent=25.0000
callback_peak_percent=50.0000
callback_overruns=0
oversized_callbacks=0
native_xrun_start=10
native_xrun_end=10
native_xrun_delta=0
known_xruns_before_gap=0
peak_left=0.050000
peak_right=0.050000
continuous_signal=yes
pdc_latency_samples={37 if mode == "pdc" else 0}
pdc_fallbacks=0
physical_loopback=NOT_MEASURED
listening_review=REQUIRED
master_approval=NOT_GRANTED
"""


def bundle(artifact="17306315956", rate=48000, frames=32, lanes=32, mode="sparse"):
    platform, backend, binary, outer = gate.ARTIFACTS[artifact]
    output = "SYNTHETIC Studio 1824C"
    ctx = f"""revision_label={gate.REVISION}
artifact_id={artifact}
binary_sha256={binary}
artifact_outer_sha256={outer}
observation_ecoute=non
launcher_exit_code=0
master_approval=NOT_GRANTED
"""
    if platform == "macOS-arm64":
        ctx += f"inner_zip_sha256={gate.MAC_INNER}\narm64\nProductName: macOS\n"
    else:
        ctx += "os=SYNTHETIC TEST OS\n"
    return {"contexte.txt": ctx,
            "peripheriques.txt": f"LIBERTY PHYSICAL OUTPUT DEVICES\nbackend={backend} | output={output}\n",
            "preflight.txt": report(backend, output, rate, frames, lanes, mode, 10),
            "endurance.txt": report(backend, output, rate, frames, lanes, mode, 3600)}


class GateTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.next = itertools.count()

    def archive(self, files=None, prefix="Liberty-Qualification-SYNTHETIC/"):
        path = self.root / f"synthetic-{next(self.next)}.zip"
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
            for name, value in (bundle() if files is None else files).items():
                z.writestr(prefix + name, value)
        return path

    def reject(self, files):
        result = gate.audit([self.archive(files)])
        self.assertEqual(result["gate"], "NOT_READY")
        self.assertEqual(len(result["rejected"]), 1, result)
        self.assertFalse(result["accepted"])

    def test_single_success_does_not_clear_matrix(self):
        result = gate.audit([self.archive()])
        self.assertEqual(len(result["accepted"]), 1)
        self.assertEqual(len(result["missing"]), 11)
        self.assertEqual(result["master_approval"], "NOT_GRANTED")

    def test_complete_matrix_remains_review_only(self):
        paths = [self.archive(bundle(a, frames=f, mode=m), prefix="" if a == "17306257583" else "report/")
                 for a in gate.ARTIFACTS for f in (32, 64) for m in sorted(gate.MODES)]
        result = gate.audit(paths)
        self.assertEqual(result["gate"], "REVIEW_READY", result)
        self.assertEqual(len(result["accepted"]), 12)
        self.assertEqual(result["master_approval"], "NOT_GRANTED")
        self.assertTrue(result["manual_review"])

    def test_inconsistent_rig(self):
        files = bundle(frames=64)
        for k in ("preflight.txt", "endurance.txt"):
            files[k] = files[k].replace("SYNTHETIC TEST CPU", "OTHER SYNTHETIC CPU")
        result = gate.audit([self.archive(), self.archive(files)])
        self.assertEqual(result["configuration_conflicts"], ["macOS-arm64"])
        self.assertEqual(result["gate"], "NOT_READY")

    def test_empty_matrix(self):
        result = gate.audit([])
        self.assertEqual(len(result["missing"]), 12)
        self.assertEqual(result["gate"], "NOT_READY")

    def test_report_rejections(self):
        substitutions = [
            ("status=CALLBACK_PASS", "status=INCOMPLETE_DRIVER_XRUN"),
            ("status=CALLBACK_PASS", "status=ABORTED"),
            ("status=CALLBACK_PASS", "status=FAIL"),
            ("status=CALLBACK_PASS", ""),
            ("status=CALLBACK_PASS", "status=FAIL\nstatus=CALLBACK_PASS"),
            ("revision_label_unverified=", "revision_label_different="),
            ("actual_frames=32", "actual_frames=64"),
            ("actual_rate=48000.00", "actual_rate=44100.00"),
            ("wall_seconds=3600.250", "wall_seconds=3599.999"),
            ("rendered_frames=172800000", "rendered_frames=172799999"),
            ("callback_overruns=0", "callback_overruns=1"),
            ("oversized_callbacks=0", "oversized_callbacks=1"),
            ("native_xrun_start=10", "native_xrun_start=-1"),
            ("native_xrun_end=10", "native_xrun_end=11"),
            ("native_xrun_delta=0", "native_xrun_delta=-1"),
            ("known_xruns_before_gap=0", "known_xruns_before_gap=1"),
            ("continuous_signal=yes", "continuous_signal=no"),
            ("peak_right=0.050000", "peak_right=0.000000"),
            ("callback_average_percent=25.0000", "callback_average_percent=NaN"),
            ("callback_peak_percent=50.0000", "callback_peak_percent=101.0000"),
            ("callback_blocks=5400000", "callback_blocks=1"),
            ("master_approval=NOT_GRANTED", "master_approval=APPROVED"),
            ("actual_output=SYNTHETIC Studio 1824C", "actual_output=Other"),
            ("lanes=32", "lanes=32\nlanes=32"),
            ("measurement=STARTED", "measurement=PREPARING"),
        ]
        for former, latter in substitutions:
            with self.subTest(former=former, latter=latter):
                files = bundle()
                self.assertIn(former, files["endurance.txt"])
                files["endurance.txt"] = files["endurance.txt"].replace(former, latter, 1)
                self.reject(files)

    def test_context_rejections(self):
        for old, new in [("observation_ecoute=non", "observation_ecoute=incertain"),
                         ("observation_ecoute=non", "observation_ecoute=oui"),
                         ("launcher_exit_code=0", "launcher_exit_code=18"),
                         ("binary_sha256=", "binary_unknown="),
                         ("artifact_id=17306315956", "artifact_id=999"),
                         ("arm64\n", "x86_64\n")]:
            with self.subTest(new=new):
                files = bundle()
                files["contexte.txt"] = files["contexte.txt"].replace(old, new)
                self.reject(files)

    def test_pdc_rejections(self):
        for old, new in [("pdc_latency_samples=37", "pdc_latency_samples=0"),
                         ("pdc_fallbacks=0", "pdc_fallbacks=1")]:
            files = bundle(mode="pdc")
            files["endurance.txt"] = files["endurance.txt"].replace(old, new)
            self.reject(files)

    def test_missing_and_mixed_reports(self):
        files = bundle()
        del files["endurance.txt"]
        self.reject(files)
        files = bundle()
        files["endurance.txt"] = bundle(frames=64)["endurance.txt"]
        self.reject(files)
        files = bundle()
        files["peripheriques.txt"] = "No device"
        self.reject(files)

    def test_progress_truncation(self):
        files = bundle()
        files["endurance.txt"] = "\n".join(line for line in files["endurance.txt"].splitlines()
                                             if not line.startswith("progress_seconds=1800"))
        # A missing minute is deliberately rejected by the continuity rule.
        self.reject(files)

    def test_duplicate_archive(self):
        path = self.archive()
        result = gate.audit([path, path])
        self.assertEqual(len(result["accepted"]), 1)
        self.assertEqual(len(result["rejected"]), 1)

    def test_path_traversal_and_extra_file(self):
        files = bundle()
        files["../endurance.txt"] = files["endurance.txt"]
        self.reject(files)
        files = bundle()
        files["not-expected.txt"] = "no"
        self.reject(files)

    def test_bom_crlf_windows(self):
        files = bundle("17306257583")
        files["contexte.txt"] = "\ufeff" + files["contexte.txt"].replace("\n", "\r\n")
        result = gate.audit([self.archive(files, prefix="")])
        self.assertEqual(len(result["accepted"]), 1, result)

    def test_other_rate_and_density_valid_but_not_target_cell(self):
        result = gate.audit([self.archive(bundle(rate=44100, frames=128, lanes=128, mode="dense"))])
        self.assertEqual(len(result["accepted"]), 1, result)
        self.assertEqual(len(result["missing"]), 12)


if __name__ == "__main__":
    unittest.main(verbosity=2)
