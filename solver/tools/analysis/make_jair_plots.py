#!/usr/bin/env python3
"""Generate the Appendix B.1 pgfplots figures from raw MSE 2026 result CSVs.

Usage:
    python3 solver/tools/analysis/make_jair_plots.py --out figures [--compile]
"""

import argparse
import csv
import subprocess
from collections import defaultdict
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
RESULTS_DIR = REPO_ROOT / "solver" / "results"

PREAMBLE = r"""\documentclass[border=4pt]{standalone}
\usepackage{libertine}
\usepackage[libertine]{newtxmath}
\usepackage{pgfplots}
\usepgfplotslibrary{groupplots}
\pgfplotsset{compat=1.18}
\definecolor{cBlue}{HTML}{1F5A99}
\definecolor{cTeal}{HTML}{0E8A7D}
\definecolor{cOrange}{HTML}{D95F02}
\definecolor{cRed}{HTML}{C62828}
\definecolor{cGray}{HTML}{555555}
\definecolor{cLight}{HTML}{EBF3FA}
\begin{document}
"""


def load_track(res_path: Path, man_path: Path, acdc_cfg: str):
    man = {}
    with man_path.open() as f:
        for r in csv.DictReader(f):
            man[int(r["idx"])] = r
    rows = defaultdict(dict)
    with res_path.open() as f:
        for r in csv.DictReader(f):
            rows[int(r["idx"])][r["config"]] = r
    data = []
    for idx, m in sorted(man.items()):
        nv = int(m["variables"])
        ns = int(m["s_clauses"])
        if nv > 0 and 100 * ns < nv:
            continue
        pa = rows[idx]["plain"]
        ac = rows[idx][acdc_cfg]
        ps = pa["status"] in ("OPT", "UNSAT")
        as_ = ac["status"] in ("OPT", "UNSAT")
        pt = float(pa["cpu_s"]) if ps else 3600.0
        at = float(ac["cpu_s"]) if as_ else 3600.0
        data.append({
            "idx": idx,
            "family": m["family"],
            "p_solved": ps,
            "a_solved": as_,
            "pt": min(pt, 3600.0),
            "at": min(at, 3600.0),
        })
    return data


def make_scatter_coords(data, hl_fam: str, lo: float = 0.05):
    other, hl = [], []
    for d in data:
        if not d["p_solved"] and not d["a_solved"]:
            continue
        x = 5200.0 if not d["p_solved"] else max(d["pt"], lo)
        y = 5200.0 if not d["a_solved"] else max(d["at"], lo)
        pt_str = f"({x:.4f},{y:.4f})"
        if d["family"] == hl_fam:
            hl.append(pt_str)
        else:
            other.append(pt_str)
    return len(other) + len(hl), "\n".join(other), "\n".join(hl)


