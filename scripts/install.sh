#!/usr/bin/env bash
set -euo pipefail

# ── TeleVault Universal One-Liner Installer ──────────────────────────────────
# Automatically detects OS (Linux, macOS) and CPU architecture (x86_64, aarch64,
# arm64), downloads the official pre-built binary release from GitHub, verifies
# SHA256 cryptographic integrity, and installs the 'televault' & 'tvt' binaries.
# ─────────────────────────────────────────────────────────────────────────────

REPO="yahyatoubali/televault"

# 0. Check Essential Prerequisites
if ! command -v curl >/dev/null 2>&1; then
    echo "❌ Error: 'curl' is required to run the TeleVault installer." >&2
    echo "   Please install 'curl' using your package manager and re-run." >&2
    exit 1
fi

if ! command -v tar >/dev/null 2>&1; then
    echo "❌ Error: 'tar' is required to extract TeleVault archive releases." >&2
    echo "   Please install 'tar' using your package manager and re-run." >&2
    exit 1
fi

if ! command -v sha256sum >/dev/null 2>&1 && ! command -v shasum >/dev/null 2>&1 && ! command -v openssl >/dev/null 2>&1; then
    echo "❌ Error: A SHA256 verification utility ('sha256sum', 'shasum', or 'openssl') is required." >&2
    echo "   Please install coreutils, perl-digest-sha, or openssl and re-run." >&2
    exit 1
fi

# 1. Detect OS
OS="$(uname -s | tr '[:upper:]' '[:lower:]')"
case "$OS" in
    linux)  OS="linux" ;;
    darwin) OS="darwin" ;;
    *)
        echo "❌ Error: Unsupported operating system: $OS" >&2
        echo "   Supported operating systems: Linux, macOS (darwin)" >&2
        exit 1
        ;;
esac

DISTRO_ID=""
DISTRO_NAME=""
IS_MUSL=false

if [ "$OS" = "linux" ]; then
    if [ -f /etc/os-release ]; then
        DISTRO_ID="$(grep -E '^ID=' /etc/os-release | head -n1 | cut -d= -f2 | tr -d '"'"'" | tr '[:upper:]' '[:lower:]')"
        DISTRO_NAME="$(grep -E '^PRETTY_NAME=' /etc/os-release | head -n1 | cut -d= -f2 | tr -d '"'"'")"
    fi
    if [ "$DISTRO_ID" = "alpine" ] || [ -f /etc/alpine-release ]; then
        IS_MUSL=true
    elif command -v ldd >/dev/null 2>&1 && ldd --version 2>&1 | grep -iq musl; then
        IS_MUSL=true
    fi
fi

# 2. Detect CPU Architecture
RAW_ARCH="$(uname -m)"
case "$RAW_ARCH" in
    x86_64|amd64)
        ARCH="x86_64"
        ;;
    aarch64|arm64)
        if [ "$OS" = "darwin" ]; then
            ARCH="arm64"
        else
            ARCH="aarch64"
        fi
        ;;
    *)
        echo "❌ Error: Unsupported CPU architecture '$RAW_ARCH'." >&2
        echo "   Official pre-built binaries are supported for: x86_64, aarch64 (arm64)." >&2
        echo "   To build TeleVault from source on '$RAW_ARCH', see: https://github.com/${REPO}#building-from-source" >&2
        exit 1
        ;;
esac

# 3. Determine Version
VERSION="${1:-}"
if [ -z "$VERSION" ]; then
    echo "🔍 Fetching latest TeleVault release version from GitHub..."
    # Prefer following releases/latest redirect to avoid unauthenticated API rate limits (60 req/hr)
    REDIRECT_URL=$(curl -fsSLI -o /dev/null -w "%{url_effective}" "https://github.com/${REPO}/releases/latest" 2>/dev/null || true)
    REDIRECT_URL="${REDIRECT_URL%/}"
    LATEST_TAG="${REDIRECT_URL##*/}"

    if [ -n "$LATEST_TAG" ] && [ "$LATEST_TAG" != "latest" ] && [ "$LATEST_TAG" != "releases" ]; then
        VERSION="${LATEST_TAG#v}"
    else
        # Fallback to GitHub API if redirect did not yield tag
        LATEST_TAG=$(curl -sSL -H "Accept: application/vnd.github.v3+json" \
            "https://api.github.com/repos/${REPO}/releases/latest" 2>/dev/null \
            | grep -m1 '"tag_name":' | sed -E 's/.*"tag_name":[[:space:]]*"([^"]+)".*/\1/' || true)
        if [ -n "$LATEST_TAG" ] && [ "$LATEST_TAG" != "null" ]; then
            VERSION="${LATEST_TAG#v}"
        fi
    fi

    if [ -z "$VERSION" ]; then
        echo "❌ Error: Failed to resolve the latest TeleVault release version from GitHub." >&2
        echo "   Please check your network connection or specify a version explicitly, e.g.:" >&2
        echo "     curl -fsSL https://raw.githubusercontent.com/${REPO}/main/scripts/install.sh | bash -s -- v4.0.3" >&2
        exit 1
    fi
