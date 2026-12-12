# CLI harness (F-13b)

Binary-level scenarios for the built `televault` binary, driven by
`cli_harness.py` (Python 3 stdlib only — python3 availability on the
builder is a recorded requirement). Each scenario is registered as its
own ctest entry (`cli_<scenario>`) so failures localise.

Registered now: `version_matches` (expected version passed from CMake's
project version), `whoami_unauthenticated`, `parse_error_exit_code`,
`logout_clears_state` (F-5's regression test — registered when F-5's
fix was written).

Explicit-run only (not in ctest): `tdlib_dir_tightened_on_start` —
F-4's G-2 db-dir evidence; it only means anything against the
TDLib-ON binary, so it is invoked by hand during F-4's gate evidence.

Not registered, by design: `push_pull_roundtrip_fake` and
`setup_rejects_public_channel`. The CLI binary's transport is the
concrete TelegramClient, so these need a faked-transport test-entry
build that does not exist yet; the equivalent coverage lives in the
in-process suites (test_index_isolation, and F-10's/F-12's suites when
they land). They are listed here so the gap is explicit, not silent.
