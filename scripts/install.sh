#!/bin/bash
# Bytevite installer for macOS. Usage: ./install.sh   (run from the extracted folder, next to "bytevite/")
# Installs to ~/.bytevite and links ~/.local/bin/bytevite. No admin rights or Homebrew needed.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/bytevite"; [ -d "$SRC" ] || SRC="$HERE"
[ -x "$SRC/bin/bytevite" ] || { echo "bin/bytevite not found next to this script"; exit 1; }
DEST="$HOME/.bytevite"
rm -rf "$DEST"; mkdir -p "$DEST" "$HOME/.local/bin"
cp -R "$SRC/." "$DEST/"
xattr -dr com.apple.quarantine "$DEST" 2>/dev/null || true
ln -sf "$DEST/bin/bytevite" "$HOME/.local/bin/bytevite"
case ":$PATH:" in *":$HOME/.local/bin:"*) ;; *)
  for rc in "$HOME/.zshrc" "$HOME/.bash_profile"; do
    [ -f "$rc" ] || [ "$rc" = "$HOME/.zshrc" ] && echo 'export PATH="$HOME/.local/bin:$PATH"' >> "$rc"
  done
  echo "Added ~/.local/bin to PATH - open a new terminal." ;;
esac
xcode-select -p >/dev/null 2>&1 || echo "NOTE: run 'xcode-select --install' once (macOS SDK needed to link programs)."
"$DEST/bin/bytevite" --version && echo "Bytevite installed."