else
    VERSION="${VERSION#v}"
fi

echo "🛡️  TeleVault Universal Installer v${VERSION}"
echo "   Platform: ${OS}-${ARCH} (${RAW_ARCH})"

# 4. Determine Install Destination
if [ -n "${TELEVAULT_INSTALL_DIR:-}" ]; then
    INSTALL_DIR="$TELEVAULT_INSTALL_DIR"
elif [ -n "${INSTALL_DIR:-}" ]; then
    INSTALL_DIR="$INSTALL_DIR"
elif [ "$OS" = "darwin" ]; then
    if [ -d "/opt/homebrew/bin" ] && [ -w "/opt/homebrew/bin" ]; then
        INSTALL_DIR="/opt/homebrew/bin"
    elif [ -w "/usr/local/bin" ] || [ "$(id -u)" -eq 0 ]; then
        INSTALL_DIR="/usr/local/bin"
    else
        INSTALL_DIR="${HOME}/.local/bin"
    fi
else
    if [ "$(id -u)" -eq 0 ] || [ -w "/usr/local/bin" ]; then
        INSTALL_DIR="/usr/local/bin"
    else
        INSTALL_DIR="${HOME}/.local/bin"
    fi
fi

mkdir -p "$INSTALL_DIR" 2>/dev/null || true

