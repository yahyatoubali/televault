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

import atexit
import fcntl
import os
import pty
import select
import signal
import struct
import sys
import termios
import time


class PtyFailure(AssertionError):
    pass


# Live sessions, reaped at interpreter exit. A scenario that fails
# raises before its quit()/close() path runs; without this, the
# child is orphaned (PPID 1) and — the app ignoring SIGHUP once its
# terminal is gone — spins indefinitely. Four such orphans from the
# F-28 branch-time runs were found burning ~85% CPU each during the
# F-28 re-run (Test & QA, 13 Dec).
_LIVE_SESSIONS = set()


def _reap_live_sessions():
    for s in list(_LIVE_SESSIONS):
        try:
            s.close()
        except Exception:
            pass


atexit.register(_reap_live_sessions)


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
        self._closed = False
        _LIVE_SESSIONS.add(self)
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
        """Close the session and REAP the child, always.

        The old close() waited with a blocking waitpid and was never
        called at all on scenario failure paths — children that
        ignored the terminal's SIGHUP (or a 'q' that never came)
        leaked as spinning orphans. Now: close the master, then
        escalate SIGHUP -> SIGTERM -> SIGKILL with bounded WNOHANG
        polls, so close() terminates the child within ~1.5 s worst
        case and never blocks indefinitely. Idempotent.
        """
        if getattr(self, "_closed", True):
            return None
        self._closed = True
        _LIVE_SESSIONS.discard(self)
        try:
            os.close(self.master)
        except OSError:
            pass

        def _poll():
            try:
                pid, status = os.waitpid(self.pid, os.WNOHANG)
            except ChildProcessError:
                return True, None
            if pid == self.pid:
                return True, os.waitstatus_to_exitcode(status)
            return False, None

        done, rc = _poll()
        if done:
            return rc
        for sig, grace in ((signal.SIGHUP, 0.5),
                           (signal.SIGTERM, 0.5),
                           (signal.SIGKILL, 0.5)):
            try:
                os.kill(self.pid, sig)
            except ProcessLookupError:
                pass
            deadline = time.monotonic() + grace
            while time.monotonic() < deadline:
                done, rc = _poll()
                if done:
                    return rc
                time.sleep(0.05)
        done, rc = _poll()
        return rc if done else None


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

    # 3. Reaping: a child that ignores SIGHUP and SIGTERM must still
    # be terminated and reaped by close() (the orphan regression —
    # F-28 re-run, 13 Dec: leaked scenario children spun at ~85% CPU
    # under PPID 1). Bounded: close() must return promptly.
    stubborn = (
        "import signal,time;"
        "signal.signal(signal.SIGHUP, signal.SIG_IGN);"
        "signal.signal(signal.SIGTERM, signal.SIG_IGN);"
        "print('stubborn-ready', flush=True);"
        "time.sleep(60)"
    )
    s = PtySession([sys.executable, "-c", stubborn])
    s.expect("stubborn-ready")
    pid = s.pid
    t0 = time.monotonic()
    s.close()
    elapsed = time.monotonic() - t0
    assert elapsed < 5.0, f"close() took {elapsed:.1f}s on a stubborn child"
    try:
        os.kill(pid, 0)
        raise AssertionError(f"child {pid} still exists after close()")
    except ProcessLookupError:
        pass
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