def make_paired_data(data, min_max_t: float = 1.0):
    sub = [
        d for d in data
        if (d["p_solved"] or d["a_solved"]) and max(d["pt"], d["at"]) >= min_max_t
    ]
    sub.sort(key=lambda d: (0 if d["p_solved"] else 1, d["pt"], d["at"]))
    base_pts, acdc_win_pts, acdc_loss_pts, win_segs, loss_segs = [], [], [], [], []
    wins = losses = 0
    for i, d in enumerate(sub, 1):
        pb = 4800.0 if not d["p_solved"] else max(d["pt"], 0.05)
        pa = 4800.0 if not d["a_solved"] else max(d["at"], 0.05)
        base_pts.append(f"({i},{pb:.4f})")
        if pa < pb * 0.99:
            wins += 1
            acdc_win_pts.append(f"({i},{pa:.4f})")
            win_segs.append(
                f"\\draw[cTeal!70, line width=0.55pt] (axis cs:{i},{pb:.4f}) -- (axis cs:{i},{pa:.4f});"
            )
        elif pa > pb * 1.01:
            losses += 1
            acdc_loss_pts.append(f"({i},{pa:.4f})")
            loss_segs.append(
                f"\\draw[cRed!75, line width=0.55pt] (axis cs:{i},{pb:.4f}) -- (axis cs:{i},{pa:.4f});"
            )
        else:
            acdc_win_pts.append(f"({i},{pa:.4f})")
    return (
        len(sub),
        wins,
        losses,
        "\n".join(base_pts),
        "\n".join(acdc_win_pts),
        "\n".join(acdc_loss_pts),
        "\n".join(win_segs),
        "\n".join(loss_segs),
    )


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", type=Path, default=Path("figures"), help="Output directory")
    ap.add_argument("--compile", action="store_true", help="Run pdflatex to generate vector PDFs")
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)

    unw = load_track(
        RESULTS_DIR / "mse2026_unweighted_3600s.csv",
        RESULTS_DIR / "mse2026_unweighted_manifest.csv",
        "maxacdc",
    )
    wt = load_track(
        RESULTS_DIR / "mse2026_weighted_3600s_dual.csv",
        RESULTS_DIR / "mse2026_weighted_manifest.csv",
        "wmaxacdc",
    )

    u_n, u_other, u_hl = make_scatter_coords(unw, "planning-hplus")
    w_n, w_other, w_hl = make_scatter_coords(wt, "maximum-colorful-subtree")

    scatter_tex = PREAMBLE + rf"""
\begin{{tikzpicture}}
\begin{{groupplot}}[
  group style={{group size=2 by 1, horizontal sep=1.5cm}},
  width=7.1cm, height=7.1cm,
  xmode=log, ymode=log,
  xmin=0.04, xmax=6500,
  ymin=0.04, ymax=6500,
  xtick={{0.1, 1, 10, 100, 1000, 5200}},
  xticklabels={{$0.1$, $1$, $10$, $10^2$, $10^3$, TO}},
  ytick={{0.1, 1, 10, 100, 1000, 5200}},
  yticklabels={{$0.1$, $1$, $10$, $10^2$, $10^3$, TO}},
  tick label style={{font=\footnotesize}},
  label style={{font=\small}},
  title style={{font=\small\bfseries, yshift=2pt}},
  grid=major,
  grid style={{dashed, gray!22}},
  legend style={{font=\scriptsize, fill=white, fill opacity=0.9, draw=gray!50, cells={{anchor=west}}}},
]
\nextgroupplot[
  title={{Exact Unweighted {{\normalfont(Qualified, {u_n} solved)}}}},
  xlabel={{\textsc{{MaxCDCL}} CPU time (s)}},
  ylabel={{\textsc{{MaxACDC}} CPU time (s)}},
  legend pos=north west,
]
\fill[cLight, fill opacity=0.65] (axis cs:0.04,0.04) -- (axis cs:6500,0.04) -- (axis cs:6500,6500) -- cycle;
\draw[gray!65, densely dotted, line width=0.7pt] (axis cs:3600,0.04) -- (axis cs:3600,6500);
\draw[gray!65, densely dotted, line width=0.7pt] (axis cs:0.04,3600) -- (axis cs:6500,3600);
\addplot[black!75, line width=0.75pt, domain=0.04:3600, forget plot] {{x}};
\addplot[gray!60, dashed, line width=0.55pt, domain=0.4:3600, forget plot] {{x/10}};
\addplot[gray!60, dashed, line width=0.55pt, domain=4:3600, forget plot] {{x/100}};
\addplot[gray!50, dashed, line width=0.55pt, domain=0.04:360, forget plot] {{10*x}};
\node[font=\tiny, gray!80, rotate=45] at (axis cs:750,52) {{$10\times$ faster}};
\node[font=\tiny, gray!80, rotate=45] at (axis cs:1000,6.8) {{$100\times$ faster}};
\node[font=\scriptsize, cBlue!85!black, fill=cLight, fill opacity=0.88, text opacity=1, inner sep=1.5pt, anchor=east] at (axis cs:3200,0.085) {{\textsc{{MaxACDC}} faster (10 TO)}};
\node[font=\scriptsize, gray!80, anchor=west] at (axis cs:0.06,240) {{Base faster (1 TO)}};
\addplot[only marks, mark=*, mark size=1.5pt, cBlue, fill opacity=0.72, draw opacity=0.85] coordinates {{
{u_other}
}};
\addlegendentry{{Other families}}
\addplot[only marks, mark=diamond*, mark size=2.4pt, cOrange, draw=cOrange!60!black, line width=0.4pt] coordinates {{
{u_hl}
}};
\addlegendentry{{\emph{{planning-hplus}}}}

\nextgroupplot[
  title={{Exact Weighted {{\normalfont(Qualified, {w_n} solved)}}}},
  xlabel={{\textsc{{WMaxCDCL}} CPU time (s)}},
  ylabel={{\textsc{{WMaxACDC}} CPU time (s)}},
  legend pos=north west,
]
\fill[cLight, fill opacity=0.65] (axis cs:0.04,0.04) -- (axis cs:6500,0.04) -- (axis cs:6500,6500) -- cycle;
\draw[gray!65, densely dotted, line width=0.7pt] (axis cs:3600,0.04) -- (axis cs:3600,6500);
\draw[gray!65, densely dotted, line width=0.7pt] (axis cs:0.04,3600) -- (axis cs:6500,3600);
\addplot[black!75, line width=0.75pt, domain=0.04:3600, forget plot] {{x}};
\addplot[gray!60, dashed, line width=0.55pt, domain=0.4:3600, forget plot] {{x/10}};
\addplot[gray!60, dashed, line width=0.55pt, domain=4:3600, forget plot] {{x/100}};
\addplot[gray!50, dashed, line width=0.55pt, domain=0.04:360, forget plot] {{10*x}};
\node[font=\tiny, gray!80, rotate=45] at (axis cs:750,52) {{$10\times$ faster}};
\node[font=\tiny, gray!80, rotate=45] at (axis cs:1000,6.8) {{$100\times$ faster}};
\node[font=\scriptsize, cBlue!85!black, fill=cLight, fill opacity=0.88, text opacity=1, inner sep=1.5pt, anchor=east] at (axis cs:3200,0.085) {{\textsc{{WMaxACDC}} faster (1 TO)}};
\node[font=\scriptsize, gray!80, anchor=west] at (axis cs:0.06,240) {{Base faster (0 TO)}};
\addplot[only marks, mark=*, mark size=1.5pt, cBlue, fill opacity=0.72, draw opacity=0.85] coordinates {{
{w_other}
}};
\addlegendentry{{Other families}}
\addplot[only marks, mark=diamond*, mark size=2.4pt, cOrange, draw=cOrange!60!black, line width=0.4pt] coordinates {{
{w_hl}
}};
\addlegendentry{{\emph{{maximum-colorful-subtree}}}}
\end{{groupplot}}
\end{{tikzpicture}}
\end{{document}}
"""

    un, uw, ul, u_bp, u_aw, u_al, u_ws, u_ls = make_paired_data(unw, 1.0)
    wn, ww, wl, w_bp, w_aw, w_al, w_ws, w_ls = make_paired_data(wt, 1.0)

    paired_tex = PREAMBLE + rf"""
\begin{{tikzpicture}}
\begin{{groupplot}}[
  group style={{group size=2 by 1, horizontal sep=1.4cm}},
  width=7.4cm, height=6.0cm,
  ymode=log,
  ymin=0.04, ymax=6500,
  ytick={{0.1, 1, 10, 100, 1000, 4800}},
  yticklabels={{$0.1$, $1$, $10$, $10^2$, $10^3$, TO}},
  tick label style={{font=\footnotesize}},
  label style={{font=\small}},
  title style={{font=\small\bfseries, yshift=2pt}},
  ymajorgrids=true,
  grid style={{dashed, gray!22}},
  legend pos=north west,
  legend style={{font=\scriptsize, fill=white, fill opacity=0.92, draw=gray!50, cells={{anchor=west}}}},
]
\nextgroupplot[
  title={{Exact Unweighted {{\normalfont($N={un}$, $\max t \ge 1$\,s)}}}},
  xlabel={{Instances sorted by \textsc{{MaxCDCL}} runtime}},
  ylabel={{CPU time (s)}},
  xmin=0, xmax={un+4},
]
\draw[gray!65, densely dotted, line width=0.7pt] (axis cs:0,3600) -- (axis cs:{un+4},3600);
{u_ws}
{u_ls}
\addplot[only marks, mark=o, mark size=1.1pt, cGray, line width=0.5pt] coordinates {{
{u_bp}
}};
\addlegendentry{{\textsc{{MaxCDCL}}}}
\addplot[only marks, mark=triangle*, mark size=1.35pt, cTeal] coordinates {{
{u_aw}
}};
\addlegendentry{{\textsc{{MaxACDC}} faster/tied}}
\addplot[only marks, mark=square*, mark size=1.15pt, cRed] coordinates {{
{u_al}
}};
\addlegendentry{{\textsc{{MaxACDC}} slower}}

\nextgroupplot[
  title={{Exact Weighted {{\normalfont($N={wn}$, $\max t \ge 1$\,s)}}}},
  xlabel={{Instances sorted by \textsc{{WMaxCDCL}} runtime}},
  ylabel={{CPU time (s)}},
  xmin=0, xmax={wn+4},
]
\draw[gray!65, densely dotted, line width=0.7pt] (axis cs:0,3600) -- (axis cs:{wn+4},3600);
{w_ws}
{w_ls}
\addplot[only marks, mark=o, mark size=1.1pt, cGray, line width=0.5pt] coordinates {{
{w_bp}
}};
\addlegendentry{{\textsc{{WMaxCDCL}}}}
\addplot[only marks, mark=triangle*, mark size=1.35pt, cTeal] coordinates {{
{w_aw}
}};
\addlegendentry{{\textsc{{WMaxACDC}} faster/tied}}
\addplot[only marks, mark=square*, mark size=1.15pt, cRed] coordinates {{
{w_al}
}};
\addlegendentry{{\textsc{{WMaxACDC}} slower}}
\end{{groupplot}}
\end{{tikzpicture}}
\end{{document}}
"""

    for name, src in [("fig_scatter.tex", scatter_tex), ("fig_paired_sorted.tex", paired_tex)]:
        tex_path = args.out / name
        tex_path.write_text(src)
        print(f"Wrote {tex_path}")
        if args.compile:
            subprocess.run(
                ["pdflatex", "-interaction=nonstopmode", "-halt-on-error",
                 f"-output-directory={args.out}", str(tex_path)],
                check=True,
                stdout=subprocess.DEVNULL,
            )
            print(f"Compiled {tex_path.with_suffix('.pdf')}")

    print(f"Scatter counts: unw={u_n}, wt={w_n}")
    print(f"Paired >=1s: unw n={un} (wins={uw}, losses={ul}), wt n={wn} (wins={ww}, losses={wl})")


if __name__ == "__main__":
    main()
