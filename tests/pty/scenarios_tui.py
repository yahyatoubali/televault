#!/usr/bin/env python3
"""TeleVault TUI scenarios on the F-13c PTY driver (F-22 regression set).

Each scenario launches the built binary under the PTY driver in an
isolated HOME and asserts on a small terminal-screen model built from
the raw stream (the raw stream is printed on failure). One ctest per
scenario; the 5x repeat discipline applies at gate runs.

    python3 scenarios_tui.py <scenario> <path-to-televault-binary>

Scenarios: s01_name_column, s02_auth_buttons, s04_upload, s05_download,
s06_trash_lifecycle, s08b_resize_during_transfer, s09_boundary_40x10,
s11_invalid_path, s04c_upload_qpath.
"""

import codecs
import os
import re
import shlex
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pty_harness import PtySession, PtyFailure  # noqa: E402


# ── Minimal screen model ────────────────────────────────────────────────
class Screen:
    """Just enough VT handling for FTXUI output: CUP, ED, EL, CR/LF and
    printable text. Wide glyphs count as one cell — coordinates derived
    from the model are approximate by a cell or two, which wide buttons
    tolerate."""

    def __init__(self, rows, cols):
        self.rows, self.cols = rows, cols
        self.grid = [[" "] * cols for _ in range(rows)]
        self.cx = self.cy = 0
        self._decoder = codecs.getincrementaldecoder("utf-8")("replace")
        self._esc = ""

    def feed(self, data: bytes):
        text = self._esc + self._decoder.decode(data)
        self._esc = ""
        i = 0
        while i < len(text):
            ch = text[i]
            if ch == "\x1b":
                m = re.match(r"\x1b\[([0-9;?]*)([@-~])", text[i:])
                if not m:  # incomplete or non-CSI: stash tail / skip pair
                    if i + 1 >= len(text):
                        self._esc = text[i:]
                        return
                    i += 2
                    continue
                params, final = m.group(1), m.group(2)
                self._csi(params, final)
                i += len(m.group(0))
            elif ch == "\r":
                self.cx = 0
                i += 1
            elif ch == "\n":
                self.cy = min(self.rows - 1, self.cy + 1)
                i += 1
            elif ch == "\x08":
                self.cx = max(0, self.cx - 1)
                i += 1
            elif ch >= " ":
                if 0 <= self.cy < self.rows and 0 <= self.cx < self.cols:
                    self.grid[self.cy][self.cx] = ch
                self.cx += 1
                i += 1
            else:
                i += 1

    def _csi(self, params, final):
        nums = [int(p) if p else 0 for p in params.lstrip("?").split(";")] if params else []
        def n(k, default):
            return nums[k] if len(nums) > k and nums[k] else default
        if final in "Hf":
            self.cy = max(0, n(0, 1) - 1)
            self.cx = max(0, n(1, 1) - 1)
        elif final == "A":
            self.cy = max(0, self.cy - n(0, 1))
        elif final == "B":
            self.cy = min(self.rows - 1, self.cy + n(0, 1))
        elif final == "C":
            self.cx = min(self.cols - 1, self.cx + n(0, 1))
        elif final == "D":
            self.cx = max(0, self.cx - n(0, 1))
        elif final == "J":
            if n(0, 0) == 2:
                self.grid = [[" "] * self.cols for _ in range(self.rows)]
            elif n(0, 0) == 0:
                for x in range(self.cx, self.cols):
                    self.grid[self.cy][x] = " "
                for y in range(self.cy + 1, self.rows):
                    self.grid[y] = [" "] * self.cols
        elif final == "K":
            for x in range(self.cx, self.cols):
                self.grid[self.cy][x] = " "

    def text(self):
        return "\n".join("".join(row).rstrip() for row in self.grid)

    def find(self, needle):
        for y, row in enumerate(self.grid):
            line = "".join(row)
            x = line.find(needle)
            if x >= 0:
                return x + len(needle) // 2, y
        return None


