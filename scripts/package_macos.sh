#!/bin/bash
# Builds Bytelite on macOS (Homebrew LLVM/LLD) and packages a self-contained tar.gz/zip.
# Usage: scripts/package_macos.sh
set -eu

# --- Homebrew env (ssh sessions often lack it) ---
for b in /opt/homebrew/bin/brew /usr/local/bin/brew; do
  if [ -x "$b" ]; then eval "$("$b" shellenv)"; break; fi
done
command -v brew >/dev/null || { echo "Homebrew not found"; exit 1; }
for p in cmake ninja llvm lld zstd zlib; do
  brew list "$p" >/dev/null 2>&1 || brew install "$p"
done

# --- Locate repo (this script lives in <repo>/scripts) ---
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

LLVM="$(brew --prefix llvm)"
LLDP="$(brew --prefix lld)"
LLD_CMAKE="$LLDP/lib/cmake/lld"
[ -d "$LLD_CMAKE" ] || LLD_CMAKE="$LLVM/lib/cmake/lld"

# --- Configure / build / test ---
BUILD="$ROOT/out/macos/build/macos-release"
cmake --preset macos-release \
  -DCMAKE_C_COMPILER="$LLVM/bin/clang" \
  -DCMAKE_CXX_COMPILER="$LLVM/bin/clang++" \
  -DBYTELET_LLVM_ROOT="$LLVM" \
  -DLLD_DIR="$LLD_CMAKE" \
  -DCMAKE_PREFIX_PATH="$(brew --prefix zstd);$(brew --prefix zlib);$LLDP" \
  -DCMAKE_EXE_LINKER_FLAGS="-L$LLVM/lib/c++ -Wl,-rpath,$LLVM/lib/c++"
cmake --build "$BUILD" -j"$(sysctl -n hw.ncpu)"
ctest --test-dir "$BUILD" --output-on-failure || echo "WARNING: some tests failed (continuing)"

# --- Install into a staging dir ---
STAGE="$ROOT/out/macos/stage/bytelite"
rm -rf "$STAGE"
cmake --install "$BUILD" --prefix "$STAGE"

# --- Bundle Homebrew dylibs so end users need nothing installed ---
LIB="$STAGE/lib"; mkdir -p "$LIB"
SEARCH=("$LLVM/lib" "$LLVM/lib/c++" "$LLVM/lib/unwind" "$LLDP/lib" "$(brew --prefix zstd)/lib" "$(brew --prefix zlib)/lib" "$(brew --prefix)/lib")
resolve() {  # $1 = dep path as recorded in binary
  case "$1" in
    @rpath/*|@loader_path/*|@executable_path/*)
      n="$(basename "$1")"
      for d in "${SEARCH[@]}"; do [ -f "$d/$n" ] && { echo "$d/$n"; return; }; done ;;
    *) [ -f "$1" ] && echo "$1" ;;
  esac
}
QUEUE=("$STAGE/bin/bytelite"); i=0
while [ $i -lt ${#QUEUE[@]} ]; do
  f="${QUEUE[$i]}"; i=$((i+1))
  chmod u+w "$f"
  while read -r dep; do
    case "$dep" in /usr/lib/*|/System/*) continue;; esac
    src="$(resolve "$dep" || true)"
    [ -n "$src" ] || { echo "WARN: cannot resolve $dep (needed by $f)"; continue; }
    n="$(basename "$src")"
    if [ ! -f "$LIB/$n" ]; then
      cp -L "$src" "$LIB/$n"; chmod u+w "$LIB/$n"
      install_name_tool -id "@rpath/$n" "$LIB/$n"
      install_name_tool -add_rpath "@loader_path" "$LIB/$n" 2>/dev/null || true
      QUEUE+=("$LIB/$n")
    fi
    [ "$dep" = "@rpath/$n" ] || install_name_tool -change "$dep" "@rpath/$n" "$f"
  done < <(otool -L "$f" | tail -n +2 | awk '{print $1}')
done
install_name_tool -add_rpath "@executable_path/../lib" "$STAGE/bin/bytelite" 2>/dev/null || true
# strip rpaths pointing into Homebrew so nothing leaks from the build machine
for f in "${QUEUE[@]}"; do
  otool -l "$f" | awk '/LC_RPATH/{r=1} r&&/path /{print $2; r=0}' | grep -E '^(/opt/homebrew|/usr/local)' | while read -r rp; do
    install_name_tool -delete_rpath "$rp" "$f" || true
  done
  codesign --force --sign - "$f"
done

# --- Verify: no Homebrew references left, runs with a bare environment ---
if otool -L "${QUEUE[@]}" | grep -E '/opt/homebrew|/usr/local'; then echo "ERROR: leftover Homebrew refs"; exit 1; fi
env -i PATH=/usr/bin:/bin "$STAGE/bin/bytelite" --version
env -i PATH=/usr/bin:/bin "$STAGE/bin/bytelite" --selftest | tail -3

# --- Package ---
VER="$(sed -n 's/.*VERSION \([0-9.]*\)$/\1/p' CMakeLists.txt | head -1)"
OUT="$ROOT/out/macos/Bytelite-${VER}-macos-$(uname -m)"
tar -czf "$OUT.tar.gz" -C "$ROOT/out/macos/stage" bytelite
(cd "$ROOT/out/macos/stage" && zip -qry "$OUT.zip" bytelite)
echo; echo "DONE:"; ls -lh "$OUT".*
