"""Read, write and evaluate weighted partial Max-SAT instances.

This reader is independent of the C++ one, so that the tools can cross-check
the solver. It reads the same formats as AccuSolver:
- WCNF, 2022 format: "h l1 ... lk 0" is a hard clause, "w l1 ... lk 0" a soft
  clause of weight w;
- WCNF, old format: header "p wcnf n m [top]"; a clause of weight >= top is
  hard;
- CNF: header "p cnf n m"; every clause is soft with weight 1;
- Max-Cut edge lists: "n m", then "i j w". They are encoded as weighted
  Max 2-SAT as in data/README.md, and then cut = score - cut_offset.

Clauses are kept as given (tautologies, repeated literals and empty clauses
included). Evaluation handles them directly.
"""

from __future__ import annotations

import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import TextIO


class FormatError(ValueError):
    """The input does not follow the format."""


@dataclass
class Instance:
    num_vars: int = 0
    hard: list[tuple[int, ...]] = field(default_factory=list)
    soft: list[tuple[int, tuple[int, ...]]] = field(default_factory=list)
    # Set for Max-Cut input: the cut value of an assignment is score - cut_offset.
    cut_offset: int | None = None

    def total_soft_weight(self) -> int:
        return sum(w for w, _ in self.soft)


def _int(token: str, line_no: int) -> int:
    try:
        return int(token)
    except ValueError:
        raise FormatError(f"line {line_no}: expected an integer, found '{token}'") from None


def parse(text: str, fmt: str = "auto") -> Instance:
    """Parses an instance. fmt is auto, wcnf, cnf or maxcut."""
    if fmt == "maxcut":
        return _parse_maxcut(text)
    if fmt not in ("auto", "wcnf", "cnf"):
        raise ValueError(f"unknown format: {fmt}")
    return _parse_clauses(text, fmt)


def read(path: str, fmt: str = "auto") -> Instance:
    """Reads a file, or standard input if path is "-". With auto, a name
    ending in ".cnf" selects CNF even without a header."""
    text = sys.stdin.read() if path == "-" else Path(path).read_text()
    if fmt == "auto" and path.endswith(".cnf"):
        fmt = "cnf"
    return parse(text, fmt)


def _parse_clauses(text: str, fmt: str) -> Instance:
    inst = Instance()
    cnf = fmt == "cnf"
    header_seen = False
    old_format = False
    top: int | None = None
    declared_vars = 0
    max_var = 0
    current: list | None = None  # [is_hard, weight, literals] of an open clause
    any_clause = False
    for line_no, line in enumerate(text.splitlines(), 1):
        tokens = line.split()
        if not tokens or tokens[0].startswith("c"):
            continue
        if tokens[0].startswith("%"):
            break
        if tokens[0] == "p":
            if header_seen or any_clause or current is not None:
                raise FormatError(f"line {line_no}: unexpected p line")
            header_seen = True
            if len(tokens) == 4 and tokens[1] == "cnf":
                if fmt == "wcnf":
                    raise FormatError(f"line {line_no}: expected WCNF, found a CNF header")
                cnf = True
            elif len(tokens) in (4, 5) and tokens[1] == "wcnf":
                if fmt == "cnf":
                    raise FormatError(f"line {line_no}: expected CNF, found a WCNF header")
                old_format = True
                if len(tokens) == 5:
                    top = _int(tokens[4], line_no)
            else:
                raise FormatError(f"line {line_no}: malformed p line")
            declared_vars = _int(tokens[2], line_no)
            continue
        for token in tokens:
            if current is None:
                if cnf:
                    current = [False, 1, []]
                elif token == "h":
                    if old_format:
                        raise FormatError(f"line {line_no}: an 'h' clause in a file with a p line")
                    current = [True, 0, []]
                    continue
                else:
                    w = _int(token, line_no)
                    if w < 0:
                        raise FormatError(f"line {line_no}: negative weight")
                    is_hard = top is not None and w >= top
                    current = [is_hard, 0 if is_hard else w, []]
                    continue
            lit = _int(token, line_no)
            if lit == 0:
                is_hard, w, lits = current
                if is_hard:
                    inst.hard.append(tuple(lits))
                else:
                    inst.soft.append((w, tuple(lits)))
                current = None
                any_clause = True
            else:
                max_var = max(max_var, abs(lit))
                current[2].append(lit)
    if current is not None:
        raise FormatError("the last clause is not terminated by 0")
    inst.num_vars = max(declared_vars, max_var)
    return inst


def _integral(token: str, line_no: int) -> int:
    """An integer, or a decimal number with a zero fractional part."""
    whole, dot, frac = token.partition(".")
    if dot and frac.strip("0"):
        raise FormatError(f"line {line_no}: the weight must be an integer, found '{token}'")
    return _int(whole, line_no)


def _parse_maxcut(text: str) -> Instance:
    content = [(line_no, line.split()) for line_no, line in enumerate(text.splitlines(), 1)]
    content = [(ln, t) for ln, t in content if t and not t[0].startswith(("c", "#"))]
    if not content:
        raise FormatError("empty input")
    (line_no, head), *edges = content
    if len(head) != 2:
        raise FormatError(f"line {line_no}: expected '<vertices> <edges>'")
    n, m = _int(head[0], line_no), _int(head[1], line_no)
    if len(edges) != m:
        raise FormatError(f"the header announces {m} edges, found {len(edges)}")
    inst = Instance(num_vars=n, cut_offset=0)
    for line_no, t in edges:
        if len(t) != 3:
            raise FormatError(f"line {line_no}: expected '<i> <j> <weight>'")
        i, j, w = _int(t[0], line_no), _int(t[1], line_no), _integral(t[2], line_no)
        if not (1 <= i <= n and 1 <= j <= n):
            raise FormatError(f"line {line_no}: vertex out of range")
        if i == j or w == 0:
            continue
        a = abs(w)
        if w > 0:
            inst.soft += [(a, (i, j)), (a, (-i, -j))]
            inst.cut_offset += a
        else:
            inst.soft += [(a, (i, -j)), (a, (-i, j))]
            inst.cut_offset += 2 * a
    return inst


def clause_satisfied(lits: tuple[int, ...], assignment: list[int]) -> bool:
    """assignment[v] is the value (0 or 1) of DIMACS variable v + 1."""
    return any((assignment[abs(l) - 1] == 1) == (l > 0) for l in lits)


def evaluate(inst: Instance, assignment: list[int]) -> tuple[bool, int, int]:
    """Returns (hard clauses satisfied, score, cost) of an assignment."""
    hard_ok = all(clause_satisfied(c, assignment) for c in inst.hard)
    score = sum(w for w, c in inst.soft if clause_satisfied(c, assignment))
    return hard_ok, score, inst.total_soft_weight() - score


def write_wcnf(inst: Instance, out: TextIO, comments: tuple[str, ...] = ()) -> None:
    """Writes the instance in the 2022 WCNF format."""
    for comment in comments:
        out.write(f"c {comment}\n")
    for lits in inst.hard:
        out.write("h " + "".join(f"{l} " for l in lits) + "0\n")
    for w, lits in inst.soft:
        out.write(f"{w} " + "".join(f"{l} " for l in lits) + "0\n")
