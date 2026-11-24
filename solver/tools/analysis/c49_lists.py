#!/usr/bin/env python3
"""C49, step 1 (23 Nov): the paper's instance lists, drawn from the MaxSAT Lib's metadata. No solver runs.

    python3 -I tools/analysis/c49_lists.py draw     # the lists, from the metadata and C35's census
    python3 -I tools/analysis/c49_lists.py local    # which chosen instances are on disk, by their hashes
    python3 -I tools/analysis/c49_lists.py unpack   # the chosen files from the collection's zips (data/fetch_collection.sh)
    python3 -I tools/analysis/c49_lists.py report   # counts per list, group and kind; what is on disk

The user, 23 Nov: "We should maybe select a sample of already solved instances such that the different classes are
represented, and focus on unsolved instances where we can ideally show our solver's worth", then "Yes, start with the
C49 lists" (PLAN.md, C49). The instances are those of C35's census: the exact (until 2022: complete) tracks of 2019 to
2026, per family and kind (unweighted or weighted), 158 families and 5,802 instances in four groups
(tools/analysis/c35_census.py, results/c35_census.csv). The lists:
  solved    up to 3 solved instances (an optimal cost in meta.db) of each family, drawn at random;
  frontier  every open instance (no optimal cost) of the families of groups A to C (long soft clauses);
  control   one open instance, drawn at random, of each family of group D that has open instances.
The rule reads the metadata only, structure and status, never a solver's result. Each family's draw has its own seeded
generator (SEED, the list, the kind and the family), so it does not depend on the other families.

An instance is named by its hash in the metadata: GBD's hash, the MD5 of the file's numbers (the tokens of digits and
'-' outside comment and 'p' lines) joined by single spaces, the file as distributed (with the hard clauses' top weight).
It matches the files on disk of generalized-ising, set-covering, frb and drmx-atmostk (checked 23 Nov); the files on
disk of kbtree and maxclique are other versions of their instances (no match).

The instances not on disk come from the evaluations' collection on Zenodo (record 21283148, version 2026; its
meta.db and base.db are ours by MD5), whose zips (data/fetch_collection.sh, data/mse/collection/) hold one normalized
WCNF file per instance, `<hash>.wcnf.xz`. `unpack` takes the chosen files out of each zip that passed its MD5 check
(the "ok" and "present" lines of data/mse/collection/download.log) into data/mse/collection/files/; the zip's CRC
checks each file. A collection file is indexed by its name: its normalized form differs from the file as distributed
(no top weight), so its own GBD hash differs where it has hard clauses.

Rows go to results/c49_lists.csv, the seed, the inputs' checksums and the counts to results/c49_lists.json, the
index of the files on disk to results/c49_local.csv.
"""
import argparse
import csv
import gzip
import hashlib
import json
import lzma
import random
import re
import sqlite3
import sys
import zipfile
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c35_census as C  # noqa: E402

SOLVER = HERE.parents[1]
DATA = SOLVER.parent / "data"
META = DATA / "mse" / "metadata"
RES = SOLVER / "results"
CENSUS = RES / "c35_census.csv"
OUT = RES / "c49_lists.csv"
OUT_JSON = RES / "c49_lists.json"
LOCAL = RES / "c49_local.csv"
COLL = DATA / "mse" / "collection"
COLL_FILES = COLL / "files"
SEED = 1
SOLVED_PER_FAMILY = 3
FIELDS = ["list", "group", "kind", "family", "hash", "status", "optimal_cost", "best_known_cost", "submitted_in",
          "tracks", "variables", "hard", "soft", "file"]
TOK = re.compile(rb"[0-9-]+")


