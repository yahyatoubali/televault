#!/usr/bin/env python3
"""
TeleVault TUI Stability Scenario Test Harness
Runs the TUI through 11 fixed scripted scenarios in a real PTY terminal.
Measures: Crash, Hang, Freeze, Wrong Render, Unhandled Error.
Calculates stability rate = (successful scenarios / total scenarios) * 100.
"""

import os
import pty
import sys
import time
import fcntl
import termios
import struct
import signal
import subprocess
from typing import Dict, List, Tuple

SCENARIOS = [
    "launch_and_clean_exit",
    "login_auth_flow",
    "file_list_navigation",
    "upload",
    "download",
    "trash_restore_empty",
    "search_filter",
    "terminal_resize",
    "rapid_keys",
    "small_terminal_size",
    "invalid_input",
]

def set_pty_size(fd: int, rows: int, cols: int):
    winsize = struct.pack("HHHH", rows, cols, 0, 0)
    fcntl.ioctl(fd, termios.TIOCSWINSZ, winsize)

def run_in_pty(cmd: List[str], env: dict, rows: int = 24, cols: int = 80, 
               script_fn=None, timeout: float = 8.0) -> Tuple[int, str, List[str]]:
    """
    Run command in a real PTY with given rows/cols.
    script_fn is a callable: (master_fd) -> None that writes inputs, resizes, etc.
    Returns: (exit_code, output_text, faults_list)
    """
    master_fd, slave_fd = pty.openpty()
    set_pty_size(master_fd, rows, cols)

    faults = []
    output_chunks = []

    proc = subprocess.Popen(
        cmd,
        stdin=slave_fd,
        stdout=slave_fd,
        stderr=slave_fd,
        close_fds=True,
        env=env,
        preexec_fn=os.setsid
    )
    os.close(slave_fd)

    # Set non-blocking on master_fd
    flags = fcntl.fcntl(master_fd, fcntl.F_GETFL)
    fcntl.fcntl(master_fd, fcntl.F_SETFL, flags | os.O_NONBLOCK)

    start_time = time.time()
    try:
        if script_fn:
            script_fn(master_fd, proc)

        # Wait for completion or timeout
        while time.time() - start_time < timeout:
            ret = proc.poll()
            # Read any available output
            try:
                data = os.read(master_fd, 4096)
                if data:
                    output_chunks.append(data.decode("utf-8", errors="replace"))
            except (BlockingIOError, OSError):
                pass

            if ret is not None:
                break
            time.sleep(0.05)

        ret = proc.poll()
        if ret is None:
            # Check for freeze / hang
            faults.append(f"HANG / FREEZE: Process failed to exit within {timeout}s")
            try:
                os.killpg(os.getpgid(proc.pid), signal.SIGTERM)
                time.sleep(0.2)
                if proc.poll() is None:
                    os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
            except Exception:
                pass
            ret = -1

    except Exception as e:
        faults.append(f"CRASH / EXCEPTION: {e}")
        ret = -1
    finally:
        try:
            os.close(master_fd)
        except OSError:
            pass

    full_output = "".join(output_chunks)
    return ret, full_output, faults

# ─────────────────────────────────────────────────────────────────────────────
# Scenario Handlers
# ─────────────────────────────────────────────────────────────────────────────

def test_launch_and_clean_exit(binary_path: str, env: dict) -> Tuple[bool, List[str]]:
    faults = []
    def script(fd, proc):
        time.sleep(0.5)
        # Send 'q' to quit cleanly
        try:
            os.write(fd, b"q")
        except OSError:
            pass

    ret, out, run_faults = run_in_pty([binary_path, "tui"], env, 24, 80, script, timeout=4.0)
    faults.extend(run_faults)

    if ret != 0:
        faults.append(f"Non-zero exit code: {ret}")
    if "Failed to initialize vault" in out or "error" in out.lower() and "tui" in out.lower():
        faults.append("UNHANDLED ERROR: TUI failed to initialize or start")
    if "TELEVAULT" not in out and "Vault" not in out:
        faults.append("WRONG RENDER: TUI UI did not render before exit")

    return (len(faults) == 0, faults)

def test_login_auth_flow(binary_path: str, env: dict) -> Tuple[bool, List[str]]:
    faults = []
    def script(fd, proc):
        time.sleep(0.5)
        # In login auth flow, we expect interactive auth prompt or auth modal
        # Check if auth/login options exist, try navigating with Tab/Enter
        try:
            os.write(fd, b"\t\r")
            time.sleep(0.3)
            os.write(fd, b"q")
        except OSError:
            pass

    # Ensure unauthenticated environment
    test_env = dict(env)
    test_env["TELEVAULT_FORCE_UNAUTH"] = "1"

    ret, out, run_faults = run_in_pty([binary_path, "tui"], test_env, 24, 80, script, timeout=4.0)
    faults.extend(run_faults)

    if "Failed to initialize vault for TUI mode" in out:
        faults.append("UNHANDLED ERROR: Hard exit without interactive login/auth flow in TUI")
    if "Login" not in out and "Auth" not in out and "TeleVault" not in out:
        faults.append("WRONG RENDER: No login/auth UI presented")

    return (len(faults) == 0, faults)