configure_path() {
    local dir="$1"

    # Ensure INSTALL_DIR is in the current execution PATH
    case ":${PATH:-}:" in
        *":$dir:"*) ;;
        *)
            export PATH="$dir:$PATH"
            ;;
    esac

    # If installing into user directory (~/.local/bin or ~/bin), persist to shell rc files
    if [ "$dir" = "${HOME}/.local/bin" ] || [ "$dir" = "${HOME}/bin" ]; then
        local path_entry="export PATH=\"${dir}:\$PATH\""
        local updated_any=false
        local target_rcs=()

        if [ -f "$HOME/.bashrc" ]; then
            target_rcs+=("$HOME/.bashrc")
        fi
        if [ -f "$HOME/.zshrc" ]; then
            target_rcs+=("$HOME/.zshrc")
        fi
        if [ -f "$HOME/.profile" ] && [ ${#target_rcs[@]} -eq 0 ]; then
            target_rcs+=("$HOME/.profile")
        fi

        # If no rc file exists, default based on SHELL or create .bashrc
        if [ ${#target_rcs[@]} -eq 0 ]; then
            if [ -n "${SHELL:-}" ] && [[ "$SHELL" == *"zsh"* ]]; then
                target_rcs+=("$HOME/.zshrc")
            else
                target_rcs+=("$HOME/.bashrc")
            fi
        fi

        for rc in "${target_rcs[@]}"; do
            if [ -f "$rc" ] && grep -qsE "(\.local/bin|${dir})" "$rc"; then
                updated_any=true
            else
                if ( [ -w "$rc" ] || [ ! -e "$rc" -a -w "$(dirname "$rc")" ] ) 2>/dev/null; then
                    {
                        echo ""
                        echo "# Added by TeleVault installer"
                        echo "$path_entry"
                    } >> "$rc" 2>/dev/null && updated_any=true && echo "ℹ️  Added $dir to PATH in $(basename "$rc")"
                fi
            fi
        done

        if [ "$updated_any" = "false" ]; then
            echo ""
            echo "⚠️  Could not automatically update shell configuration ($HOME/.bashrc / $HOME/.zshrc)."
            echo "   Please add $dir to your PATH in your shell configuration:"
            echo "     $path_entry"
            echo ""
        fi
    fi
}

configure_path "$INSTALL_DIR"

install_file() {
    local src="$1"
    local dest="$2"
    mkdir -p "$(dirname "$dest")" 2>/dev/null || sudo mkdir -p "$(dirname "$dest")"
    if [ -w "$(dirname "$dest")" ]; then
        cp -f "$src" "$dest"
        chmod +x "$dest"
    else
        sudo cp -f "$src" "$dest"
        sudo chmod +x "$dest"
    fi
}

install_symlink() {
    local target="$1"
    local link="$2"
    if [ -w "$(dirname "$link")" ]; then
        ln -sf "$target" "$link"
    else
        sudo ln -sf "$target" "$link"
    fi
}

install_linux_build_deps() {
    # Best-effort per-distro dependency install for source fallback.
    # Runtime libs needed by pre-built binaries: openssl, zstd, blake3, fuse3.
    # Build-time: cmake, g++-14/clang, ssl/zstd/blake3/boost/fuse dev packages.
    local SUDO_CMD=""
    if [ "$(id -u)" -ne 0 ]; then
        if command -v sudo >/dev/null 2>&1; then
            SUDO_CMD="sudo"
        else
            echo "❌ Error: Root or sudo access is required to install build dependencies automatically." >&2
            return 1
        fi
    fi

    if command -v apt-get >/dev/null 2>&1; then
        echo "==> Installing build dependencies via apt..."
        $SUDO_CMD apt-get update -qq || true
        $SUDO_CMD apt-get install -y -qq git cmake g++-14 pkg-config libssl-dev libzstd-dev libblake3-dev libboost-dev libfuse3-dev 2>/dev/null \
            || $SUDO_CMD apt-get install -y -qq git cmake g++ pkg-config libssl-dev libzstd-dev libboost-dev libfuse3-dev || true
    elif command -v dnf >/dev/null 2>&1; then
        echo "==> Installing build dependencies via dnf..."
        $SUDO_CMD dnf install -y -q git cmake gcc-c++ pkg-config openssl-devel libzstd-devel blake3-devel boost-devel fuse3-devel || true
    elif command -v pacman >/dev/null 2>&1; then
        echo "==> Installing build dependencies via pacman..."
        $SUDO_CMD pacman -Sy --noconfirm --needed git cmake gcc pkg-config openssl zstd libblake3 boost fuse3 || true
    elif command -v apk >/dev/null 2>&1; then
        echo "==> Installing build dependencies via apk (musl: source build required)..."
        $SUDO_CMD apk add --no-cache git cmake g++ make pkgconfig openssl-dev zstd-dev blake3-dev boost-dev fuse3-dev linux-headers || true
    elif command -v zypper >/dev/null 2>&1; then
        echo "==> Installing build dependencies via zypper..."
        $SUDO_CMD zypper install -y git cmake gcc14-c++ pkg-config libopenssl-devel libzstd-devel libblake3-devel boost-devel fuse3-devel || true
    else
        echo "⚠️  Unknown package manager. Please install manually: git, cmake, C++23 compiler (g++-14), openssl, zstd, blake3, boost, fuse3." >&2
    fi
}

check_runtime_deps() {
    # Check if the pre-built glibc binary cannot run here
    # (e.g. Alpine/musl, old glibc, or missing libblake3/libfuse3).
    local bin="$1"
    if [ "$IS_MUSL" = "true" ]; then
        echo "⚠️  Alpine/musl detected: pre-built glibc binary is not compatible." >&2
        return 1
    fi
    if command -v ldd >/dev/null 2>&1; then
        local ldd_output
        ldd_output="$(ldd "$bin" 2>&1 || true)"
        if echo "$ldd_output" | grep -qE "not found|version \`GLIBC_"; then
            echo "⚠️  Missing runtime libraries or incompatible libc for pre-built binary:" >&2
            echo "$ldd_output" | grep -E "not found|version \`GLIBC_" >&2 || true
            echo "   Install runtime dependencies for your distribution, e.g.:" >&2
            case "$DISTRO_ID" in
                ubuntu|debian)
                    echo "     sudo apt update && sudo apt install -y libssl3 libzstd1 libblake3-dev libfuse3-3" >&2
                    ;;
                fedora|rhel|centos)
                    echo "     sudo dnf install -y openssl-libs libzstd fuse3-libs" >&2
                    ;;
                arch|manjaro|endeavouros)
                    echo "     sudo pacman -S --needed openssl zstd libblake3 fuse3" >&2
                    ;;
                alpine)
                    echo "     Pre-built glibc binary is not supported on Alpine (musl)." >&2
                    ;;
                *)
                    echo "     OpenSSL 3, zstd, libblake3, and fuse3" >&2
                    ;;
            esac
            return 1
        fi
    fi
    return 0
}