class Tui:
    def __init__(self, binary, demo=True, rows=24, cols=80):
        self.tmp = tempfile.mkdtemp(prefix="tv_tui_scenario_")
        for sub in ("home", "config", "data", "work"):
            os.makedirs(os.path.join(self.tmp, sub), exist_ok=True)
        self.workdir = os.path.join(self.tmp, "work")
        args = "tui --demo" if demo else "tui"
        cmd = f"cd {shlex.quote(self.workdir)} && exec {shlex.quote(binary)} {args}"
        env = {
            "HOME": os.path.join(self.tmp, "home"),
            "XDG_CONFIG_HOME": os.path.join(self.tmp, "config"),
            "XDG_DATA_HOME": os.path.join(self.tmp, "data"),
            "TERM": "xterm-256color",
        }
        self.session = PtySession(["/bin/sh", "-c", cmd], env=env, rows=rows, cols=cols, timeout=20)
        self.screen = Screen(rows, cols)
        self._fed = 0

    def pump(self, seconds=0.25):
        deadline = time.monotonic() + seconds
        self.session._pump(deadline)
        new = bytes(self.session.output[self._fed:])
        self._fed = len(self.session.output)
        if new:
            self.screen.feed(new)

    def expect_screen(self, needle, timeout=15):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if needle in self.screen.text():
                return
            self.pump(0.2)
        raise PtyFailure(
            f"screen never showed {needle!r}.\n--- screen ---\n{self.screen.text()}\n"
            f"--- raw tail ---\n{bytes(self.session.output[-2000:])!r}"
        )

    def wait_text(self, needle, timeout=15):
        """Poll until `needle` renders on the screen model, up to
        `timeout` seconds; return True if it rendered. The remedy
        form for assertions that used to read the screen once,
        immediately after an expect on a DIFFERENT element: the
        expect proves its own needle painted, not the whole frame,
        so under load a sibling cell (a column header, a filename)
        could still be in flight at the read — the s01/s06 flake
        class (QA diagnoses, Dec 2026). The bound is the file's
        standing presence bound (expect_screen's default): the
        demo's frames land in well under a second unloaded, and
        15 s is >10x the worst paint latency observed in the
        loaded battery, while a genuinely absent string still
        fails — at the bound, with the scenario's own message."""
        deadline = time.monotonic() + timeout
        while True:
            if needle in self.screen.text():
                return True
            if time.monotonic() >= deadline:
                return False
            self.pump(0.2)

    def wait_text_absent(self, needle, timeout=15):
        """Poll until `needle` is no longer rendered, up to
        `timeout` seconds; return True if it cleared. The absence
        form of wait_text: a completed state change (the items
        count already moved) can leave the old cell painted for a
        few frames under load — s06's 'purged file still rendered'.
        A name that genuinely stays rendered fails at the bound."""
        deadline = time.monotonic() + timeout
        while True:
            if needle not in self.screen.text():
                return True
            if time.monotonic() >= deadline:
                return False
            self.pump(0.2)

    def send(self, data):
        self.session.send(data)

    def focus_has(self, label, since):
        """True when bytes arrived since `since` render `label`
        reverse-video (FTXUI's focused style). The offset is taken
        by the caller BEFORE the keypress: pump() advances the
        screen's own offset, so reading after a pump would see
        nothing."""
        new = bytes(self.session.output[since:])
        idx = new.rfind(b"\x1b[7m")
        while idx >= 0:
            window = new[idx:idx + 120]
            if label.encode() in window:
                return True
            idx = new.rfind(b"\x1b[7m", 0, idx)
        return False

    def tab_until_focus(self, label, max_tabs=10):
        """Tab (with settle pumps) until `label` is the focused
        component. Deterministic alternative to counting Tabs: the
        modal focus order is an FTXUI detail the driver should
        observe, not assume."""
        for _ in range(max_tabs):
            since = len(self.session.output)
            self.send("\t")
            self.pump(0.45)
            if self.focus_has(label, since):
                return True
        return False

    def click(self, needle):
        self.pump(0.3)
        pos = self.screen.find(needle)
        if not pos:
            raise PtyFailure(f"cannot click {needle!r}: not on screen.\n{self.screen.text()}")
        x, y = pos[0] + 1, pos[1] + 1  # SGR coords are 1-based
        self.send(f"\x1b[<0;{x};{y}M\x1b[<0;{x};{y}m")

    def click_when_rendered(self, needle, timeout=15):
        """Poll the screen model until `needle` is findable, then
        click at the coordinates the poll found. click() reads the
        model once after a fixed 0.3 s settle; when the target is
        painted by a preceding transition (a view switch, a modal's
        first frame), that single read can land mid-paint — the
        same genus as wait_text (remedy battery: s06's click on the
        re-trashed row failed 'not on screen' after wait_text had
        already seen the name elsewhere on the grid). A target that
        never renders still fails, at the bound.

        The click uses the poll's own position and does NOT
        delegate to click(): the delegation re-read the model after
        click()'s fixed settle, so a transition covering the target
        inside that settle (a modal opening or closing) raised
        'not on screen' for a target the poll had just verified —
        the 15 s bound never engaged (darwin attempt 3, s06: raised
        at 0.24 s, the captured frame a Confirm/Cancel dialog over
        the file rows). Between this helper's find and its send no
        pump intervenes, so the model cannot change in between; the
        coordinates sent are exactly the ones the poll verified."""
        deadline = time.monotonic() + timeout
        while True:
            pos = self.screen.find(needle)
            if pos:
                x, y = pos[0] + 1, pos[1] + 1  # SGR coords are 1-based
                self.send(f"\x1b[<0;{x};{y}M\x1b[<0;{x};{y}m")
                return
            if time.monotonic() >= deadline:
                raise PtyFailure(
                    f"cannot click {needle!r}: not on screen.\n{self.screen.text()}")
            self.pump(0.2)

    def quit(self):
        self.send("q")
        time.sleep(0.3)
        return self.session.close()

    def selected_name(self):
        m = re.search(r"File Inspector:\s+(\S+)", self.screen.text())
        return m.group(1) if m else None

    def wait_selected_name(self, timeout=15):
        """Poll selected_name() until the inspector's name renders,
        up to `timeout` seconds. The expect on 'File Inspector:'
        proves the label painted; the name follows it on the same
        line but is still a separate set of cells that can be in
        flight at the read — the same single-read genus as
        wait_text (census correction, remedy battery: s09's
        sibling-cell check tripped after being classified
        covered). Returns the name, or None at the bound."""
        deadline = time.monotonic() + timeout
        while True:
            name = self.selected_name()
            if name:
                return name
            if time.monotonic() >= deadline:
                return None
            self.pump(0.2)