def test_file_list_navigation(binary_path: str, env: dict) -> Tuple[bool, List[str]]:
    faults = []
    def script(fd, proc):
        time.sleep(0.4)
        # Navigate rows: Down, Down, Up, PageDown, PageUp, Home, End
        try:
            os.write(fd, b"\x1b[B\x1b[B\x1b[A\x1b[6~\x1b[5~")
            time.sleep(0.2)
            os.write(fd, b"jkkjjk")
            time.sleep(0.2)
            os.write(fd, b"q")
        except OSError:
            pass

    ret, out, run_faults = run_in_pty([binary_path, "tui"], env, 24, 80, script, timeout=4.0)
    faults.extend(run_faults)
    if ret != 0:
        faults.append(f"Non-zero exit code {ret}")
    if "Failed to initialize" in out:
        faults.append("UNHANDLED ERROR: TUI failed to initialize")

    return (len(faults) == 0, faults)

def test_upload(binary_path: str, env: dict) -> Tuple[bool, List[str]]:
    faults = []
    def script(fd, proc):
        time.sleep(0.4)
        # Open upload modal with 'u'
        try:
            os.write(fd, b"u")
            time.sleep(0.3)
            # Send invalid path to test validation
            os.write(fd, b"/nonexistent/file/path/test.dat\r")
            time.sleep(0.3)
            # Escape to cancel
            os.write(fd, b"\x1b")
            time.sleep(0.2)
            os.write(fd, b"q")
        except OSError:
            pass

    ret, out, run_faults = run_in_pty([binary_path, "tui"], env, 24, 80, script, timeout=4.0)
    faults.extend(run_faults)
    if ret != 0:
        faults.append(f"Non-zero exit code {ret}")
    if "Failed to initialize" in out:
        faults.append("UNHANDLED ERROR: TUI failed to initialize")

    return (len(faults) == 0, faults)

def test_download(binary_path: str, env: dict) -> Tuple[bool, List[str]]:
    faults = []
    def script(fd, proc):
        time.sleep(0.4)
        # Press 'd' to open download dialog
        try:
            os.write(fd, b"d")
            time.sleep(0.3)
            # Escape to close
            os.write(fd, b"\x1b")
            time.sleep(0.2)
            os.write(fd, b"q")
        except OSError:
            pass

    ret, out, run_faults = run_in_pty([binary_path, "tui"], env, 24, 80, script, timeout=4.0)
    faults.extend(run_faults)
    if ret != 0:
        faults.append(f"Non-zero exit code {ret}")
    if "Failed to initialize" in out:
        faults.append("UNHANDLED ERROR: TUI failed to initialize")

    return (len(faults) == 0, faults)

def test_trash_restore_empty(binary_path: str, env: dict) -> Tuple[bool, List[str]]:
    faults = []
    def script(fd, proc):
        time.sleep(0.4)
        # Switch to Trash tab '2'
        try:
            os.write(fd, b"2")
            time.sleep(0.3)
            # Try restore 'r' and empty 'E'
            os.write(fd, b"r")
            time.sleep(0.2)
            os.write(fd, b"E")
            time.sleep(0.2)
            # Switch back to '1'
            os.write(fd, b"1")
            time.sleep(0.2)
            os.write(fd, b"q")
        except OSError:
            pass

    ret, out, run_faults = run_in_pty([binary_path, "tui"], env, 24, 80, script, timeout=4.0)
    faults.extend(run_faults)
    if ret != 0:
        faults.append(f"Non-zero exit code {ret}")
    if "Failed to initialize" in out:
        faults.append("UNHANDLED ERROR: TUI failed to initialize")

    return (len(faults) == 0, faults)

def test_search_filter(binary_path: str, env: dict) -> Tuple[bool, List[str]]:
    faults = []
    def script(fd, proc):
        time.sleep(0.4)
        # Enter search mode with '/'
        try:
            os.write(fd, b"/test_search_query\r")
            time.sleep(0.3)
            # Esc to clear and return
            os.write(fd, b"\x1b")
            time.sleep(0.2)
            os.write(fd, b"q")
        except OSError:
            pass

    ret, out, run_faults = run_in_pty([binary_path, "tui"], env, 24, 80, script, timeout=4.0)
    faults.extend(run_faults)
    if ret != 0:
        faults.append(f"Non-zero exit code {ret}")
    if "Failed to initialize" in out:
        faults.append("UNHANDLED ERROR: TUI failed to initialize")

    return (len(faults) == 0, faults)

def test_terminal_resize(binary_path: str, env: dict) -> Tuple[bool, List[str]]:
    faults = []
    def script(fd, proc):
        time.sleep(0.4)
        try:
            # Resize 80x24 -> 120x40 -> 60x15 -> 80x24
            set_pty_size(fd, 40, 120)
            time.sleep(0.2)
            set_pty_size(fd, 15, 60)
            time.sleep(0.2)
            set_pty_size(fd, 24, 80)
            time.sleep(0.2)
            os.write(fd, b"q")
        except OSError:
            pass

    ret, out, run_faults = run_in_pty([binary_path, "tui"], env, 24, 80, script, timeout=4.0)
    faults.extend(run_faults)
    if ret != 0:
        faults.append(f"Non-zero exit code {ret}")
    if "Failed to initialize" in out:
        faults.append("UNHANDLED ERROR: TUI failed to initialize")

    return (len(faults) == 0, faults)