verify_sha256() {
    local checksum_file="$1"
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum -c "$checksum_file"
    elif command -v shasum >/dev/null 2>&1; then
        shasum -a 256 -c "$checksum_file"
    elif command -v openssl >/dev/null 2>&1; then
        # Manual verify via openssl when neither sha256sum nor shasum exists
        local expected actual file
        expected="$(awk '{print $1}' "$checksum_file")"
        file="$(awk '{print $2}' "$checksum_file")"
        # checksum file may prefix with '*' for binary mode; strip it
        file="${file#\*}"
        actual="$(openssl dgst -sha256 "$file" | awk '{print $NF}')"
        if [ "$expected" = "$actual" ]; then
            echo "${file}: OK"
            return 0
        else
            echo "${file}: FAILED (expected $expected, got $actual)" >&2
            return 1
        fi
    else
        echo "❌ Error: No SHA256 checksum utility found ('sha256sum', 'shasum', or 'openssl')." >&2
        return 1
    fi
}

TARBALL="televault-v${VERSION}-${OS}-${ARCH}.tar.gz"
DOWNLOAD_URL="https://github.com/${REPO}/releases/download/v${VERSION}/${TARBALL}"
CHECKSUM_URL="${DOWNLOAD_URL}.sha256"

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

DOWNLOAD_SUCCESS=false

if [ "$IS_MUSL" = "true" ]; then
    echo "⚠️  Alpine Linux / musl libc detected: official pre-built binaries require glibc." >&2
    echo "   TeleVault must be compiled from source on musl distributions." >&2
else
    echo "==> Checking for pre-built release: ${TARBALL}..."
    if curl -sSL -f "$DOWNLOAD_URL" -o "$TMP_DIR/$TARBALL" 2>/dev/null; then
        DOWNLOAD_SUCCESS=true
    elif [ "$OS" = "darwin" ]; then
        # Fallback to universal binary on macOS
        TARBALL="televault-v${VERSION}-darwin-universal.tar.gz"
        DOWNLOAD_URL="https://github.com/${REPO}/releases/download/v${VERSION}/${TARBALL}"
        CHECKSUM_URL="${DOWNLOAD_URL}.sha256"
        echo "==> Checking for macOS Universal release: ${TARBALL}..."
        if curl -sSL -f "$DOWNLOAD_URL" -o "$TMP_DIR/$TARBALL" 2>/dev/null; then
            DOWNLOAD_SUCCESS=true
        fi
    fi
fi

if [ "$DOWNLOAD_SUCCESS" = "true" ]; then
    echo "==> Verifying SHA256 checksum..."
    if ! curl -sSL -f "$CHECKSUM_URL" -o "$TMP_DIR/${TARBALL}.sha256"; then
        echo "❌ Error: Remote checksum file not found at ${CHECKSUM_URL}." >&2
        echo "   Refusing to install unverified binary release." >&2
        exit 1
    fi

    cd "$TMP_DIR"
    if verify_sha256 "${TARBALL}.sha256"; then
        echo "✓ SHA256 checksum verified successfully."
    else
        echo "❌ Error: Checksum verification failed! File may have been corrupted or tampered with." >&2
        exit 1
    fi
    cd - >/dev/null

    echo "==> Installing binaries to ${INSTALL_DIR}..."
    tar -xzf "$TMP_DIR/$TARBALL" -C "$TMP_DIR"
    EXTRACTED_DIR="$TMP_DIR/${TARBALL%.tar.gz}"

    if [ ! -f "$EXTRACTED_DIR/televault" ]; then
        # Fallback if tarball contains root files directly
        EXTRACTED_DIR="$TMP_DIR"
    fi
    if [ ! -f "$EXTRACTED_DIR/televault" ]; then
        echo "❌ Extracted archive is missing 'televault' binary ($EXTRACTED_DIR)." >&2
        echo "   Falling back to source build..." >&2
    elif ! check_runtime_deps "$EXTRACTED_DIR/televault" || ! "$EXTRACTED_DIR/televault" --version >/dev/null 2>&1; then
        echo "⚠️  Pre-built binary cannot execute on this system. Falling back to source build..." >&2
    else
        install_file "$EXTRACTED_DIR/televault" "$INSTALL_DIR/televault"
        install_symlink "$INSTALL_DIR/televault" "$INSTALL_DIR/tvt"

        echo ""
        echo "🎉 TeleVault v${VERSION} installed successfully!"
        echo "   Binary:  ${INSTALL_DIR}/televault"
        echo "   Symlink: ${INSTALL_DIR}/tvt"
        echo ""
        if command -v tvt >/dev/null 2>&1; then
            tvt --version || true
        else
            "$INSTALL_DIR/tvt" --version || true
        fi
        echo ""
        echo "Quick Start:"
        echo "  1) tvt login      # Authenticate Telegram session"
        echo "  2) tvt setup      # Connect storage channel"
        echo "  3) tvt tui        # Launch GUI-grade Terminal UI"
        echo "  4) tvt push <f>   # Upload & encrypt file"
        echo "  5) tvt ls         # List vault contents"
        exit 0
    fi
