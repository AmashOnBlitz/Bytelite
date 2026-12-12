#!/bin/bash
# Bytelite installer for macOS. Usage: ./install.sh   (run from the extracted folder, next to "bytelite/")
# Installs to ~/.bytelite and links ~/.local/bin/bytelite. No admin rights or Homebrew needed.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/bytelite"; [ -d "$SRC" ] || SRC="$HERE"
[ -x "$SRC/bin/bytelite" ] || { echo "bin/bytelite not found next to this script"; exit 1; }
DEST="$HOME/.bytelite"
rm -rf "$DEST"; mkdir -p "$DEST" "$HOME/.local/bin"
cp -R "$SRC/." "$DEST/"
xattr -dr com.apple.quarantine "$DEST" 2>/dev/null || true
ln -sf "$DEST/bin/bytelite" "$HOME/.local/bin/bytelite"
case ":$PATH:" in *":$HOME/.local/bin:"*) ;; *)
  for rc in "$HOME/.zshrc" "$HOME/.bash_profile"; do
    [ -f "$rc" ] || [ "$rc" = "$HOME/.zshrc" ] && echo 'export PATH="$HOME/.local/bin:$PATH"' >> "$rc"
  done
  echo "Added ~/.local/bin to PATH - open a new terminal." ;;
esac
xcode-select -p >/dev/null 2>&1 || echo "NOTE: run 'xcode-select --install' once (macOS SDK needed to link programs)."
"$DEST/bin/bytelite" --version && echo "Bytelite installed."