def test_rapid_keys(binary_path: str, env: dict) -> Tuple[bool, List[str]]:
    faults = []
    def script(fd, proc):
        time.sleep(0.3)
        # Rapid fire keys
        try:
            burst = b"123123jjkkjjkk\t\t\t\x1b????oossppddxx"
            os.write(fd, burst)
            time.sleep(0.3)
            os.write(fd, b"\x1b")
            time.sleep(0.1)
            os.write(fd, b"q")
        except OSError:
            pass

    ret, out, run_faults = run_in_pty([binary_path, "tui"], env, 24, 80, script, timeout=5.0)
    faults.extend(run_faults)
    if ret != 0:
        faults.append(f"Non-zero exit code {ret}")
    if "Failed to initialize" in out:
        faults.append("UNHANDLED ERROR: TUI failed to initialize")

    return (len(faults) == 0, faults)

def test_small_terminal_size(binary_path: str, env: dict) -> Tuple[bool, List[str]]:
    faults = []
    def script(fd, proc):
        time.sleep(0.4)
        try:
            os.write(fd, b"q")
        except OSError:
            pass

    # Launch in a tiny 20 cols x 6 rows terminal
    ret, out, run_faults = run_in_pty([binary_path, "tui"], env, rows=6, cols=20, script_fn=script, timeout=4.0)
    faults.extend(run_faults)
    if ret != 0:
        faults.append(f"Non-zero exit code {ret}")
    if "Failed to initialize" in out:
        faults.append("UNHANDLED ERROR: TUI failed to initialize")

    return (len(faults) == 0, faults)

def test_invalid_input(binary_path: str, env: dict) -> Tuple[bool, List[str]]:
    faults = []
    def script(fd, proc):
        time.sleep(0.3)
        try:
            # Send Ctrl+C (\x03), invalid UTF-8 bytes (\xff\xfe\x00), escape sequences
            os.write(fd, b"\xff\xfe\x00\x1b[999;999H\x1b[0m")
            time.sleep(0.2)
            # Send Ctrl+C
            os.write(fd, b"\x03")
            time.sleep(0.2)
            # Send 'q' as fallback
            os.write(fd, b"q")
        except OSError:
            pass

    ret, out, run_faults = run_in_pty([binary_path, "tui"], env, 24, 80, script, timeout=4.0)
    faults.extend(run_faults)
    if ret != 0:
        faults.append(f"Non-zero exit code {ret}")
    if "Failed to initialize" in out:
        faults.append("UNHANDLED ERROR: TUI failed to initialize")

    return (len(faults) == 0, faults)

# ─────────────────────────────────────────────────────────────────────────────
# Main Runner
# ─────────────────────────────────────────────────────────────────────────────

def main():
    binary = "./build/src/televault"
    if not os.path.exists(binary):
        print(f"Error: binary '{binary}' does not exist.")
        sys.exit(1)

    env = dict(os.environ)
    env["TERM"] = "xterm-256color"

    tests = [
        ("launch_and_clean_exit", test_launch_and_clean_exit),
        ("login_auth_flow", test_login_auth_flow),
        ("file_list_navigation", test_file_list_navigation),
        ("upload", test_upload),
        ("download", test_download),
        ("trash_restore_empty", test_trash_restore_empty),
        ("search_filter", test_search_filter),
        ("terminal_resize", test_terminal_resize),
        ("rapid_keys", test_rapid_keys),
        ("small_terminal_size", test_small_terminal_size),
        ("invalid_input", test_invalid_input),
    ]

    print("=" * 60)
    print("TELEVAULT TUI STABILITY BENCHMARK")
    print(f"Target Binary: {binary}")
    print(f"Total Scenarios: {len(tests)}")
    print("=" * 60)

    passed_count = 0
    results = []

    for name, fn in tests:
        print(f"Running scenario [{name}]...", end=" ", flush=True)
        ok, faults = fn(binary, env)
        if ok:
            print("PASS")
            passed_count += 1
            results.append((name, "PASS", []))
        else:
            print("FAIL")
            for fault in faults:
                print(f"    - {fault}")
            results.append((name, "FAIL", faults))

    stability_rate = (passed_count / len(tests)) * 100.0
    print("=" * 60)
    print(f"Results: {passed_count}/{len(tests)} scenarios passed")
    print(f"Stability Rate: {stability_rate:.1f}%")
    print("=" * 60)

    # Output structured summary
    with open("build/tui_benchmark_results.txt", "w") as f:
        f.write(f"Stability Rate: {stability_rate:.1f}%\n")
        f.write(f"Passed: {passed_count}/{len(tests)}\n")
        for name, status, faults in results:
            f.write(f"\n[{name}] - {status}\n")
            for fault in faults:
                f.write(f"  * {fault}\n")

if __name__ == "__main__":
    main()
