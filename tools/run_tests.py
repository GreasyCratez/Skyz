#!/usr/bin/env python3
"""Builds tests/dsp_test.cpp and tests/host_test.cpp with the SDK's zig (native) and runs them, the groups of dsp_test three
at a time (about ten minutes on a busy PC). Exit code 1 if anything fails.
    python tools/run_tests.py [group ...] [-v]      -v prints every line, not only failures and measurements
"""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.dirname(HERE)
SDK = os.path.abspath(os.environ.get("MPC_SDK") or os.path.join(PROJ, "..", ".."))
GROUPS = ["decay", "density", "tail", "level", "stereo", "shimmer", "robust", "smooth", "rates", "exact", "bent", "programs", "cpu"]


def compiler():
    for py in (os.path.join(SDK, ".sdk-tools", "zigenv", "Scripts", "python.exe"),
               os.path.join(SDK, ".sdk-tools", "zigenv", "bin", "python")):
        if os.path.isfile(py):
            return [py, "-m", "ziglang", "c++"]
    sys.exit("No zig in %s/.sdk-tools: run `python tools/build.py examples/SimpleSynth` in the SDK once to install it." % SDK)


def main():
    verbose = "-v" in sys.argv
    asked = [a for a in sys.argv[1:] if a in GROUPS]
    os.makedirs(os.path.join(PROJ, "build"), exist_ok=True)
    exe = {}
    for name in ("dsp_test",) if asked else ("dsp_test", "host_test"):
        exe[name] = os.path.join(PROJ, "build", name + (".exe" if os.name == "nt" else ""))
        subprocess.check_call(compiler() + ["-std=c++17", "-O2", "-Wall", "-Wextra", "-Wshadow", "-Werror", "-D_USE_MATH_DEFINES",
                                            "-I" + os.path.join(PROJ, "src"), "-I" + os.path.join(SDK, "framework"),
                                            os.path.join(PROJ, "tests", name + ".cpp"), "-o", exe[name]])
    jobs = [[exe["dsp_test"], g] for g in asked or GROUPS] + ([] if asked else [[exe["host_test"]]])
    with ThreadPoolExecutor(3) as pool:
        run = lambda c: subprocess.run(c, capture_output=True, text=True, errors="replace")  # noqa: E731
        runs = list(pool.map(run, [j for j in jobs if j[-1] != "cpu"]))
        runs += [run(j) for j in jobs if j[-1] == "cpu"]                     # by itself: a stopwatch next to two busy tests lies
    for r in runs:
        for line in r.stdout.splitlines():
            if verbose or not line.startswith("ok"):
                print(line)
    sys.exit(1 if any(r.returncode for r in runs) else 0)


if __name__ == "__main__":
    main()