def check(cond, msg):
    if not cond:
        raise PtyFailure(msg)


# ── Scenarios ────────────────────────────────────────────────────────────

def s01_name_column(binary):
    t = Tui(binary, rows=24, cols=80)
    t.expect_screen("[5/5 items]")
    check(t.wait_text("Name"), "Name header missing at 80x24")
    check(t.wait_text("quarterly_finan"),
          f"file name not visible at 80x24:\n{t.screen.text()}")
    t.quit()
    t2 = Tui(binary, rows=40, cols=120)
    t2.expect_screen("[5/5 items]")
    check(t2.wait_text("Modified"), "Modified column missing at 120x40")
    check(t2.wait_text("quarterly_financial_report.pdf"),
          "full file name not visible at 120x40")
    t2.quit()


def s02_auth_buttons(binary):
    # A taller terminal: at 80x24 the auth modal's alt button row
    # falls below the visible area.
    t = Tui(binary, demo=False, rows=40, cols=120)
    t.expect_screen("Connect Telegram account")
    t.pump(0.8)
    # Activate the Demo button by SGR mouse click. (Keyboard
    # alternative, recorded from the gate run: Tab focus in the
    # auth modal advances irregularly — roughly every second Tab
    # registers a focus move — so a counted-Tab route is not a
    # stable grading signal for this modal; the click proves the
    # F-22 property, that the button is live in the event tree.
    # Enter on Submit/QR would also start a real login attempt,
    # which this scenario must not do.)
    t.click_when_rendered("Explore in Demo")
    t.expect_screen("[5/5 items]")
    t.quit()


