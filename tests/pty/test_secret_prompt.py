#!/usr/bin/env python3
"""F-9 PTY scenarios for read_secret_line (self-contained stdlib driver;
re-homes onto the F-13(c) harness where both branches meet).

  pty_echo   — under a PTY: the typed secret never appears in the
               master output (no echo), and a normal line typed
               afterwards IS echoed (echo restored).
  pipe       — piped stdin: the secret is returned unchanged
               (non-TTY fallback), proving automation is unaffected.

Usage: test_secret_prompt.py <pty_echo|pipe> <helper-binary>
Exit code 0 = pass, 1 = fail.
"""
import os
import pty
import select
import subprocess
import sys
import tempfile
import time

SECRET = "hunter2-f9"


def _read_until(fd, needle, timeout=10.0):
    buf = b""
    deadline = time.time() + timeout
    while needle.encode() not in buf:
        if time.time() > deadline:
            raise AssertionError(f"timed out waiting for {needle!r}; got {buf!r}")
        r, _, _ = select.select([fd], [], [], 0.25)
        if fd in r:
            chunk = os.read(fd, 4096)
            if not chunk:
                break
            buf += chunk
    return buf


def _await_echo_restored(fd, out, timeout=15.0):
    """Verify, by an observable, that echo has been restored.

    Restoration has no event a driver can wait on (the mirror of
    Finding 3's suppression, which had none either): the old form
    sent the graded line after a fixed 0.6 s sleep and graded the
    product's restore latency against that guess — darwin, run
    51796903860, lost the race by ~0.1 s. This helper replaces the
    guess with a probe whose echo IS the observable:

    A round sends the single character "v" into the slave's line
    discipline. While echo is off the character is buffered
    silently; once echo is restored it echoes at arrival, and
    that echo — in output produced after the probe was sent — is
    the restoration's observable. Each round ends by sending
    Ctrl-U (VKILL), which erases the buffered probe character:
    a probe never reaches the helper and never survives its
    round, so the graded line remains the only line the helper's
    second getline consumes. Rounds repeat to the bound — a
    terminal that never restores echo fails here, at the bound,
    attributed to the restoration itself. The bound is a
    verification bound, not a delay: the healthy path proceeds
    the moment the echo is observed, and 15 s is two orders of
    magnitude beyond the worst observed miss (~0.15 s). All
    output read is appended to `out` (a bytearray), so the
    caller's asserts see the whole stream.
    """
    deadline = time.time() + timeout
    while True:
        mark = len(out)
        os.write(fd, b"v")
        round_deadline = min(deadline, time.time() + 0.3)
        while time.time() < round_deadline:
            if b"v" in bytes(out[mark:]):
                os.write(fd, b"\x15")  # erase the echoed probe char
                return
            r, _, _ = select.select([fd], [], [], 0.05)
            if fd in r:
                chunk = os.read(fd, 4096)
                if not chunk:
                    break
                out += chunk
        os.write(fd, b"\x15")  # erase the (unechoed) probe char
        if time.time() >= deadline:
            raise AssertionError(
                "echo was not restored within "
                f"{timeout:.0f}s (probe character never echoed); "
                f"got {bytes(out)!r}")


def scenario_pty_echo(helper):
    with tempfile.TemporaryDirectory() as td:
        outfile = os.path.join(td, "secret.txt")
        pid, fd = pty.fork()
        if pid == 0:
            os.execv(helper, [helper, outfile])
        out = bytearray(_read_until(fd, "Password: "))
        os.write(fd, (SECRET + "\n").encode())
        # No fixed sleep: the graded line is sent only once the
        # probe has OBSERVED echo restored (see _await_echo_restored).
        _await_echo_restored(fd, out)
        os.write(fd, b"visible-line\n")
        out += _read_until(fd, "DONE")
        os.waitpid(pid, 0)
        text = bytes(out).decode(errors="replace")
        assert SECRET not in text, f"secret was echoed to the terminal: {text!r}"
        assert "visible-line" in text, f"echo was NOT restored after the secret: {text!r}"
        with open(outfile) as f:
            assert f.read() == SECRET, "helper received the wrong secret"
    print("pty_echo: secret hidden, echo restored, value intact")


def scenario_pipe(helper):
    with tempfile.TemporaryDirectory() as td:
        outfile = os.path.join(td, "secret.txt")
        proc = subprocess.run([helper, outfile], input=SECRET + "\nvisible\n",
                              capture_output=True, text=True, timeout=15)
        assert proc.returncode == 0, f"helper failed: {proc.stderr!r}"
        with open(outfile) as f:
            assert f.read() == SECRET, "piped secret did not round-trip"
    print("pipe: non-TTY fallback returns the line unchanged")


if __name__ == "__main__":
    name, helper = sys.argv[1], sys.argv[2]
    {"pty_echo": scenario_pty_echo, "pipe": scenario_pipe}[name](helper)