fi

# Fallback: Build from source if pre-built binary is unavailable or incompatible
echo "ℹ️  Attempting to build TeleVault from source (C++23 Native)..."

if [ "$OS" = "darwin" ]; then
    if ! command -v brew >/dev/null 2>&1; then
        echo "❌ Error: Homebrew is required on macOS to build TeleVault from source." >&2
        echo "   Please install Homebrew from https://brew.sh and re-run." >&2
        exit 1
    fi
    echo "==> Installing / updating dependencies via Homebrew..."
    # NOTE: tdlib is fetched via CMake FetchContent; there is no brew
    # formula for it, so it must not be listed here.
    brew install cmake boost openssl@3 zstd pkg-config || true
    export PKG_CONFIG_PATH="/opt/homebrew/opt/openssl@3/lib/pkgconfig:/usr/local/opt/openssl@3/lib/pkgconfig:${PKG_CONFIG_PATH:-}"
else
    install_linux_build_deps || true
fi

# Verify build prerequisites
for _tool in git cmake; do
    if ! command -v "$_tool" >/dev/null 2>&1; then
        echo "❌ Error: Required tool '$_tool' is not installed." >&2
        echo "   Please install '$_tool' using your package manager and re-run." >&2
        exit 1
    fi
done

if ! command -v c++ >/dev/null 2>&1 && ! command -v g++ >/dev/null 2>&1 && ! command -v clang++ >/dev/null 2>&1; then
    echo "❌ Error: No C++23 compiler found (need g++-14 or clang++-18)." >&2
    echo "   Please install a modern C++ compiler and re-run." >&2
    exit 1
fi

SRC_DIR="$TMP_DIR/source"
echo "==> Fetching TeleVault source (tag v${VERSION}, fallback: main)..."
if ! git clone --depth 1 -b "v${VERSION}" "https://github.com/${REPO}.git" "$SRC_DIR" 2>/dev/null; then
    git clone --depth 1 -b main "https://github.com/${REPO}.git" "$SRC_DIR"
fi

echo "==> Compiling TeleVault..."
CORES=$(getconf _NPROCESSORS_ONLN 2>/dev/null || nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)
cmake -B "$SRC_DIR/build" -S "$SRC_DIR" \
    -DCMAKE_BUILD_TYPE=Release \
    -DTV_BUILD_TDLIB=ON \
    -DTV_BUILD_TUI=ON \
    -DTV_BUILD_TESTS=OFF

cmake --build "$SRC_DIR/build" -j"$CORES"

if [ ! -f "$SRC_DIR/build/src/televault" ]; then
    echo "❌ Error: Compilation failed; 'televault' binary was not produced." >&2
    exit 1
fi

echo "==> Installing to ${INSTALL_DIR}..."
install_file "$SRC_DIR/build/src/televault" "$INSTALL_DIR/televault"
install_symlink "$INSTALL_DIR/televault" "$INSTALL_DIR/tvt"

if ! "$INSTALL_DIR/tvt" --version >/dev/null 2>&1; then
    echo "❌ Error: Installed binary failed to run." >&2
    exit 1
fi

echo ""
echo "🎉 TeleVault v${VERSION} compiled and installed successfully!"
echo "   Binary:  ${INSTALL_DIR}/televault"
echo "   Symlink: ${INSTALL_DIR}/tvt"
echo ""
if command -v tvt >/dev/null 2>&1; then
    tvt --version
else
    "$INSTALL_DIR/tvt" --version
fi
