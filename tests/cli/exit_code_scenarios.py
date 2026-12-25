#!/usr/bin/env python3
"""F-17 exit-code matrix — scenarios runnable against the real binary
with no authenticated vault (policy: 0 success, 1 operational
failure, 2 usage error). Uses the F-13(b) harness's own API
(run_binary / check); registers as ctest entries where the harness
is present.

The authenticated rows of the matrix {whoami with fake auth -> 0;
ls missing file -> 1; ls existing -> 0; push to fake -> 0; push with
wrong password -> 1} follow the same basis as the harness's
transport scenarios: they need a faked-transport or stubbed build
and are recorded in the F-17 PR as gate evidence for that
environment, not silently dropped.

Usage: exit_code_scenarios.py <binary> <scenario-name>
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cli_harness import Failure, check, run_binary  # noqa: E402


def scenario_exit_bad_subcommand(binary, _arg):
    rc, out, err, _ = run_binary(binary, ["definitely-not-a-command"])
    check(rc == 2, f"bad subcommand exit code {rc} != 2 (stderr: {err.strip()[:120]!r})")


def scenario_exit_missing_required_arg(binary, _arg):
    rc, out, err, _ = run_binary(binary, ["info"])  # info requires a path
    check(rc == 2, f"missing-arg exit code {rc} != 2 (stderr: {err.strip()[:120]!r})")


def scenario_exit_help_zero(binary, _arg):
    rc, out, err, _ = run_binary(binary, ["--help"])
    check(rc == 0, f"--help exit code {rc} != 0")


def scenario_exit_version_zero(binary, _arg):
    rc, out, err, _ = run_binary(binary, ["--version"])
    check(rc == 0, f"--version exit code {rc} != 0")


def scenario_exit_whoami_unauthenticated(binary, _arg):
    rc, out, err, _ = run_binary(binary, ["whoami"])
    check("Not authenticated" in out + err, "whoami must report not-authenticated")
    check(rc == 1, f"unauthenticated whoami exit code {rc} != 1")


def scenario_exit_logout_zero(binary, _arg):
    rc, out, err, _ = run_binary(binary, ["logout"])
    check(rc == 0, f"logout exit code {rc} != 0 (stderr: {err.strip()[:120]!r})")


SCENARIOS = {
    name.removeprefix("scenario_"): fn
    for name, fn in list(globals().items())
    if name.startswith("scenario_exit_")
}

if __name__ == "__main__":
    binary, name = sys.argv[1], sys.argv[2]
    try:
        SCENARIOS[name](binary, None)
    except Failure as e:
        print(f"FAIL {name}: {e}")
        sys.exit(1)
    print(f"PASS {name}")
