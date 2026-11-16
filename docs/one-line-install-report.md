# TeleVault One-Line Installer Audit & Hardening Report

## Executive Summary

The official TeleVault one-line installation command is:

```bash
curl -fsSL https://raw.githubusercontent.com/yahyatoubali/televault/main/scripts/install.sh | bash
```

This audit evaluated [`scripts/install.sh`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/scripts/install.sh) against multi-distribution Linux environments (Ubuntu, Debian, Fedora, Arch, Alpine) and macOS architectures (`x86_64` and `arm64`). Multiple critical failure modes were identified in the baseline implementation—including silent installation of broken binaries on incompatible systems, PATH persistence issues in fresh terminals, rate-limited and stale version resolution, best-effort unverified checksums, duplicate logic blocks, and silent source build crashes when prerequisites were missing.

All findings have been resolved through modular, atomic commits on branch `fix/one-line-install`, verified through containerized testing, backed by a dedicated CI workflow (`.github/workflows/installer.yml`), and validated against the full C++ test suite (11/11 tests passing in `ctest`).

---

## 1. Distribution × Architecture Matrix (Before vs. After)

All local testing was executed in isolated containers and scratch prefixes (preserving host system state).

| Platform | Arch | Baseline Behavior (Before) | Hardened Behavior (After) | Status |
|---|---|---|---|---|
| **Ubuntu 24.04 LTS** | `x86_64` | **Pass**: Installed v4.0.3, on PATH in fresh shell | **Pass**: SHA256 verified, installs v4.0.3, on PATH in fresh shell (`~/.bashrc`), `tvt --version` exits 0 | **PASSED** |
| **Fedora 40** | `x86_64` | **Partial Pass**: Installed v4.0.3; `which` check failed in minimal image; `.bashrc` PATH config only | **Pass**: SHA256 verified, configures `.bash_profile` + `.bashrc`, `tvt --version` succeeds in fresh login shell | **PASSED** |
| **Arch Linux** | `x86_64` | **Fail**: Installed to `~/.local/bin`, but fresh login shell (`su -` / `bash -l`) failed (`tvt: command not found`) due to early-return in Arch default `.bashrc` | **Pass**: Configures both `.bash_profile` and `.bashrc`; fresh login shell and interactive terminal immediately find `tvt` | **PASSED** |
| **Debian 12 (Bookworm)** | `x86_64` | **Silent Failure / Broken**: Glibc is 2.36 (binary requires >=2.38). Installer warned but ignored return code (`|| true`), installed broken binary, and exited 0 | **Pass (Rejected Incompatible Binary)**: Detects `GLIBC_2.38` missing, rejects glibc binary, falls back to source build or exits 1 with clear instructions to install build dependencies | **FIXED** |
| **Alpine Linux 3.20** | `x86_64` (musl) | **Silent Failure / Broken**: Prebuilt glibc binary extracted and installed; execution crashed with missing loader; installer still reported success (`exit 0`) | **Pass (Rejected Musl Mismatch)**: Detects musl libc via `/etc/os-release` / `ldd`, refuses glibc binary, fails fast (exit 1) explaining musl source build requirement | **FIXED** |
| **Omarchy / Arch Host** | `x86_64` | Tested in scratch prefix via `TELEVAULT_INSTALL_DIR`; verified isolated installation without altering root `/usr/local/bin` | **Pass**: Installs to custom prefix, SHA256 verified, `tvt --version` succeeds | **PASSED** |
| **macOS (Darwin)** | `arm64` / `x86_64` | *Cannot run macOS kernels natively on Linux Dell host* | Covered in CI (`macos-14` runner); universal binary fallback and Homebrew dependency check preserved | **CI COVERED** |

---

## 2. Issues Identified & Applied Fixes

