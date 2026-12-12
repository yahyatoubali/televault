#!/usr/bin/env python3
"""TeleVault PTY harness (Stage 1, F-13c).

Spawns a command under a pseudo-terminal, drives it with expect/send
steps, captures the master output, and can resize the window
(TIOCSWINSZ) mid-scenario. Python 3 stdlib only (pty, os, select,
fcntl/termios, struct).

Consumers: F-9's secret-entry scenarios (specced there) and the TUI
scenario set. This file ships the driver plus its self-test:

    python3 pty_harness.py self_test

PTY scenarios can be flaky under load: every expect is timeout-bound,
and the flake protocol (repeat-until-fail) applies to suites built on
this driver.
"""

import fcntl
import os
import pty
import select
import struct
import sys
import termios
import time


class PtyFailure(AssertionError):
    pass


class PtySession:
    def __init__(self, argv, env=None, rows=24, cols=80, timeout=10.0):
        self.argv = argv
        self.timeout = timeout
        self.output = bytearray()
        merged_env = dict(os.environ)
        if env:
            merged_env.update(env)
        self.pid, self.master = pty.fork()
        if self.pid == 0:  # child
            os.execvpe(argv[0], argv, merged_env)
        self.resize(rows, cols)

    def resize(self, rows, cols):
        winsz = struct.pack("HHHH", rows, cols, 0, 0)
        fcntl.ioctl(self.master, termios.TIOCSWINSZ, winsz)

    def send(self, data: str):
        os.write(self.master, data.encode())

    def _pump(self, deadline):
        while time.monotonic() < deadline:
            r, _, _ = select.select([self.master], [], [], 0.1)
            if not r:
                continue
            try:
                chunk = os.read(self.master, 4096)
            except OSError:
                return False  # EIO: child exited and pty drained
            if not chunk:
                return False
            self.output.extend(chunk)
            return True
        return True

    def expect(self, needle: str, timeout=None):
        """Wait until `needle` appears in the captured output."""
        deadline = time.monotonic() + (timeout or self.timeout)
        needle_b = needle.encode()
        while True:
            if needle_b in self.output:
                return
            if time.monotonic() >= deadline:
                raise PtyFailure(
                    f"timed out waiting for {needle!r}; output so far: "
                    f"{bytes(self.output)!r}"
                )
            if not self._pump(deadline):
                raise PtyFailure(
                    f"child output ended before {needle!r} appeared; "
                    f"output: {bytes(self.output)!r}"
                )

    def close(self):
        try:
            os.close(self.master)
        except OSError:
            pass
        try:
            _, status = os.waitpid(self.pid, 0)
            return os.waitstatus_to_exitcode(status)
        except ChildProcessError:
            return None


def self_test():
    # 1. Echo round-trip through `cat`: bytes sent come back on the master.
    s = PtySession(["cat"])
    try:
        s.send("hello-pty\n")
        s.expect("hello-pty")
    finally:
        rc = s.close()
    assert rc is not None

    # 2. Resize is delivered: a child reporting its terminal size must see
    #    the new dimensions after a mid-scenario resize.
    probe = (
        "import shutil,sys,time;"
        "time.sleep(0.3);"
        "print(shutil.get_terminal_size().columns, flush=True)"
    )
    s = PtySession([sys.executable, "-c", probe], cols=80)
    try:
        s.resize(24, 137)
        s.expect("137")
    finally:
        s.close()
    print("PASS self_test")
    return 0


def main(argv):
    if len(argv) >= 2 and argv[1] == "self_test":
        try:
            return self_test()
        except (PtyFailure, AssertionError) as e:
            print(f"FAIL self_test: {e}")
            return 1
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
