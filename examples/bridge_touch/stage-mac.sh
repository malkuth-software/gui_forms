#!/bin/bash
set -euo pipefail
b=$PWD/.build/bridge-touch/mac
app="$HOME/Desktop/Helm Dial.app"
runtime="$HOME/Developer/work/toolchain/llvm-22.1.8-macos14/lib"
test ! -e "$app" || { echo 'Already staged'; exit 3; }
staging=$(mktemp -d "$b/stage.XXXXXX")
contents="$staging/Helm.app/Contents"
mkdir -p "$contents/MacOS" "$contents/Frameworks" "$contents/Resources"
cp "$b/bridge-touch" "$contents/MacOS/Helm"
cp -RL /Volumes/Storage/gui_forms_integration/ck-sdk/gui-forms-sdk/share/GUIForms/fonts "$contents/Resources/fonts"
for lib in libc++.1.dylib libc++abi.1.dylib libunwind.1.dylib; do
    cp -L "$runtime/$lib" "$contents/Frameworks/$lib"
    codesign --force --sign - "$contents/Frameworks/$lib"
done
install_name_tool -rpath "$runtime" '@executable_path/../Frameworks' "$contents/MacOS/Helm"
cat >"$contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0">
<dict>
<key>CFBundleExecutable</key><string>Helm</string>
<key>CFBundleName</key><string>Helm Dial</string>
<key>CFBundleIdentifier</key><string>org.gui-forms.examples.helm.dial</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleVersion</key><string>1</string>
<key>NSHighResolutionCapable</key><true/>
</dict>
</plist>
PLIST
codesign --force --sign - "$staging/Helm.app"
codesign --verify --deep --strict "$staging/Helm.app"
(cd "$staging" && ./Helm.app/Contents/MacOS/Helm --check)
mv -n "$staging/Helm.app" "$app"
ditto -c -k --keepParent "$app" "$b/Helm-Dial-mac-arm64.zip"
ls -lh "$b/Helm-Dial-mac-arm64.zip"
