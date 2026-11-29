#!/usr/bin/env python3
"""Compare two frozen MaxACDC builds/configurations on the same local inputs.

Example: python3 -I solver/tools/analysis/c53_compare.py --ref /tmp/before --candidate /tmp/after
    --out /tmp/c53-comparison --config p0 --mode both --repeat 3 --cpu 30 --wall 60

The output directory must be new. runs.csv has one row per process, pairs.csv one per
comparison; config.json identifies switches, inputs and builds, and logs/ contains stdout/stderr.
A timed solve also reports its preprocessing time. Search time uses user CPU minus the solver's
own preprocessing user CPU. The solver reports the latter to millisecond precision, so negative
differences smaller than one millisecond are recorded as zero. Larger discrepancies remain visible.
Equality checks use deterministic counters only on completed work.

Rebuild a combined table of the raw comparison directories:
    python3 -I solver/tools/analysis/c53_compare.py collect solver/results/raw/c53_general_28 --out solver/results/c53_general_runs.csv
"""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, str(Path(__file__).resolve().parent))
import c19_dev as D
from c53_fix import CONFIGS, config_flags


# Existing unweighted inputs. Coverage includes intact/rewritten non-unit soft definitions,
# inputs with only unit soft clauses, and a graph with no original hard clauses.
PANEL = {
    "reg4": "data/converted/data/generated/maxcut-reg4/maxcut-reg4_s3.mc.wcnf",
    **{name: f"data/mse/collection/files/{stem}.wcnf.xz" for name, stem in (
        ("program-disambiguation", "bd455c48d9b8cfd3addf543a847eded1"),
        ("tpr", "df62ff26ffd87d980fa08d17e27ac370"),
        ("oblique-decision-trees", "cec8d37d09ef7098b2ab993adc0cad2c"),
        ("packup", "9fc734d7baae62b1d3d4bac4e5255eae"),
        ("drmx-cryptogen", "f25d7efb6c2da42178173aad4888ee57"),
        ("optimizing-bdds", "797989a68d696c5cef459153fad5ca9a"),
        ("security-weakness-witnesses", "c8516bbef43076abd714a50af25ee87b"),
    )}
}
COUNTERS = ("conflicts", "decisions", "propagations")
STATE = ("clauses", "lits", "vars", "fixed", "elim", "equiv", "soft", "derived")


def digest_steps(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def search_seconds(delta):
    return 0.0 if -0.001 < delta < 0 else round(delta, 6)


def run_process(cmd, output, wall_limit, pass_fds=()):
    # wait4 attributes user/system CPU and peak RSS to this child even if the wall guard kills it.
    # Writing output directly to a file avoids pipe backpressure and holding large models in memory during solves.
    start = time.monotonic()
    hit = threading.Event()
    with output.open("wb") as log:
        proc = subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT, start_new_session=True, pass_fds=pass_fds)
        def expire():
            try:
                os.killpg(proc.pid, signal.SIGKILL)
                hit.set()
            except ProcessLookupError:
                pass
        guard = threading.Timer(wall_limit, expire)
        guard.start()
        try:
            _, status, usage = os.wait4(proc.pid, 0)
            proc.returncode = os.waitstatus_to_exitcode(status)
        finally:
            guard.cancel()
            guard.join()
            if proc.returncode is None:
                expire()
                proc.wait()
    return proc.returncode, hit.is_set(), usage, time.monotonic() - start