def type_verified(t, s):
    """Type `s` into the focused input, verifying by render echo.

    Gate-run evidence: keystrokes sent in one burst right after a
    modal opens are intermittently swallowed whole or lose their
    leading characters (the modal transition eats them), which
    produced both a phantom 'does not exist' for a real file and
    silent no-op activations. The driver therefore sends a short
    head chunk and waits until the app's own frames render it
    before sending the rest; absence from the raw stream means the
    chunk never landed, so resending it cannot duplicate."""
    head = s[:6].encode()
    # F-28 tooling fix (Test & QA): the head check must search only
    # output that arrived AFTER this call began. Searching the whole
    # accumulated stream lets a previous modal's leftover frames
    # satisfy the check for a path that never landed — exactly how
    # the second Upload modal's dead input was masked during the
    # item-3 gate runs (F-28 discrimination, 13 Dec).
    start = len(t.session.output)
    t.send(s[:6])
    # Echo bound 15 s (was 3 s): the property tested is liveness —
    # the echo arrives at all — not latency; no graded claim rests
    # on input echo speed. A dead input (the F-28 defect) echoes
    # never, so it fails at any bound; a live input on a loaded
    # runner can take seconds to be scheduled, and 3 s produced
    # false 'never echoed' failures in the Dec 2026 battery.
    deadline = time.monotonic() + 15.0
    while time.monotonic() < deadline:
        if head in bytes(t.session.output[start:]):
            break
        t.pump(0.25)
    else:
        # No resend: a lagging echo would make a resend duplicate
        # the head and corrupt the path. Fail loudly instead; the
        # repeat count at the gate shows the rate.
        raise PtyFailure(f"input never echoed the typed head {s[:6]!r}")
    t.send(s[6:])
    t.pump(0.4)


def _open_upload_with_path(t, path):
    t.send("u")
    t.expect_screen("Upload & Encrypt")
    t.pump(0.6)  # let the modal's input take focus before typing
    type_verified(t, path)
    # Four counted Tabs reach the button row (path -> pwd ->
    # encrypt -> compress -> row); gate-run evidence: this route
    # fires the Start Upload handler. Intermediate screen text is
    # NOT asserted — the VT screen model mangles long strings
    # (cursor-style escapes render as text), so the scenarios
    # grade on outcomes: the items count and filesystem state.
    for _ in range(4):
        t.send("\t")
    t.pump(0.3)


def wait_focus(t, label, timeout=6.0):
    """Verify-then-act (F-29 discipline): wait until the app's own
    frames render `label` inverted (SGR-7 — the focused element)
    in output that arrived after this call began. The new-output
    restriction is the 80e0870 lesson: leftover frames from a
    previous modal must not satisfy the check. Returns True if
    the focus render was observed."""
    needle = label.encode()
    start = len(t.session.output)
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        new = bytes(t.session.output[start:])
        idx = new.find(b"\x1b[7m")
        while idx != -1:
            if needle in new[idx:idx + 80]:
                return True
            idx = new.find(b"\x1b[7m", idx + 1)
        t.pump(0.25)
    return False


def activate_button_verified(t, label):
    """Activate a modal button by keyboard, only once its focus
    render is observed in the app's frames; then Enter. If focus
    never reaches the button, fail AT that point — not at a
    downstream expect (the F-28/F-29 grading lesson)."""
    if not wait_focus(t, label):
        raise PtyFailure(
            f"focus never reached {label!r} (verify-then-act)")
    t.send("\r")


