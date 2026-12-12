#!/usr/bin/env python3
"""TeleVault binary-level CLI harness (Stage 1, F-13b).

Runs the built `televault` binary in a fully isolated environment per
scenario (temp HOME / XDG_CONFIG_HOME / XDG_DATA_HOME, TELEVAULT_PASSWORD
unset unless the scenario sets it) and asserts on exit code, stdout,
stderr, and files. Python 3 stdlib only.

Usage:
    python3 cli_harness.py <scenario> <path-to-televault-binary> [arg]

Scenarios are registered one-per-ctest in tests/CMakeLists.txt so a
failure localises to the scenario. Scenarios that belong to a fix item
land with that item (e.g. logout_clears_state arrives with F-5);
transport-dependent scenarios (push_pull_roundtrip_fake,
setup_rejects_public_channel) run only where a faked-transport binary
exists and are intentionally not registered yet — see README.md.
"""

import os
import subprocess
import sys
import tempfile

TIMEOUT_S = 30


class Failure(AssertionError):
    pass


def run_binary(binary, args, env_extra=None, timeout=TIMEOUT_S):
    """Run the binary in a fresh isolated env; return (rc, stdout, stderr, root)."""
    root = tempfile.mkdtemp(prefix="tv_cli_harness_")
    env = {
        "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
        "HOME": root,
        "XDG_CONFIG_HOME": os.path.join(root, "config"),
        "XDG_DATA_HOME": os.path.join(root, "data"),
        "TERM": "dumb",
    }
    if env_extra:
        env.update(env_extra)
    try:
        proc = subprocess.run(
            [binary, *args],
            capture_output=True,
            text=True,
            env=env,
            timeout=timeout,
        )
        return proc.returncode, proc.stdout, proc.stderr, root
    except subprocess.TimeoutExpired as e:
        raise Failure(
            f"binary timed out after {timeout}s on args {args}; "
            f"partial stdout={e.stdout!r} stderr={e.stderr!r}"
        )


def check(cond, message):
    if not cond:
        raise Failure(message)


# ── Scenarios ────────────────────────────────────────────────────────────

def scenario_version_matches(binary, expected_version):
    check(expected_version, "version_matches needs the expected version as arg")
    rc, out, err, _ = run_binary(binary, ["--version"])
    check(rc == 0, f"--version exit code {rc} != 0 (stderr: {err.strip()!r})")
    check(
        expected_version in out,
        f"--version output {out.strip()!r} does not contain the CMake "
        f"project version {expected_version!r}",
    )


def scenario_whoami_unauthenticated(binary, _arg):
    rc, out, err, _ = run_binary(binary, ["whoami"])
    combined = out + "\n" + err
    check(
        "Not authenticated" in combined,
        f"whoami with no credentials must report not-authenticated; "
        f"got rc={rc} stdout={out.strip()!r} stderr={err.strip()!r}",
    )
    # Exit-code policy for command failures is F-17's item; until it lands
    # this scenario asserts the report only and records the code.
    print(f"  note: whoami exit code observed: {rc} (F-17 will pin it)")


def scenario_parse_error_exit_code(binary, _arg):
    rc, out, err, _ = run_binary(binary, ["frobnicate-not-a-command"])
    check(rc != 0, f"unknown subcommand exited 0; stdout={out.strip()!r}")
    check(
        "Usage" in err or "TeleVault" in err,
        f"parse error should print usage to stderr; got {err.strip()!r}",
    )


SCENARIOS = {
    "version_matches": scenario_version_matches,
    "whoami_unauthenticated": scenario_whoami_unauthenticated,
    "parse_error_exit_code": scenario_parse_error_exit_code,
}


def main(argv):
    if len(argv) < 3 or argv[1] not in SCENARIOS:
        print(__doc__)
        print("known scenarios:", ", ".join(sorted(SCENARIOS)))
        return 2
    scenario, binary = argv[1], argv[2]
    arg = argv[3] if len(argv) > 3 else None
    try:
        SCENARIOS[scenario](binary, arg)
    except Failure as e:
        print(f"FAIL {scenario}: {e}")
        return 1
    print(f"PASS {scenario}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