def observe(binary, flags, case, path, mode, seed, rep, role, sha, a):
    tag = f"{case}.{mode}.s{seed}.r{rep}.{role}"
    log = a.out / "logs" / (tag + ".txt")
    cmd = [str(binary), *flags, f"-cpu-lim={a.cpu}"]
    if mode == "prep":
        cmd.append("-acdc-prep-only")
    if seed != "d":
        cmd.append(f"-rnd-seed={seed}")
    # Main reads the last argument as the instance. Input materialization is outside the timer.
    code, wall_hit, ru, wall = run_process([*cmd, str(path)], log, a.wall)
    stdout = log.read_text(errors="replace")
    summary = re.findall(r"^c prep (\{.*\})$", stdout, re.M)
    prep = json.loads(summary[-1]) if summary else {}
    steps = prep.get("steps", [])
    end = steps[-1] if steps else {}
    fingerprints = re.findall(r"^c prep-identity ([a-fA-F0-9]+)$", stdout, re.M)
    audit = re.findall(r"^c prep-audit (.*)$", stdout, re.M)
    row = dict(case=case, mode=mode, seed=seed, repeat=rep, arm=role, sha=sha, status="", exit=code,
               cpu_user=round(ru.ru_utime, 6), cpu_sys=round(ru.ru_stime, 6), wall=round(wall, 5),
               rss_mib=round(ru.ru_maxrss / (2**20 if sys.platform == "darwin" else 1024), 2),
               prep=prep.get("total", ""), search="", optimum="", model_error="",
               steps_sha256=digest_steps([{k: v for k, v in s.items() if k != "cpu"} for s in steps]) if steps else "",
               formula_fingerprint=fingerprints[-1] if fingerprints else "", rounds=prep.get("rounds", ""),
               sweeps=prep.get("elim_sweeps", ""), full_sweeps=prep.get("elim_full", ""),
               audit=" | ".join(audit), log=str(log.relative_to(a.out)))
    row.update({k: end[k][-1] if k in end else "" for k in STATE})
    for k in COUNTERS:
        m = re.search(r"^c " + k + r"\s*:\s*(\d+)", stdout, re.M)
        row[k] = int(m[1]) if m else ""
    if wall_hit:
        row["status"] = "wall-limit"
    elif code == 0 and mode == "prep" and prep and "c acdc-prep-only: stopped" in stdout:
        row["status"] = "preprocessed"
    elif code == 30 and re.search(r"^s OPTIMUM FOUND$", stdout, re.M):
        row["model_error"] = D.check_model(str(path), stdout)
        costs = re.findall(r"^o (\d+)", stdout, re.M)
        row["optimum"] = int(costs[-1]) if costs else ""
        row["status"] = "bad-model" if row["model_error"] else "optimum"
    elif code == 20 and re.search(r"^s UNSATISFIABLE$", stdout, re.M):
        row["status"] = "unsat"
    elif code == -signal.SIGXCPU or (code == 1 and "INTERRUPTED" in stdout):
        row["status"] = "cpu-limit"
    else:
        row["status"] = "error"
    if mode == "solve" and prep and row["status"] in ("optimum", "unsat"):
        row["search"] = search_seconds(ru.ru_utime - prep["total"])
    return row


def compare(r, t):
    out = {k: r[k] for k in ("case", "mode", "seed", "repeat")}
    out.update(ref_status=r["status"], candidate_status=t["status"])
    def eq(keys):
        if any(r[k] == "" or t[k] == "" for k in keys):
            return ""
        return int(all(r[k] == t[k] for k in keys))
    out["same_steps"] = eq(["steps_sha256"])
    out["same_end_counts"] = eq(STATE)
    out["same_fingerprint"] = eq(["formula_fingerprint"])
    out["same_search_counts"] = ""
    out["same_answer"] = ""
    if r["status"] in ("optimum", "unsat") and t["status"] in ("optimum", "unsat"):
        out["same_answer"] = int((r["status"], r["optimum"]) == (t["status"], t["optimum"]))
        if r["mode"] == "solve":
            out["same_search_counts"] = eq(COUNTERS)
    return out


def collect():
    parser = argparse.ArgumentParser(description="Combine recorded comparisons; separate fuzz studies have their own tables.")
    parser.add_argument("raw", type=Path, help="parent of the comparison directories")
    parser.add_argument("--out", required=True, type=Path, help="destination CSV")
    parser.add_argument("--input-root", type=Path, default=D.REPO,
                        help="repository root recorded in manifests with absolute instance paths")
    args = parser.parse_args(sys.argv[2:])
    records, seen = [], set()
    for manifest in sorted(args.raw.glob("*/config.json")):
        study = manifest.parent
        spec = json.loads(manifest.read_text())
        if not isinstance(spec.get("inputs"), dict):  # e.g. a fuzz study using a generated input list
            continue
        with (study / "runs.csv").open(newline="") as source:
            for row in csv.DictReader(source):
                arm, case = row["arm"], row["case"]
                key = (study.name, case, row["mode"], row["seed"], row["repeat"], arm)
                if key in seen:
                    parser.error(f"duplicate run {key}")
                seen.add(key)
                flags, sha = spec["flags"], spec["build_sha"]
                if row["sha"] != (sha[arm] if isinstance(sha, dict) else sha):
                    parser.error(f"{key}: build hash differs from manifest")
                instance = Path(spec["inputs"][case])
                if instance.is_absolute():
                    try:
                        instance = instance.relative_to(args.input_root)
                    except ValueError:
                        parser.error(f"{key}: supply --input-root for {instance}")
                log = Path(row["log"])
                if log.is_absolute() or ".." in log.parts or not (study / log).is_file():
                    parser.error(f"{key}: missing or external log {log}")
                if row.get("search"):
                    row["search"] = search_seconds(float(row["search"]))
                records.append(dict(study=study.name, instance=instance.as_posix(),
                                    flags=" ".join(flags[arm] if isinstance(flags, dict) else flags),
                                    cpu_limit=spec["cpu"], wall_limit=spec["wall"],
                                    identity_observer=spec.get("prep_identity", ""),
                                    **dict(row, log=(Path(study.name) / log).as_posix())))
    if not records:
        parser.error("no comparison runs found")
    fields = list(dict.fromkeys(k for r in records for k in r))
    records.sort(key=lambda r: (r["study"], r["case"], r["mode"], r["seed"], int(r["repeat"]), r["arm"]))
    with args.out.open("w", newline="") as out:
        writer = csv.DictWriter(out, fields, lineterminator="\n")
        writer.writeheader()
        writer.writerows(records)
    print(f"{len(records)} runs from {len({r['study'] for r in records})} studies in {args.out}")
    return 0


