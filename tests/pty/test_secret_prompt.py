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


def scenario_pty_echo(helper):
    with tempfile.TemporaryDirectory() as td:
        outfile = os.path.join(td, "secret.txt")
        pid, fd = pty.fork()
        if pid == 0:
            os.execv(helper, [helper, outfile])
        out = _read_until(fd, "Password: ")
        os.write(fd, (SECRET + "\n").encode())
        time.sleep(0.6)  # let any (mis)echo flush before the second line
        os.write(fd, b"visible-line\n")
        out += _read_until(fd, "DONE")
        os.waitpid(pid, 0)
        text = out.decode(errors="replace")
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
