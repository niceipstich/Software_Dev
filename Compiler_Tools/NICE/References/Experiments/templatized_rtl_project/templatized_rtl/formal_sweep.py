#!/usr/bin/env python3
"""Formal parameter sweep with Yosys (no simulator, no vendor tools).

  pip install yowasp-yosys        # or use any Yosys build that has read_slang
  python3 formal_sweep.py [--quick]

What runs
  1. TREES   sum_tree_pipe / sum_tree_radix vs the behavioural golden model
             (sum_golden.sv) for a grid of (N, W, PIPE_STAGES, PLACE[, RADIX]).
             Tries an UNBOUNDED proof by temporal induction first; if induction
             does not close it falls back to bounded model checking and says so.
  2. HS      sum_tree_hs under random stalls: one tagged item must come out
             intact, in order, exactly once (formal_hs.sv), plus the
             "stalled output holds its value" rule. Bounded (depth 12).
  3. MUTANTS the checks must be able to fail:
             - golden latency PIPE_STAGES+1 against a correct design
             - an hs_stage that is always "ready" (drops items under stalls)

Notes
  * rst_n is held high for the HS runs and registers start at zero (-set-init-zero).
  * The YoWASP build cannot start threads and only sees the working directory,
    hence "-j 1" and the temporary folder for the mutant.
"""
import itertools
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

YOSYS = shutil.which("yosys") or shutil.which("yowasp-yosys")
if not YOSYS:
    sys.exit("no yosys found (pip install yowasp-yosys)")

TREE_FILES = ["param_pkg.sv", "sum_tree_pipe.sv", "sum_tree_radix.sv", "sum_golden.sv", "formal_top.sv"]
HS_FILES   = ["param_pkg.sv", "hs_stage.sv", "sum_tree_hs.sv", "formal_hs.sv"]


def yosys(script):
    p = subprocess.run([YOSYS, "-p", script], capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def read(top, params, files):
    g = " ".join(f"-G {k}={v}" for k, v in params.items())
    return f"read_slang -j 1 --top {top} {g} {' '.join(files)}; prep -top {top}; async2sync; "


def prove_tree(params, files=TREE_FILES, gold=None):
    """Return 'PROVEN' (unbounded), 'BOUNDED' (depth-limited only) or 'FAIL'."""
    p = dict(params)
    if gold is not None:
        p["GOLD_S"] = gold
    depth = p["PIPE_STAGES"] + 8
    rc, out = yosys(read("formal_top", p, files) +
                    f"sat -tempinduct -prove-asserts -set-init-zero -maxsteps {depth} -verify")
    if rc == 0 and "Induction step proven: SUCCESS" in out:
        return "PROVEN"
    rc, out = yosys(read("formal_top", p, files) +
                    f"sat -seq {depth} -set-init-zero -prove-asserts -verify")
    return "BOUNDED" if rc == 0 else "FAIL"


def prove_hs(params, files=HS_FILES, depth=12):
    rc, out = yosys(read("formal_hs", params, files) +
                    f"sat -seq {depth} -set-init-zero -set rst_n 1 -prove-asserts -verify")
    return "BOUNDED" if rc == 0 else "FAIL"


def tree_grid(quick):
    ns = [1, 2, 5, 8] if quick else [1, 2, 3, 5, 8, 13]
    ws = [1, 4]
    ss = [0, 1, 2, 5]
    for n, w, s, po in itertools.product(ns, ws, ss, [0, 1]):
        yield dict(TREE=0, N=n, W=w, PIPE_STAGES=s, PLACE_OUTPUT=po)
    rs = [(4, 2, 1), (5, 4, 2), (9, 3, 2), (16, 4, 1), (17, 4, 3), (10, 10, 2), (1, 4, 0)] if not quick else [(5, 4, 2), (9, 3, 2)]
    for n, r, s in rs:
        for po in [0, 1]:
            yield dict(TREE=1, N=n, W=3, RADIX=r, PIPE_STAGES=s, PLACE_OUTPUT=po)


def hs_grid(quick):
    ns = [1, 5] if quick else [1, 3, 5, 9]
    for n, s, po, tag in itertools.product(ns, [0, 1, 2, 4], [0, 1], [0, 1, 2]):
        yield dict(N=n, W=3, PIPE_STAGES=s, PLACE_OUTPUT=po, TAG=tag)


def main():
    quick = "--quick" in sys.argv
    bad = 0
    pool = ThreadPoolExecutor(max_workers=os.cpu_count() or 2)

    tg = list(tree_grid(quick))
    res = list(pool.map(prove_tree, tg))
    tally = {k: res.count(k) for k in ("PROVEN", "BOUNDED", "FAIL")}
    print(f"trees: {len(tg)} configs  proven(unbounded)={tally['PROVEN']}  bounded-only={tally['BOUNDED']}  FAIL={tally['FAIL']}")
    for cfg, r in zip(tg, res):
        if r != "PROVEN":
            print(f"   {r}: {cfg}")
    bad += tally["FAIL"]

    hg = list(hs_grid(quick))
    res = list(pool.map(prove_hs, hg))
    nfail = res.count("FAIL")
    print(f"hs:    {len(hg)} configs  passed(bounded, depth 12)={len(hg) - nfail}  FAIL={nfail}")
    for cfg, r in zip(hg, res):
        if r == "FAIL":
            print(f"   FAIL: {cfg}")
    bad += nfail

    # ---- mutants: each of these must be REFUTED ----
    muts = 0
    for cfg in [dict(TREE=0, N=5, W=4, PIPE_STAGES=2, PLACE_OUTPUT=0),
                dict(TREE=0, N=8, W=2, PIPE_STAGES=0, PLACE_OUTPUT=0),
                dict(TREE=1, N=9, W=3, RADIX=3, PIPE_STAGES=2, PLACE_OUTPUT=1)]:
        r = prove_tree(cfg, gold=cfg["PIPE_STAGES"] + 1)
        ok = (r == "FAIL")
        muts += ok
        print(f"mutant (golden latency +1) {cfg['N']=} {cfg['PIPE_STAGES']=}: {'refuted, good' if ok else 'NOT DETECTED'}")
    tmp = ".mut_tmp"
    os.makedirs(tmp, exist_ok=True)
    try:
        src = open("hs_stage.sv").read()
        mut = src.replace("assign in_ready  = !v_q || out_ready;", "assign in_ready  = 1'b1;")
        assert mut != src, "mutation pattern not found in hs_stage.sv"
        open(f"{tmp}/hs_stage.sv", "w").write(mut)
        files = ["param_pkg.sv", f"{tmp}/hs_stage.sv", "sum_tree_hs.sv", "formal_hs.sv"]
        for tag in (0, 1):
            r = prove_hs(dict(N=5, W=4, PIPE_STAGES=2, PLACE_OUTPUT=0, TAG=tag), files=files)
            ok = (r == "FAIL")
            muts += ok
            print(f"mutant (always-ready hs_stage) TAG={tag}: {'refuted, good' if ok else 'NOT DETECTED'}")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if muts != 5:
        bad += 1
    print("RESULT:", "all good" if bad == 0 else f"{bad} problem(s)")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