def main():
    if sys.argv[1:2] == ["collect"]:
        return collect()
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--ref", type=Path, required=True)
    p.add_argument("--candidate", type=Path, required=True)
    p.add_argument("--config", "--ref-config", choices=CONFIGS, default="p0")
    p.add_argument("--candidate-config", choices=CONFIGS)
    p.add_argument("--flag", action="append", default=[])
    p.add_argument("--candidate-flag", action="append", default=[])
    p.add_argument("--instance", action="append", default=[], metavar="NAME=PATH")
    p.add_argument("--mode", choices=["prep", "solve", "both"], default="prep")
    p.add_argument("--seeds", default="d", help="comma-separated seeds, d means solver default")
    p.add_argument("--repeat", type=int, default=1)
    p.add_argument("--jobs", type=int, default=1)
    p.add_argument("--cpu", type=int, default=30)
    p.add_argument("--wall", type=float, default=60)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--expect-identical", action="store_true", help="fail on differences in comparable completed steps, fingerprints, or search counters")
    a = p.parse_args()
    seeds = a.seeds.split(",")
    if (min(a.cpu, a.repeat, a.jobs, a.wall) <= 0 or len(set(seeds)) != len(seeds) or
            not all(s == "d" or s.isdecimal() for s in seeds)):
        p.error("use positive limits/counts and distinct nonnegative seeds or d")
    panel = {} if a.instance else dict(PANEL)
    for item in a.instance:
        name, sep, path = item.partition("=")
        if not sep or not re.fullmatch(r"[\w.-]+", name) or name in panel:
            p.error(f"expected a unique NAME=PATH, got {item}")
        panel[name] = path
    for path in panel.values():
        if not (D.REPO / path).is_file():
            p.error(f"local instance missing: {path}")
    if not all(x.is_file() and os.access(x, os.X_OK) for x in (a.ref, a.candidate)):
        p.error("both builds must exist and be executable")
    a.out = a.out.resolve()
    a.out.mkdir(parents=True, exist_ok=False)
    (a.out / "logs").mkdir()
    roles = ("ref", "candidate")
    modes = ("prep", "solve") if a.mode == "both" else (a.mode,)
    bad = False
    with tempfile.TemporaryDirectory(prefix="c53-compare-") as tmp:
        frozen = {role: Path(shutil.copy2(src, Path(tmp) / role)) for role, src in zip(roles, (a.ref, a.candidate))}
        flags = dict(ref=[*config_flags(frozen["ref"], a.config), *a.flag],
                     candidate=[*config_flags(frozen["candidate"], a.candidate_config or a.config), *a.flag, *a.candidate_flag])
        hashes = {role: D.sha(binary) for role, binary in frozen.items()}
        manifest = dict(inputs=panel, flags=flags, build_sha=hashes, cpu=a.cpu, wall=a.wall,
                        prep_identity=os.environ.get("MAXACDC_PREP_IDENTITY", ""),
                        mode=a.mode, seeds=seeds, repeat=a.repeat, jobs=a.jobs)
        (a.out / "config.json").write_text(json.dumps(manifest, indent=2) + "\n")
        lock = threading.Lock()
        def run_case(item):
            idx, (name, rel) = item
            source = D.REPO / rel
            if source.suffix == ".xz":
                path = Path(tmp) / (name + ".wcnf")
                with path.open("wb") as dest:
                    subprocess.run(["xz", "-dc", str(source)], stdout=dest, check=True)
            else:
                path = source
            errors = False
            for mode in modes:
                for j, seed in enumerate(seeds):
                    for rep in range(1, a.repeat+1):
                        results = {}
                        for role in (roles if (idx + rep - 1 + j) % 2 == 0 else reversed(roles)):
                            row = observe(frozen[role], flags[role], name, path, mode, seed, rep, role, hashes[role], a)
                            results[role] = row
                            with lock:
                                D.append(a.out / "runs.csv", [row], row.keys())
                        pair = compare(results["ref"], results["candidate"])
                        with lock:
                            D.append(a.out / "pairs.csv", [pair], pair.keys())
                            print(name, mode, seed, rep, pair["ref_status"], pair["candidate_status"],
                                  "same_steps", pair["same_steps"], flush=True)
                        if a.expect_identical and any(pair[k] == 0 for k in ("same_steps", "same_end_counts", "same_fingerprint", "same_search_counts")):
                            errors = True
                        errors |= (pair["same_answer"] == 0 or any(
                            r["status"] in ("bad-model", "error") for r in results.values()))
            return errors
        with ThreadPoolExecutor(max_workers=a.jobs) as pool:
            bad = any(list(pool.map(run_case, enumerate(panel.items()))))
    return int(bad)


if __name__ == "__main__":
    sys.exit(main())
