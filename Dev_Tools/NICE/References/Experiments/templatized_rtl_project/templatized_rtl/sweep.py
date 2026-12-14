#!/usr/bin/env python3
"""Simulation sweep: one build per configuration, driven by simulator -G overrides.

  pip install allpairspy        # optional; falls back to a small hand-made grid
  python3 sweep.py [--jobs 4]

NOT RUN in the environment where this project was written (no simulator was
available there). It targets Verilator 5 (--binary --timing). The override flag
syntax lives in ONE place (build_cmd) so porting to Questa (-G on vsim), VCS
(-pvalue+) or Xcelium (-defparam) is a one-function change.

Configuration selection = pairwise coverage over the parameter values plus
hand-picked corners. Illegal configurations are covered separately by
elab_check.py (negative tests) which needs no simulator.
"""
import itertools
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

SRC = ["param_pkg.sv", "hs_stage.sv", "sum_tree_pipe.sv", "sum_tree_radix.sv", "sum_tree_hs.sv",
       "sb_pkg.sv", "tb_sum_tree.sv", "tb_sum_tree_hs.sv", "tb_wrappers.sv"]

N_VALUES = [1, 2, 3, 7, 8, 9, 31, 32, 33, 100]     # degenerate, and around powers of two
W_VALUES = [1, 8, 31, 32, 33, 64]                   # single bit, common widths, 32-bit boundary
S_VALUES = [0, 1, 2, 5, 12]                         # combinational .. beyond tree depth
PLACES   = ["BALANCED", "OUTPUT"]


def configs():
    try:
        from allpairspy import AllPairs
        base = [tuple(c) for c in AllPairs([N_VALUES, W_VALUES, S_VALUES, PLACES])]
    except ImportError:
        base = list(itertools.islice(itertools.product(N_VALUES, W_VALUES, S_VALUES, PLACES), 0, None, 7))
    corners = [(1, 1, 0, "BALANCED"), (2, 64, 1, "OUTPUT"), (100, 64, 12, "BALANCED"), (33, 33, 3, "BALANCED")]
    return base + corners


def build_cmd(top, mdir, params):
    cmd = ["verilator", "--binary", "--timing", "-Wno-fatal", "--top-module", top, "--Mdir", mdir]
    for k, v in params.items():
        cmd.append(f'-G{k}="{v}"' if isinstance(v, str) else f"-G{k}={v}")
    return cmd + SRC


def run_one(job):
    top, params = job
    tag = "_".join(str(v) for v in params.values())
    mdir = f"obj_{top}_{tag}"
    b = subprocess.run(build_cmd(top, mdir, params), capture_output=True, text=True)
    if b.returncode != 0:
        return job, False, b.stderr[-400:]
    r = subprocess.run([f"{mdir}/V{top}"], capture_output=True, text=True)
    out = r.stdout + r.stderr
    return job, ("PASS" in out and "FAIL" not in out and "%Error" not in out), out[-400:]


def main():
    jobs = []
    for n, w, s, pl in configs():
        p = dict(N=n, W=w, PIPE_STAGES=s, PLACE=pl)
        jobs.append(("tb_single", dict(p, TREE=0)))                 # radix-2 tree
        jobs.append(("tb_single", dict(p, TREE=1, RADIX=4)))        # radix-4 tree
        jobs.append(("tb_single_hs", p))                            # back-pressured tree
    jobs = [(t, p) for t, p in jobs]
    with ThreadPoolExecutor(max_workers=int(sys.argv[sys.argv.index("--jobs") + 1]) if "--jobs" in sys.argv else 4) as ex:
        results = list(ex.map(run_one, jobs))
    bad = [(j, msg) for j, ok, msg in results if not ok]
    print(f"{len(results) - len(bad)}/{len(results)} passed")
    for (top, params), msg in bad:
        print(f"FAIL {top} {params}\n   {msg.strip()[-300:]}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
