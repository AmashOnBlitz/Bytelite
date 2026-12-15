#!/bin/bash
# Builds a double-click macOS installer (.pkg) for Bytevite.
# Run scripts/package_macos.sh first (it produces out/macos/stage/bytevite).
#
# The installer:
#   * copies the compiler to /usr/local/bytevite and links /usr/local/bin/bytevite
#   * installs /Applications/Bytevite.app, which registers the .byt file type + icon
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
STAGE="$ROOT/out/macos/stage/bytevite"
[ -x "$STAGE/bin/bytevite" ] || { echo "Run scripts/package_macos.sh first"; exit 1; }
VER="$(sed -n 's/.*VERSION \([0-9.]*\)$/\1/p' "$ROOT/CMakeLists.txt" | head -1)"
ARCH="$(uname -m)"
W="$ROOT/out/macos/pkgwork"; rm -rf "$W"; mkdir -p "$W/root/usr/local" "$W/root/Applications" "$W/scripts"

# --- payload: compiler ---
cp -R "$STAGE" "$W/root/usr/local/bytevite"

# --- payload: Bytevite.app (icon + .byt association) ---
cat > "$W/app.applescript" <<'AS'
on open theFiles
	repeat with f in theFiles
		do shell script "open -a TextEdit " & quoted form of POSIX path of f
	end repeat
end open
on run
	display dialog "Bytevite is installed." & return & return & "Open Terminal and run:  bytevite build yourfile.byt" buttons {"OK"} default button "OK" with title "Bytevite"
end run
AS
APP="$W/root/Applications/Bytevite.app"
osacompile -o "$APP" "$W/app.applescript"
cp "$ROOT/Icons/bytevite_file_icon.icns" "$ROOT/Icons/bytevite_logo.icns" "$APP/Contents/Resources/"
cat > "$W/frag.plist" <<'PL'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleIdentifier</key><string>com.bytevite.app</string>
  <key>CFBundleName</key><string>Bytevite</string>
  <key>CFBundleIconFile</key><string>bytevite_logo</string>
  <key>CFBundleDocumentTypes</key><array><dict>
    <key>CFBundleTypeName</key><string>Bytevite Source File</string>
    <key>CFBundleTypeRole</key><string>Editor</string>
    <key>CFBundleTypeIconFile</key><string>bytevite_file_icon</string>
    <key>LSHandlerRank</key><string>Default</string>
    <key>LSItemContentTypes</key><array><string>com.bytevite.source</string></array>
  </dict></array>
  <key>UTExportedTypeDeclarations</key><array><dict>
    <key>UTTypeIdentifier</key><string>com.bytevite.source</string>
    <key>UTTypeDescription</key><string>Bytevite Source File</string>
    <key>UTTypeIconFile</key><string>bytevite_file_icon</string>
    <key>UTTypeConformsTo</key><array><string>public.source-code</string><string>public.plain-text</string></array>
    <key>UTTypeTagSpecification</key><dict>
      <key>public.filename-extension</key><array><string>byt</string></array>
    </dict>
  </dict></array>
</dict></plist>
PL
PB=/usr/libexec/PlistBuddy; P="$APP/Contents/Info.plist"
for k in CFBundleDocumentTypes CFBundleIconFile CFBundleIconName CFBundleIdentifier CFBundleName; do "$PB" -c "Delete :$k" "$P" 2>/dev/null || true; done
"$PB" -c "Merge $W/frag.plist" "$P"
rm -f "$APP/Contents/Resources/applet.icns"
codesign --force --deep --sign - "$APP"

# --- postinstall ---
cat > "$W/scripts/postinstall" <<'PI'
#!/bin/bash
mkdir -p /usr/local/bin
ln -sf /usr/local/bytevite/bin/bytevite /usr/local/bin/bytevite
xattr -dr com.apple.quarantine /usr/local/bytevite /Applications/Bytevite.app 2>/dev/null
LSR=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
[ -x "$LSR" ] && "$LSR" -f -R -trusted /Applications/Bytevite.app
killall Finder 2>/dev/null
exit 0
PI
chmod +x "$W/scripts/postinstall"

# --- build the package (app must not be relocatable, or the installer may update a stray copy) ---
pkgbuild --analyze --root "$W/root" "$W/components.plist" >/dev/null
n=$("$PB" -c "Print" "$W/components.plist" | grep -c "BundleIsRelocatable" || true)
i=0; while [ $i -lt "$n" ]; do "$PB" -c "Set :$i:BundleIsRelocatable false" "$W/components.plist"; i=$((i+1)); done
pkgbuild --root "$W/root" --component-plist "$W/components.plist" --scripts "$W/scripts" \
  --identifier com.bytevite.pkg --version "$VER" --install-location / "$W/Bytevite-component.pkg"

cat > "$W/distribution.xml" <<DX
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
  <title>Bytevite $VER</title>
  <options customize="never" require-scripts="false" hostArchitectures="$ARCH"/>
  <choices-outline><line choice="default"/></choices-outline>
  <choice id="default" title="Bytevite"><pkg-ref id="com.bytevite.pkg"/></choice>
  <pkg-ref id="com.bytevite.pkg" version="$VER" onConclusion="none">Bytevite-component.pkg</pkg-ref>
</installer-gui-script>
DX
OUT="$ROOT/out/macos/Bytevite-$VER-macos-$ARCH.pkg"
productbuild --distribution "$W/distribution.xml" --package-path "$W" "$OUT"

# --- smoke test: expand and check the payload ---
pkgutil --payload-files "$OUT" 2>/dev/null | grep -E "bin/bytevite$|Bytevite.app/Contents/Info.plist" || true
echo; echo "DONE:"; ls -lh "$OUT"
