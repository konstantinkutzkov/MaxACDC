"""Options for comparisons on the original input with current and archived solver builds."""

from functools import lru_cache
import subprocess


@lru_cache(maxsize=None)
def original_input_flags(binary):
    """Pass the low-degree opt-out when the binary knows it. Older builds never project."""
    # The parser reports the first unknown option. Some old solvers loop when formatting --help.
    probe = subprocess.run([str(binary), "-no-acdc-low-degree", "-maxacdc-probe-unknown-option"],
                           stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                           stderr=subprocess.PIPE, timeout=5)
    if b'Unknown flag "maxacdc-probe-unknown-option"' in probe.stderr:
        return ["-no-acdc-low-degree"]
    if b'Unknown flag "no-acdc-low-degree"' in probe.stderr:
        return []
    raise RuntimeError(f"Could not determine whether {binary} supports low-degree elimination")