def tabs_to_button_verified(t, label, max_tabs=8):
    """Advance focus with Tab until the named button renders
    focused, checking new output after each Tab; then leave the
    activation to the caller. For routes that used to count Tabs
    blind: the upload modal's traversal intermittently stalls
    (F-29), and a stall must fail here, attributed, instead of
    surfacing as a downstream timeout."""
    if wait_focus(t, label, timeout=0.5):
        return
    for _ in range(max_tabs):
        t.send("\t")
        if wait_focus(t, label, timeout=1.5):
            return
    raise PtyFailure(
        f"focus traversal never reached {label!r} (F-29 stall)")


def s04_upload(binary):
    t = Tui(binary)
    t.expect_screen("[5/5 items]")
    p1 = os.path.join(t.workdir, "upload_one.txt")
    with open(p1, "w") as f:
        f.write("first upload payload\n")
    _open_upload_with_path(t, p1)
    t.send("\r")
    t.expect_screen("[6/6 items]", timeout=20)
    # Mouse route: SGR click on the rendered Start Upload button.
    p2 = os.path.join(t.workdir, "upload_two.txt")
    with open(p2, "w") as f:
        f.write("second upload payload\n")
    t.send("u")
    t.expect_screen("Upload & Encrypt")
    t.pump(0.6)
    type_verified(t, p2)
    t.click_when_rendered("Start Upload")
    t.expect_screen("[7/7 items]", timeout=20)
    t.quit()


def s04c_upload_qpath(binary):
    """Standing regression for the counted miss (B-2, closed
    26 Dec 2026): the counted route — s04's first-upload
    activation exactly — with a typed path that deliberately
    contains 'q'.

    The mechanism (characterisation in
    runs/2026-12-26-b2-characterisation/): on the pre-F-30 code
    the root CatchEvent's modal branch consumed a typed
    'q'/'Q' under any open modal and called screen.Exit()
    before the character reached the focused Input. The
    counted route typed the harness's randomised temp path
    into the Upload modal; ~1 session in 5 drew a 'q' in the
    tempdir suffix, the process exited cleanly (code 0) as the
    queue drained, and every later Tab went into a dead
    process — the ~23% counted miss, misread for weeks as a
    traversal stall. F-30's rework of that branch is the
    remedy.

    This scenario makes the trigger deterministic: the upload
    file lives in a workdir subdirectory named "qdir", so the
    typed path contains 'q' by construction in every session.
    A single run is therefore a complete regression test: on
    an un-remedied binary the activation never completes
    ([6/6 items] never appears — the process has exited); on
    the remedied tree the 'q' lands as ordinary input content
    and the upload completes.
    """
    t = Tui(binary)
    t.expect_screen("[5/5 items]")
    qdir = os.path.join(t.workdir, "qdir")
    os.makedirs(qdir, exist_ok=True)
    p1 = os.path.join(qdir, "upload_one.txt")
    with open(p1, "w") as f:
        f.write("first upload payload\n")
    _open_upload_with_path(t, p1)
    t.send("\r")
    t.expect_screen("[6/6 items]", timeout=20)
    t.quit()


def type_verified_new_output(t, s):
    """type_verified, but the echo check searches only output
    produced AFTER typing started. QA's discrimination found the
    whole-accumulated-output check is satisfied by a previous
    modal session's leftover frames, which masked the F-28 locus
    during item 3; this variant is the F-28 regression's typing
    discipline. (QA's fix to the shared helper lands alongside;
    this scenario does not wait for it.)"""
    mark = len(t.session.output)
    head = s[:6].encode()
    t.send(s[:6])
    deadline = time.monotonic() + 15.0  # echo bound: see type_verified
    while time.monotonic() < deadline:
        if head in bytes(t.session.output[mark:]):
            break
        t.pump(0.25)
    else:
        raise PtyFailure(f"input never echoed the typed head {s[:6]!r} in new output")
    t.send(s[6:])
    t.pump(0.4)


