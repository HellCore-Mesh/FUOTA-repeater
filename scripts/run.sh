#!/bin/sh
# Linux / macOS launcher for scripts/builder.py (used by the VS Code tasks).
# Installs what is missing on the host: Python 3 + venv, and for "test" a C compiler.
set -e
cd "$(dirname "$0")/.."

SUDO=""
[ "$(id -u)" != "0" ] && command -v sudo >/dev/null 2>&1 && SUDO="sudo"

pkg_install() {   # $1 = what (python|cc|git)
  echo "==> Installing missing component: $1"
  if command -v apt-get >/dev/null 2>&1; then
    $SUDO apt-get update
    if [ "$1" = python ]; then $SUDO apt-get install -y python3 python3-venv python3-pip
    elif [ "$1" = git ]; then $SUDO apt-get install -y git
    else $SUDO apt-get install -y build-essential; fi
  elif command -v dnf >/dev/null 2>&1; then
    if [ "$1" = python ]; then $SUDO dnf install -y python3 python3-pip
    elif [ "$1" = git ]; then $SUDO dnf install -y git
    else $SUDO dnf install -y gcc gcc-c++ make; fi
  elif command -v pacman >/dev/null 2>&1; then
    if [ "$1" = python ]; then $SUDO pacman -S --noconfirm --needed python python-pip
    elif [ "$1" = git ]; then $SUDO pacman -S --noconfirm --needed git
    else $SUDO pacman -S --noconfirm --needed base-devel; fi
  elif command -v zypper >/dev/null 2>&1; then
    if [ "$1" = python ]; then $SUDO zypper install -y python3 python3-pip
    elif [ "$1" = git ]; then $SUDO zypper install -y git
    else $SUDO zypper install -y gcc gcc-c++ make; fi
  elif [ "$(uname)" = "Darwin" ]; then
    if [ "$1" = cc ] || [ "$1" = git ]; then xcode-select --install || true; echo "Finish the Xcode tools install, then run the task again."; exit 1; fi
    if ! command -v brew >/dev/null 2>&1; then
      echo "==> Installing Homebrew (needed for Python)"
      /bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"
      eval "$(/opt/homebrew/bin/brew shellenv 2>/dev/null || /usr/local/bin/brew shellenv)"
    fi
    brew install python
  else
    echo "ERROR: unknown package manager - please install $1 manually"; exit 1
  fi
}

py_ok() { command -v python3 >/dev/null 2>&1 && python3 -c 'import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)'; }

if ! py_ok; then pkg_install python; fi
if [ ! -x .venv/bin/python ] && ! python3 -c 'import venv, ensurepip' >/dev/null 2>&1; then
  pkg_install python          # Debian/Ubuntu: python3-venv
fi

# PlatformIO fetches some MeshCore dependencies (Adafruit nRF52 core, CustomLFS) with git
case "$1" in setup|build|test) command -v git >/dev/null 2>&1 || pkg_install git ;; esac

case "$1" in
  test)
    command -v cc >/dev/null 2>&1 && command -v c++ >/dev/null 2>&1 || pkg_install cc ;;
  flash|upload|monitor)
    if [ "$(uname)" = "Linux" ]; then
      grp=dialout; getent group uucp >/dev/null 2>&1 && ! getent group dialout >/dev/null 2>&1 && grp=uucp
      if ! id -nG | grep -qw "$grp"; then
        echo "==> Adding $USER to group '$grp' for USB serial access (log out and in once afterwards)"
        $SUDO usermod -aG "$grp" "$USER" || true
      fi
    fi ;;
esac

exec python3 scripts/builder.py "$@"
