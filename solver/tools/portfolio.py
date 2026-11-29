#!/usr/bin/env python3
"""Choose a solver path for an unweighted MaxSAT instance and return its solver exit code."""

import argparse
from contextlib import ExitStack, contextmanager
import gzip
import json
import lzma
from pathlib import Path
import signal
import stat
import subprocess
import sys
import tempfile
import time


DEFAULT_BINARY = Path(__file__).resolve().parents[1] / "maxacdc/code/simp/maxacdc_release"
ENCODER_FLAGS = (
    "-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay",
    "-acdc-order-degree=-1", "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2",
)


def has_hard_clauses(lines):
    """Classify the original clauses and reject weighted input, even after the first hard clause."""
    kind = None
    top = 0
    hard = False
    clause_open = False
    for number, line in enumerate(lines, 1):
        fields = line.split()
        if not fields or fields[0].startswith(b"c"):
            continue
        if fields[0] == b"p":
            if kind is not None or len(fields) not in (4, 5):
                raise ValueError(f"invalid DIMACS header on line {number}")
            kind = fields[1]
            if kind == b"cnf" and len(fields) == 4:
                continue
            if kind != b"wcnf":
                raise ValueError(f"expected a CNF or WCNF header on line {number}")
            top = int(fields[4]) if len(fields) == 5 else 0
            continue
        if kind is None:
            kind = b"modern"
        for token in fields:
            if not clause_open and token.startswith(b"c"):
                break
            if clause_open or kind == b"cnf":
                clause_open = int(token) != 0
            else:
                if kind == b"modern" and token == b"h":
                    hard = True
                else:
                    if token == b"h":
                        raise ValueError(f"'h' requires headerless WCNF on line {number}")
                    weight = int(token)
                    if top > 0 and weight >= top:
                        hard = True
                    elif weight != 1:
                        raise ValueError(f"expected a unit-weight soft clause on line {number}")
                clause_open = True
    if kind is None:
        raise ValueError("empty input (an empty formula can be given as p cnf 0 0)")
    if clause_open:
        raise ValueError("unterminated final clause")
    return hard


@contextmanager
def solver_input(name):
    """Native debug/model reconstruction also needs a file it can reopen."""
    with ExitStack() as stack:
        if name == "-":
            stream = sys.stdin.buffer
            regular = False
        else:
            stream = stack.enter_context(open(name, "rb"))
            regular = stat.S_ISREG(Path(name).stat().st_mode)
        # Pipes may only have supplied one byte. These compression prefixes cannot start DIMACS.
        magic = stream.peek(1)[:1]
        if magic == b"\x1f":
            stream = stack.enter_context(gzip.GzipFile(fileobj=stream))
        elif magic == b"\xfd":
            stream = stack.enter_context(lzma.LZMAFile(stream))
        elif regular:
            yield Path(name).resolve(), has_hard_clauses(stream)
            return

        # Materialize streams and compressed files once, preserving the full original input.
        directory = stack.enter_context(tempfile.TemporaryDirectory(prefix="maxacdc-portfolio-"))
        path = Path(directory) / "input.wcnf"
        with path.open("wb") as output:
            def copy_lines():
                for line in stream:
                    output.write(line)
                    yield line
            hard = has_hard_clauses(copy_lines())
        yield path, hard


def route(hard, action, conflicts):
    if not hard:
        return "all-soft", list(ENCODER_FLAGS)
    if action == "plain":
        return "plain", ["-no-acdc-low-degree"]
    mode = {"stay": 1, "activate": 2, "model": 3}[action]
    flags = [*ENCODER_FLAGS, "-no-acdc-low-degree", f"-acdc-warm={mode}", f"-acdc-warm-conflicts={conflicts}"]
    return action, flags


def controlled_run(command, tree, selector):
    prefix = b"c acdc-warm-checkpoint "
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
        try:
            for line in proc.stdout:
                sys.stdout.buffer.write(line)
                sys.stdout.buffer.flush()
                if not proc.stdin.closed and line.startswith(prefix):
                    try:
                        event = json.loads(line[len(prefix):])
                        action = selector.choose_action(tree, selector.decision_features(event))
                    except (ValueError, OverflowError, RecursionError):
                        action = "stay"
                    try:
                        proc.stdin.write(action.encode("ascii") + b"\n")
                        proc.stdin.close()  # Flush the one reply; EOF makes any subsequent request stay.
                    except BrokenPipeError:
                        pass
            return proc.wait()
        finally:
            # Popen.__exit__ waits. On a deadline or a closed output, unblock it before unwinding.
            if proc.poll() is None:
                proc.kill()


def main():
    parser = argparse.ArgumentParser(description=__doc__, epilog=(
        "To use the archived stay policy, pass --model solver/results/warm_selector_45s_model.json. "
        "A raw tree or the JSON report printed by warm_selector.py is accepted."))
    parser.add_argument("input", nargs="?", default="-", help="CNF/WCNF input (plain, gzip, or xz); '-' reads stdin")
    parser.add_argument("--binary", type=Path, default=DEFAULT_BINARY, help="native unweighted MaxACDC executable")
    actions = parser.add_mutually_exclusive_group()
    actions.add_argument("--mixed-action", choices=("stay", "activate", "plain"), default="stay",
                         help="observe and stay plain (default), force activation, or run uninstrumented plain")
    actions.add_argument("--model", type=Path, help="apply an explicit research tree at the mixed checkpoint")
    parser.add_argument("--warm-conflicts", type=int, default=0,
                        help="minimum conflicts before a mixed run's eligible root checkpoint")
    parser.add_argument("--time-limit", type=int, default=3600,
                        help="wall seconds for input preparation, routing, and solving together (default 3600)")
    options = parser.parse_args()
    if options.time_limit <= 0 or options.warm_conflicts < 0:
        parser.error("time-limit must be positive and warm-conflicts must be nonnegative")

    def timeout(signum, frame):
        raise TimeoutError

    def terminate(signum, frame):
        raise SystemExit(128 + signum)

    signal.signal(signal.SIGALRM, timeout)
    signal.signal(signal.SIGTERM, terminate)
    signal.alarm(options.time_limit)
    start = time.monotonic()
    try:
        if options.model:
            sys.path.insert(0, str(Path(__file__).resolve().parent / "analysis"))
            import warm_selector
            tree = warm_selector.read_model(options.model)
        with solver_input(options.input) as (path, hard):
            selected, flags = route(hard, "model" if options.model else options.mixed_action, options.warm_conflicts)
            print(f"c portfolio route={selected} input_wall_s={time.monotonic() - start:.6f}", flush=True)
            command = [str(options.binary.resolve()), *flags, str(path)]
            if selected == "model":
                status = controlled_run(command, tree, warm_selector)
            else:
                status = subprocess.run(command).returncode
            return status if status >= 0 else 128 - status
    except TimeoutError:
        print("c portfolio wall time limit reached", flush=True)
        return 124
    except (OSError, ValueError, EOFError, RecursionError, lzma.LZMAError) as exc:
        print(f"portfolio: {exc}", file=sys.stderr)
        return 2
    finally:
        signal.alarm(0)


if __name__ == "__main__":
    sys.exit(main())