def _open_upload_with_path_new_output(t, path):
    t.send("u")
    t.expect_screen("Upload & Encrypt")
    t.pump(0.6)
    type_verified_new_output(t, path)
    for _ in range(4):
        t.send("\t")
    t.pump(0.3)


def s04b_upload_reopen(binary):
    # F-28 direct regression: on the second opening of the Upload
    # modal in a session, the path input never received keystrokes
    # (modal-reopen focus defect; QA discrimination pack). Both
    # uploads here use the KEYBOARD route — the mouse route masks
    # the defect, because clicking sets focus directly.
    t = Tui(binary)
    t.expect_screen("[5/5 items]")
    p1 = os.path.join(t.workdir, "reopen_one.txt")
    with open(p1, "w") as f:
        f.write("first upload payload\n")
    _open_upload_with_path_new_output(t, p1)
    t.send("\r")
    t.expect_screen("[6/6 items]", timeout=20)
    # Second open: the regression point. Typing is verified
    # against new output only, so upload 1's frames cannot
    # satisfy the check.
    p2 = os.path.join(t.workdir, "reopen_two.txt")
    with open(p2, "w") as f:
        f.write("second upload payload\n")
    _open_upload_with_path_new_output(t, p2)
    t.send("\r")
    t.expect_screen("[7/7 items]", timeout=20)
    # Download modal, second open: the destination input must
    # accept typing too (same construction, same fix). The reopen
    # is VERIFIED, not assumed (QA rework, Dec 2026 — the blind
    # form failed on darwin in both executions that reached it,
    # and its Linux passes never proved a reopen happened):
    #  * The close is sent as "\x1b\x1b" — the input form the top
    #    handler explicitly accepts as a modal close. A lone Esc
    #    byte sits pending in FTXUI's input parser until its
    #    ~50 ms timeout flush, and any byte sent inside that
    #    window merges with it into an unrecognised Special that
    #    every handler drops: the close, and the byte, are both
    #    eaten. This scenario's settles are pump() calls, which
    #    do not elapse real time, so the blind form's Esc and 'd'
    #    merged routinely — on Linux the modal usually never
    #    closed at all, and the "second open" typing was graded
    #    against the still-open first modal.
    #  * The close is verified by its stream signature: the main
    #    view's items count arriving in output produced AFTER the
    #    close was sent. (The screen model cannot sign a close —
    #    it retains the modal's frame after the app has closed
    #    it; probe-verified against the behavioural read.) If the
    #    signature never arrives, the failure attributes to the
    #    close itself, here, not to a downstream echo poll.
    #  * The typing uses the file's verified discipline
    #    (type_verified_new_output): the head's echo in new
    #    output gates the send, so a focus state other than the
    #    destination input fails AT the send, attributed.
    t.expect_screen("File Inspector:")
    t.send("d")
    t.expect_screen("Download & Decrypt")
    mark = len(t.session.output)
    t.send("\x1b\x1b")  # the close form the top handler accepts
    deadline = time.monotonic() + 15.0
    while time.monotonic() < deadline:
        if b"[7/7 items]" in bytes(t.session.output[mark:]):
            break
        t.pump(0.25)
    else:
        raise PtyFailure("download modal did not close on Escape "
                         "(no main-view frame in new output)")
    t.send("d")
    t.expect_screen("Download & Decrypt")
    type_verified_new_output(t, "zzmark")
    t.send("\x1b")
    t.quit()


def s05_download(binary):
    t = Tui(binary)
    t.expect_screen("[5/5 items]")
    t.expect_screen("File Inspector:")
    name = t.wait_selected_name()
    check(name, "no selected file in the inspector")
    t.send("d")
    t.expect_screen("Download & Decrypt")
    t.send("\t\t")  # dest -> pwd -> button row
    t.pump(0.2)
    t.send("\r")
    t.expect_screen("Downloaded")
    landed = os.path.join(t.workdir, name)
    check(os.path.isfile(landed), f"downloaded file did not materialise at {landed}")
    with open(landed) as f:
        check("TeleVault Demo payload" in f.read(), "downloaded payload content wrong")
    t.quit()