def md5_file(p):
    h = hashlib.md5()
    with open(p, "rb") as fh:
        for b in iter(lambda: fh.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def gbd_hash(path):
    """The metadata's hash of a WCNF file (plain, .gz or .xz)."""
    op = gzip.open if path.suffix == ".gz" else lzma.open if path.suffix == ".xz" else open
    h, first = hashlib.md5(), True
    with op(path, "rb") as fh:
        for ln in fh:
            s = ln.lstrip()
            if s[:1] in (b"c", b"p"):
                continue
            t = TOK.findall(ln)
            if not t:
                continue
            h.update((b"" if first else b" ") + b" ".join(t))
            first = False
    return h.hexdigest()


def instances():
    """{(family, kind): [instance]} for the census's instances, with the same filters as c35_census.py."""
    meta = sqlite3.connect(META / "meta.db")
    base = sqlite3.connect(META / "base.db")
    tracks = {}
    for h, t in meta.execute("select hash, value from used_in"):
        if C.track_ok(t):
            tracks.setdefault(h, set()).add(t)
    info = {r[0]: r[1:] for r in meta.execute(
        "select hash, family, optimal_cost, best_known_cost, submitted_in from features")}
    fams = {}
    for h, ts in tracks.items():
        r = base.execute("select variables, h_clauses, s_clauses, s_cls1, s_cls2 from features where hash=?",
                         (h,)).fetchone()
        if not r or any(x in (None, "empty", "") for x in r):
            continue
        v, hc, sc = (float(x) for x in r[:3])
        if v <= 0 or sc <= 0:
            continue
        fam, opt, best, sub = info.get(h, ("unknown", "unknown", "unknown", "unknown"))
        for kind in {t.rsplit("-", 1)[1] for t in ts}:
            fams.setdefault((fam, kind), []).append(dict(
                hash=h, status="open" if opt == "unknown" else "solved", optimal_cost=opt, best_known_cost=best,
                submitted_in=sub, tracks=";".join(sorted(t for t in ts if t.endswith(kind))),
                variables=int(v), hard=int(hc), soft=int(sc)))
    return fams


def load_local():
    idx = {}
    if LOCAL.exists():
        for r in csv.DictReader(open(LOCAL)):
            idx.setdefault(r["hash"], r["path"])
    return idx


def write_lists(rows):
    with open(OUT, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=FIELDS)
        w.writeheader()
        w.writerows(rows)


def do_draw(a):
    fams = instances()
    census = list(csv.DictReader(open(CENSUS)))
    local = load_local()
    rows, bad = [], []
    for c in census:
        key = (c["family"], c["kind"])
        xs = sorted(fams.get(key, []), key=lambda x: x["hash"])
        if len(xs) != int(c["instances"]) or sum(x["status"] == "open" for x in xs) != int(c["open"]):
            bad.append(key)
            continue
        solved = [x for x in xs if x["status"] == "solved"]
        opened = [x for x in xs if x["status"] == "open"]
        chosen = [("solved", x) for x in random.Random(f"{SEED}:solved:{c['kind']}:{c['family']}").sample(
            solved, min(SOLVED_PER_FAMILY, len(solved)))]
        if c["group"] in "ABC":
            chosen += [("frontier", x) for x in opened]
        elif opened:
            chosen.append(("control", random.Random(f"{SEED}:control:{c['kind']}:{c['family']}").choice(opened)))
        for lst, x in chosen:
            rows.append(dict(list=lst, group=c["group"], kind=c["kind"], family=c["family"], **x,
                             file=local.get(x["hash"], "")))
    if bad:
        sys.exit(f"the metadata no longer gives the census's counts for {bad}")
    write_lists(rows)
    counts = Counter(r["list"] for r in rows)
    json.dump(dict(seed=SEED, solved_per_family=SOLVED_PER_FAMILY, rows=len(rows), counts=dict(counts),
                   inputs={"meta.db": md5_file(META / "meta.db"), "base.db": md5_file(META / "base.db"),
                           "c35_census.csv": md5_file(CENSUS)}),
              open(OUT_JSON, "w"), indent=1)
    print(f"{len(rows)} rows: " + ", ".join(f"{k} {v}" for k, v in sorted(counts.items())) + f" -> {OUT}")
    return 0


def do_local(a):
    files = {}
    for p in sorted((DATA / "mse").glob("*/**/*")):
        if not p.is_file() or "metadata" in p.parts or not re.search(r"\.(wcnf|cnf)(\.gz|\.xz)?$", p.name):
            continue
        plain = p.with_suffix("") if p.suffix in (".gz", ".xz") else p
        if plain != p and plain.exists():
            continue  # the unpacked copy is read instead
        files[p] = None
    rows = []
    for i, p in enumerate(files, 1):
        h = p.name.split(".", 1)[0] if COLL_FILES in p.parents else gbd_hash(p)
        rows.append(dict(hash=h, path=str(p.relative_to(SOLVER.parent)), bytes=p.stat().st_size))
        if i % 200 == 0:
            print(f"  {i}/{len(files)}", flush=True)
    with open(LOCAL, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=["hash", "path", "bytes"])
        w.writeheader()
        w.writerows(rows)
    print(f"{len(rows)} files hashed -> {LOCAL}")
    if OUT.exists():
        local = load_local()
        lists = list(csv.DictReader(open(OUT)))
        for r in lists:
            r["file"] = local.get(r["hash"], "")
        write_lists(lists)
        print(f"{sum(bool(r['file']) for r in lists)} of {len(lists)} chosen instances are on disk")
    return 0


def do_unpack(a):
    log = (COLL / "download.log").read_text() if (COLL / "download.log").exists() else ""
    checked = sorted({ln.split()[1] for ln in log.splitlines() if ln.split()[:1] in (["ok"], ["present"])})
    lists = list(csv.DictReader(open(OUT)))
    want = {r["hash"] for r in lists if not r["file"]}
    COLL_FILES.mkdir(parents=True, exist_ok=True)
    got = 0
    for name in checked:
        with zipfile.ZipFile(COLL / name) as z:
            for m in z.infolist():
                h = m.filename.split("/")[-1].split(".", 1)[0]
                if h in want and not (COLL_FILES / f"{h}.wcnf.xz").exists():
                    with z.open(m) as src, open(COLL_FILES / f"{h}.wcnf.xz.part", "wb") as dst:
                        for b in iter(lambda: src.read(1 << 20), b""):
                            dst.write(b)
                    (COLL_FILES / f"{h}.wcnf.xz.part").rename(COLL_FILES / f"{h}.wcnf.xz")
                    got += 1
    have = {p.name.split(".", 1)[0]: p for p in COLL_FILES.glob("*.wcnf.xz")}
    for r in lists:
        if not r["file"] and r["hash"] in have:
            r["file"] = str(have[r["hash"]].relative_to(SOLVER.parent))
    write_lists(lists)
    print(f"{len(checked)} zips checked, {got} files unpacked; {sum(bool(r['file']) for r in lists)} of {len(lists)} "
          f"chosen instances on disk")
    return 0


def do_report(a):
    rows = list(csv.DictReader(open(OUT)))
    print("| list | group | kind | families | instances | on disk |")
    print("|---|---|---|---:|---:|---:|")
    for lst in ("solved", "frontier", "control"):
        for g in "ABCD":
            for kind in ("unweighted", "weighted"):
                rs = [r for r in rows if r["list"] == lst and r["group"] == g and r["kind"] == kind]
                if rs:
                    print(f"| {lst} | {g} | {kind} | {len({r['family'] for r in rs})} | {len(rs)} | "
                          f"{sum(bool(r['file']) for r in rs)} |")
    print(f"\nall: {len(rows)} instances, {sum(bool(r['file']) for r in rows)} on disk; "
          f"families to fetch: {len({(r['family'], r['kind']) for r in rows if not r['file']})}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    for name in ("draw", "local", "unpack", "report"):
        sub.add_parser(name)
    a = ap.parse_args(argv[1:])
    return {"draw": do_draw, "local": do_local, "unpack": do_unpack, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