### Fix 1: Fail Fast on Missing Prerequisites
- **Baseline Problem**: Missing `curl` or `tar` caused silent failures, dropping into source build without warning.
- **Fix**: Added Step 0 to verify `curl`, `tar`, and SHA256 checksum tools (`sha256sum`, `shasum`, or `openssl`) immediately at script startup. If missing, fails with a clear message and exit code 1.
- **Commit**: [`d392626`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/scripts/install.sh#L12-L29) (`fix(install): fail fast on missing prerequisites (curl, tar, checksum tools)`)

### Fix 2: Fail Fast on Unsupported OS and CPU Architectures
- **Baseline Problem**: Unknown architectures (e.g. `riscv64`, `s390x`) passed through to the download block, resulting in 404 tarball errors before attempting a source build without user notice.
- **Fix**: Validated operating systems (`linux`, `darwin`) and architectures (`x86_64`, `aarch64` / `arm64`). Unknown platforms fail fast with an explicit list of supported release targets and source build documentation links.
- **Commit**: [`ece6c8d`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/scripts/install.sh#L32-L63) (`fix(install): fail fast on unsupported OS and CPU architectures`)

### Fix 3: Rate-Limit Proof Version Resolution (Survives Next Release)
- **Baseline Problem**: Unauthenticated GitHub API call was subject to 60 req/hour rate limiting. When rate-limited, it silently fell back to hardcoded `4.0.3`. On the next release, rate-limited users would inadvertently receive the older version.
- **Fix**: Resolves the latest version by querying the redirect location of `https://github.com/${REPO}/releases/latest` (`curl -fsSLI -o /dev/null -w "%{url_effective}"`). If the redirect tag is unavailable, it queries the GitHub API as a secondary method. If both fail, the installer fails loudly with instructions on specifying a target version explicitly (e.g. `bash -s -- v4.0.3`).
- **Commit**: [`25959d2`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/scripts/install.sh#L66-L95) (`fix(install): resolve latest release via redirect without stale hardcoded fallback`)

### Fix 4: Mandatory Cryptographic Integrity (SHA256)
- **Baseline Problem**: If the remote `.sha256` checksum file failed to download or no checksum tool existed, the installer proceeded unverified.
- **Fix**: Made SHA256 checksum verification strictly mandatory. Missing remote checksums or checksum mismatches immediately abort execution with exit code 1.
- **Commit**: [`0d02266`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/scripts/install.sh#L273-L289) (`fix(install): make SHA256 checksum verification mandatory`)

### Fix 5: Tarball Deduplication & Custom Prefix Support
- **Baseline Problem**: Lines 160–164 and 194–198 duplicated `TARBALL`, `DOWNLOAD_URL`, `CHECKSUM_URL`, and `mktemp -d` traps. `INSTALL_DIR` always overwrote user environment variables.
- **Fix**: Deduplicated definition into a single block. Added support for `TELEVAULT_INSTALL_DIR` (and `INSTALL_DIR` override) for non-destructive scratch installations and packaging tests.
- **Commit**: [`622dc99`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/scripts/install.sh#L99-L115) (`fix(install): deduplicate tarball definition and support custom install directory`)

### Fix 6: Distro Detection & Musl / Glibc Validation
- **Baseline Problem**: The installer did not read `/etc/os-release` and did not prevent broken glibc binaries from being placed into PATH on Debian 12 (glibc 2.36) or Alpine Linux (musl libc), exiting 0 despite execution failures.
- **Fix**:
  1. Detects distribution ID and musl libc via `/etc/os-release` and `ldd`.
  2. Bypasses prebuilt glibc downloads on musl distributions.
  3. Pre-validates extracted binaries using `ldd` and `"$EXTRACTED_DIR/televault" --version` before placing them into `$INSTALL_DIR`. If execution fails, it avoids installing broken files and triggers source fallback.
- **Commits**:
  - [`0b4f006`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/scripts/install.sh#L43-L57) (`fix(install): detect distro via /etc/os-release and handle Alpine/musl and runtime glibc errors`)
  - [`86d9016`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/scripts/install.sh#L45-L57) (`fix(install): parse os-release safely without subshell escaping bugs`)

### Fix 7: Shell Profile PATH Persistence (Interactive & Login Shells)
- **Baseline Problem**: Non-root installs to `~/.local/bin` only exported PATH in the ephemeral subshell. In fresh terminals (e.g. Arch Linux), `tvt` was missing because Arch `.bashrc` contains an early return `[[ $- != *i* ]] && return`.
- **Fix**: `configure_path` updates both login profiles (`~/.bash_profile`, `~/.profile`, `~/.zprofile`) and interactive rc files (`~/.bashrc`, `~/.zshrc`). If writing is prohibited, it prints the exact command required. Fresh login shells and new terminal windows find `tvt` immediately.
- **Commits**:
  - [`467ed3b`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/scripts/install.sh#L137-L198) (`fix(install): configure PATH in shell rc files for ~/.local/bin installs`)
  - [`8d8a3f5`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/scripts/install.sh#L154-L167) (`fix(install): update login profiles (.bash_profile, .zprofile) alongside rc files`)

### Fix 8: Robust Source Build Fallback
- **Baseline Problem**: If binary installation failed, source fallback invoked `sudo` without checking availability and crashed when `git` or `cmake` were absent.
- **Fix**: Verifies `git`, `cmake`, and C++23 compiler availability. Checks root/sudo permissions before running package manager commands. Ensures compilation produced the expected binary and verifies `tvt --version` before exiting.
- **Commit**: [`2f14a20`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/scripts/install.sh#L225-L255) (`fix(install): strengthen source build fallback prerequisites and validation`)

### Fix 9: Test Harness Overrides
- **Fix**: Allowed `TELEVAULT_REPO` override to test network and release edge cases without modifying production code.
- **Commit**: [`7bdc84f`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/scripts/install.sh#L10) (`fix(install): allow TELEVAULT_REPO override for testing`)

---

## 3. Continuous Integration Workflow Added

Workflow added at [`.github/workflows/installer.yml`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/.github/workflows/installer.yml):
- **Triggers**:
  - Push to `main`, `master`, `dev` touching `scripts/install.sh` or `.github/workflows/installer.yml`
  - Pull requests targeting `main`, `master`, `dev` touching the installer
  - Release tags (`v*`)
  - Manual dispatch (`workflow_dispatch`)
- **Host Matrix**:
  - `ubuntu-24.04` (Linux x86_64 host runner)
  - `macos-14` (macOS Apple Silicon host runner)
- **Container Matrix** (executing via Docker on `ubuntu-24.04`):
  - `ubuntu:24.04` (glibc 2.39 — verified clean binary installation)
  - `fedora:40` (glibc 2.39 — verified clean binary installation)
  - `archlinux:latest` (glibc 2.40 — verified clean binary installation & PATH setup)
  - `debian:bookworm` (glibc 2.36 — verified failure on glibc mismatch without installing broken binaries)
  - `alpine:latest` (musl libc — verified rejection of glibc binary)
- **Assertions**:
  - Serves local `install.sh` over HTTP and executes `curl -fsSL ... | bash` as a standard user.
  - Verifies cryptographic SHA256 checksum confirmation in output.
  - Asserts that no unexpected fallback to source build occurs on Tier-1 release platforms.
  - Spawns a fresh login shell (`bash -l -c "tvt --version"` / `zsh -l -c "tvt --version"`) to ensure PATH is active.

**Commit**: [`44ecd6c`](file:///home/yahyatoubali/.t3/worktrees/televault/t3-e5cf3451-b47453093ce63cd5/.github/workflows/installer.yml) (`ci: add installer verification workflow for host runners and containers`)

---

## 4. Unsupported Configurations & Limitations

1. **Older Linux Distributions (glibc < 2.38)**:
   - *Systems*: Debian 12 (Bookworm, glibc 2.36), Ubuntu 22.04 LTS (Jammy, glibc 2.35).
   - *Status*: The official prebuilt Linux binary is built on Ubuntu 24.04 and linked against glibc 2.38+. It cannot execute on older glibc systems.
   - *Mitigation*: The installer cleanly detects the incompatibility and refuses to install broken binaries. Users on Debian 12 / Ubuntu 22.04 must build from source with a modern C++23 toolchain or use Docker.
2. **Alpine Linux / Musl Distributions**:
   - *Status*: Official pre-built binaries are compiled against GNU C Library (`glibc`). Musl libc does not provide binary compatibility.
   - *Mitigation*: Installer explicitly identifies Alpine/musl and refuses to copy glibc binaries into place.
3. **macOS Host Local Testing**:
   - *Status*: The local development host is an x86_64 Arch Linux workstation (Dell); macOS cannot be run locally without hardware.
   - *Mitigation*: Full validation of macOS Darwin arm64 is enforced through the GitHub Actions `macos-14` runner in `.github/workflows/installer.yml`.

---

## 5. Verification Checklist

- [x] Full test suite remains 100% green (`ctest --test-dir build` passes 11/11 tests).
- [x] Version resolution follows GitHub redirect without unauthenticated rate-limit exposure or hardcoded stale fallbacks.
- [x] Explicit version argument (`bash install.sh v4.0.3`) remains fully functional.
- [x] Cryptographic SHA256 integrity verification is mandatory.
- [x] Shell profile updates configure both `.bashrc` / `.zshrc` and login profiles (`.bash_profile`, `.profile`).
- [x] Early prerequisite checks for `curl`, `tar`, and SHA256 utilities.
- [x] Alpine/musl and outdated glibc environments fail cleanly rather than leaving unusable binaries on PATH.
- [x] Dedicated CI workflow runs the installer pipeline via `curl | bash` in both host runners and container environments.
- [x] All commits committed to `fix/one-line-install` with clean messages.