def s06_trash_lifecycle(binary):
    t = Tui(binary)
    t.expect_screen("[5/5 items]")
    t.expect_screen("File Inspector:")
    name = t.wait_selected_name()
    check(name, "no selected file in the inspector")
    # Trash it (demo semantics: flagged, not erased; count stays
    # [5/5]). Confirm is activated by verified keyboard route
    # (verify-then-act, F-29 calibration): the SGR click's
    # coordinates come from the screen model, whose geometry for
    # these modals proved unreliable (the purge Confirm in
    # particular never activated by click in 8/8 graded runs,
    # while the product completes the lifecycle by keyboard —
    # tmux ground truth, F-28 re-run pack).
    t.pump(0.8)  # main view settles before the first keypress
    t.send("x")
    t.expect_screen("Move to Trash")
    activate_button_verified(t, "Confirm")
    t.pump(0.8)
    # The status line is not reliably captured by the screen
    # model; grade on membership: the file must now be listed in
    # the Trash view and the total stays [5/5 items].
    t.expect_screen("[5/5 items]")
    t.send("2")
    t.pump(0.6)
    check(t.wait_text(name), f"trashed file {name} not listed in Trash view")
    # Restore from the Trash view.
    t.send("r")
    t.pump(0.6)
    t.send("1")
    t.pump(0.6)
    check(t.wait_text(name), f"restored file {name} not back in Files view")
    # Trash it again from the Files view...
    t.send("x")
    t.expect_screen("Move to Trash")
    activate_button_verified(t, "Confirm")
    t.pump(0.8)
    # ...then purge permanently from the Trash view (erase -> [4/4]).
    t.send("2")
    t.pump(0.6)
    check(t.wait_text(name), f"re-trashed file {name} not listed in Trash view")
    t.click_when_rendered(name)  # ensure the row is the selected one before 'x'
    t.pump(0.3)
    t.send("x")
    t.expect_screen("Permanently delete")
    activate_button_verified(t, "Confirm")
    t.expect_screen("[4/4 items]")
    check(t.wait_text_absent(name), f"purged file {name} still rendered")
    t.quit()


def s08b_resize_during_transfer(binary):
    t = Tui(binary)
    t.expect_screen("[5/5 items]")
    t.expect_screen("File Inspector:")
    name = t.wait_selected_name()
    check(name, "no selected file in the inspector")
    t.send("d")
    t.expect_screen("Download & Decrypt")
    t.send("\t\t")
    t.pump(0.2)
    t.send("\r")
    # Resize immediately, aiming at the demo worker's progress window.
    saw_progress = "Downloading chunks" in t.screen.text()
    t.session.resize(40, 120)
    t.screen = Screen(40, 120)
    t.expect_screen("Downloaded")
    print(f"  note: progress text observed before resize: {saw_progress}")
    check(os.path.isfile(os.path.join(t.workdir, name)), "file missing after resized download")
    t.quit()


def s09_boundary_40x10(binary):
    t = Tui(binary, rows=10, cols=40)
    t.expect_screen("Terminal too small")
    check(t.wait_text("48x12"), "guard text does not state 48x12")
    rc = t.quit()
    check(rc in (0, None), f"exit after guard quit: {rc}")


