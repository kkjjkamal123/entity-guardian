#!/bin/sh
# Builds "ENTITY Guardian.app" next to this script (macOS, Xcode command-line tools).
set -e
cd "$(dirname "$0")"
APP="build/ENTITY Guardian.app"
rm -rf "$APP" build/icon.iconset && mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources" build/icon.iconset
for arch in arm64 x86_64; do swiftc -O -target $arch-apple-macos12 main.swift -o build/guardian-$arch; done
lipo -create build/guardian-arm64 build/guardian-x86_64 -output "$APP/Contents/MacOS/ENTITY Guardian"
for s in 16 32 128 256 512; do  # icon.png: the ENTITY mark, 1024 px
  sips -z $s $s icon.png --out build/icon.iconset/icon_${s}x${s}.png >/dev/null
  sips -z $((s * 2)) $((s * 2)) icon.png --out build/icon.iconset/icon_${s}x${s}@2x.png >/dev/null
done
iconutil -c icns build/icon.iconset -o "$APP/Contents/Resources/AppIcon.icns"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleName</key><string>ENTITY Guardian</string>
  <key>CFBundleDisplayName</key><string>ENTITY Guardian</string>
  <key>CFBundleIdentifier</key><string>com.entity.guardian</string>
  <key>CFBundleExecutable</key><string>ENTITY Guardian</string>
  <key>CFBundleIconFile</key><string>AppIcon</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>1.0</string>
  <key>LSMinimumSystemVersion</key><string>12.0</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSAppTransportSecurity</key><dict><key>NSAllowsArbitraryLoadsInWebContent</key><true/><key>NSAllowsLocalNetworking</key><true/></dict>
  <key>NSLocalNetworkUsageDescription</key><string>ENTITY Guardian connects to the guardian dashboard on your Raspberry Pi.</string>
</dict></plist>
PLIST
codesign --force -s - "$APP"
echo "built $(pwd)/$APP"
