import csv
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


ANALYSIS = Path(__file__).resolve().parents[1] / "analysis"
sys.path.insert(0, str(ANALYSIS))
import warm_selector as model


def row(digest, family, arm, elapsed, reads=1, candidates=1, limit=20, prefix_match="yes"):
    record = dict(hash=digest, family=family, arm=arm, status="optimum" if elapsed is not None else "wall-limit",
                  verified_model="yes" if elapsed is not None else "", optimum="1" if elapsed is not None else "",
                  wall_s=str(elapsed if elapsed is not None else limit), wall_limit_s=str(limit),
                  common_prefix_s="1", suffix_wall_s=str((elapsed if elapsed is not None else limit) - 1),
                  checkpoint_fingerprint="opaque", prefix_match=prefix_match, binary_sha256="version",
                  checkpoint_conflict_threshold="0", raw_dir="run" + str(limit))
    record.update({"checkpoint_" + key: "0" for key in model.COUNTERS})
    record.update(checkpoint_reads=str(reads), checkpoint_candidates=str(candidates))
    return record


def write_csv(path, rows):
    with path.open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=rows[0])
        writer.writeheader()
        writer.writerows(rows)


class WarmSelectorTests(unittest.TestCase):
    def test_csv_fitter_and_sealed_family_evaluation(self):
        roster, rows = [], []
        for family in range(5):
            for reads in (1, 100):
                fam = f"family{family}"
                digest = f"{fam}_{reads}"
                roster.append(dict(hash=digest, family=fam, role="development" if family < 4 else "held-out"))
                rows += [row(digest, fam, "stay", 10, reads), row(digest, fam, "activate", 15 if reads == 1 else 5, reads)]
        with tempfile.TemporaryDirectory() as tmp:
            roster_path, data_path = Path(tmp) / "roster.csv", Path(tmp) / "comparison.csv"
            write_csv(roster_path, roster)
            write_csv(data_path, rows)
            args = [sys.executable, str(ANALYSIS / "warm_selector.py"), "--roster", str(roster_path), str(data_path)]
            sealed = json.loads(subprocess.check_output(args))
            self.assertNotIn("held_out_known_targets_only", sealed)
            result = json.loads(subprocess.check_output(args + ["--evaluate-held-out"]))
            self.assertEqual(result["tree"], sealed["tree"])
            self.assertEqual(result["selected_max_depth"], 1)
            self.assertEqual(result["tree"]["counter"], "reads")
            self.assertEqual(result["held_out_known_targets_only"]["selector"]["mean_par2_s"], 7.5)
            self.assertEqual(result["held_out_known_targets_only"]["selector"]["faster_over_10pct"], 1)

    def test_ineligible_and_censored(self):
        roster, rows = [], []
        fixtures = [
            ("full-one", 3, None, 3600, 1, "yes"),
            ("full-both", None, None, 3600, 1, "yes"),
            ("short-one", 3, None, 20, 1, "yes"),
            ("short-both", None, None, 20, 1, "yes"),
            ("zero", 6, 2, 20, 0, "yes"),
            ("early", 2, 2, 20, 0, "unreached"),
            ("mismatch-timeout", 2, None, 20, 1, "censored"),
        ]
        for digest, stay, act, limit, n, prefix in fixtures:
            roster.append(dict(hash=digest, family=digest, role="development"))
            rows += [row(digest, digest, arm, t, candidates=n, limit=limit, prefix_match=prefix)
                     for arm, t in (("stay", stay), ("activate", act))]
        data, counts = model.observations(roster, rows, ["development"])
        cases = data["development"]
        self.assertEqual([c.gain for c in cases], [3 - 7200, 0, 4, 0])
        self.assertEqual(counts["development"], dict(roster=7, known_target=4, eligible_known_target=2,
                         censored_target=2, zero_candidates=1, no_checkpoint=1, censored_prefix=1))
        self.assertEqual(model.predict({"action": "activate"}, cases[2]), "stay")
        self.assertEqual(model.predict({"action": "activate"}, cases[3]), "stay")
        self.assertEqual(model.select(cases)[0]["action"], "stay")

    def test_family_support_and_leave_best_family_out(self):
        a = model.Case("a", {}, 11, 1)
        b = model.Case("b", {}, 1, 2)
        c = model.Case("c", {}, 1, 2)
        self.assertEqual(model.leaf([a] * 30 + [b, c])["action"], "stay")
        self.assertEqual(model.leaf([a, model.Case("b", {}, 3, 1)])["action"], "stay")

    def test_extended_checkpoint_schema_and_missing_evaluations(self):
        roster, rows = [], []
        for family in range(4):
            for binary in (0, 1):
                fam = f"family{family}"
                digest = f"{fam}_{binary}"
                roster.append(dict(hash=digest, family=fam, role="development"))
                for arm, elapsed in (("stay", 10), ("activate", 5 if binary else 15)):
                    r = row(digest, fam, arm, elapsed)
                    r.update({f"checkpoint_{key}": "0" for key in model.OPEN})
                    r.update(checkpoint_input_vars="10", checkpoint_open_samples="4", checkpoint_open_unknown="4",
                             checkpoint_input_hard_widths=json.dumps([0, 0, binary, 1 - binary] + [0] * 7),
                             checkpoint_input_soft_widths=json.dumps([0, 2, 1] + [0] * 8),
                             activation_seconds="999", filename=fam)
                    rows.append(r)
        data, _ = model.observations(roster, rows, ["development"])
        cases = data["development"]
        self.assertEqual(model.select(cases)[0]["counter"], "hard_binary_fraction")
        fields = cases[0].counters
        self.assertEqual(set(fields), model.MODEL_FEATURES)
        self.assertEqual(fields["clauses_per_variable"], 0.4)
        self.assertEqual(fields["soft_unit_fraction"], 2 / 3)
        self.assertEqual(fields["open_unknown_fraction"], 1)
        self.assertIsNone(fields["open_unit_fraction"])
        self.assertNotIn("filename", fields)
        self.assertNotIn("activation_seconds", fields)
        branch = {"counter": "open_unit_fraction", "le": 0.5,
                  "left": {"action": "activate"}, "right": {"action": "stay"}}
        self.assertEqual(model.predict(branch, cases[0]), "stay")
        rows[0]["checkpoint_open_checked"] = "8"
        with self.assertRaisesRegex(ValueError, "checkpoint mismatch"):
            model.observations(roster, rows, ["development"])
        rows[1]["checkpoint_open_checked"] = "8"
        fields = model.checkpoint_features(rows[0], rows[1])
        self.assertEqual(fields["open_unit_fraction"], 0.0)
        self.assertEqual(model.predict(branch, model.Case("f", fields, 10, 5)), "activate")

        # Even a short, double-censored pair lacking the new counters keeps the earlier schema.
        roster.append(dict(hash="old", family="archive", role="development"))
        rows.extend(row("old", "archive", arm, None) for arm in ("stay", "activate"))
        legacy, _ = model.observations(roster, rows, ["development"])
        self.assertEqual(tuple(legacy["development"][0].counters), model.COUNTERS)
        self.assertEqual(model.select(legacy["development"])[0], {"action": "stay"})
        roster[-1]["role"] = "held-out"
        sealed, _ = model.observations(roster, rows, ["development", "held-out"])
        self.assertEqual(model.select(sealed["development"])[0]["counter"], "hard_binary_fraction")

    def test_long_pair_replaces_censored_short_pair_as_a_unit(self):
        roster = [dict(hash="i", family="f", role="development")]
        rows = [row("i", "f", arm, elapsed, limit=limit) for arm, elapsed, limit in
                (("stay", None, 20), ("activate", None, 20), ("stay", 350, 3600), ("activate", 400, 3600))]
        data, counts = model.observations(roster, rows, ["development"])
        self.assertEqual([c.gain for c in data["development"]], [-50])
        self.assertEqual(counts["development"]["censored_target"], 0)
        with self.assertRaisesRegex(ValueError, "missing paired"):
            model.observations(roster, rows[:-1], ["development"])


if __name__ == "__main__":
    unittest.main()