def s11_invalid_path(binary):
    t = Tui(binary)
    t.expect_screen("[5/5 items]")
    # Nonexistent path -> the button handler's existence check fires.
    _open_upload_with_path(t, os.path.join(t.tmp, "nope", "missing.bin"))
    t.send("\r")
    t.expect_screen("does not exist")
    check("Upload & Encrypt" in t.screen.text(), "modal closed on invalid path")
    t.send("\x1b")
    # Verify the close before the next case (verify-then-act):
    # the modal's close transition outlasts a fixed 0.4 s settle,
    # and the next case's 'u' + typing then land in the still-open
    # modal, appended to this case's path — the head check fails
    # on the field's tail. The main view's items count is the
    # close's observable signature.
    t.expect_screen("[5/5 items]")
    t.pump(0.2)
    # Metachar path: a single nonexistent path string; nothing may be created.
    marker = os.path.join(t.tmp, "pwned_marker")
    evil = f"{os.path.join(t.tmp, 'x')};touch {marker}"
    _open_upload_with_path(t, evil)
    t.send("\r")
    t.expect_screen("does not exist")
    t.send("\x1b")
    t.expect_screen("[5/5 items]")  # verified close, as above
    t.pump(0.2)
    check(not os.path.exists(marker), f"metachar path executed something: {marker} exists")
    # Directory path — STRICT since F-25: the handler's is_regular_file
    # check rejects it with an error, the modal stays open, and no
    # entry is created (the item count stays [5/5 items]). (Before F-25
    # this case was characterised only: a directory passed exists() and
    # reached the worker.)
    # Activation history on this case: the blind counted-Tab
    # route intermittently overshot to Cancel (gate-run evidence
    # on the verified F-25 binary: 4/5 runs closed the modal with
    # no completion, the Cancel signature); the SGR click that
    # replaced it dismissed the modal without invoking the
    # handler in the F-28 re-run. The route below is the third
    # form: verified traversal (tabs_to_button_verified), which
    # stops the moment Start Upload renders focused — it can
    # neither overshoot blindly nor click a stale coordinate.
    t.send("u")
    t.expect_screen("Upload & Encrypt")
    t.pump(0.6)
    type_verified(t, t.workdir)
    # Verified keyboard activation (F-29 calibration): the SGR
    # click on Start Upload dismissed this modal without invoking
    # the handler in the re-run (no error render, no upload — the
    # F-25 guard was never exercised). Traverse with focus
    # verification, then Enter: the handler is actually reached,
    # or the failure is an attributed F-29 traversal stall.
    tabs_to_button_verified(t, "Start Upload")
    t.send("\r")
    # Observation window 6 s (was 2.5 s): this is a non-arrival
    # assertion — "Upload complete" must NOT appear — so it keeps
    # the fixed-window form by design (a poll-until-absent would
    # pass early and blind the check). The window's property: it
    # must exceed the broken build's worst-case time for the
    # worker to complete and paint under load (near-instant in
    # the gate runs; the Dec 2026 battery showed multi-second
    # load inflation of every render latency), while on the
    # fixed build the completion can never paint at any window
    # length — the handler rejects before the worker starts.
    t.pump(6.0)
    # Outcome form (the handler's "not a regular file" status text
    # is not reliably captured by the screen model — the same
    # status-capture limitation recorded for s06): F-25's behaviour
    # is that the directory is rejected — no upload completes and
    # the modal stays open. On the pre-F-25 code the directory
    # reached the worker and reported Upload complete, so this
    # discriminates the fix.
    check("Upload complete" not in t.screen.text(),
          "directory path reached the worker (Upload complete shown)")
    check("Upload & Encrypt" in t.screen.text(), "modal closed on directory path")
    t.send("\x1b")
    t.quit()


SCENARIOS = {
    "s01_name_column": s01_name_column,
    "s02_auth_buttons": s02_auth_buttons,
    "s04_upload": s04_upload,
    "s04b_upload_reopen": s04b_upload_reopen,
    "s04c_upload_qpath": s04c_upload_qpath,
    "s05_download": s05_download,
    "s06_trash_lifecycle": s06_trash_lifecycle,
    "s08b_resize_during_transfer": s08b_resize_during_transfer,
    "s09_boundary_40x10": s09_boundary_40x10,
    "s11_invalid_path": s11_invalid_path,
}


def main(argv):
    if len(argv) != 3 or argv[1] not in SCENARIOS:
        print(__doc__)
        return 2
    try:
        SCENARIOS[argv[1]](argv[2])
    except PtyFailure as e:
        print(f"FAIL {argv[1]}: {e}")
        return 1
    print(f"PASS {argv[1]}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
