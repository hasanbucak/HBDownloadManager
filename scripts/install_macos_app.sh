#!/usr/bin/env bash
# Builds and installs "HB Download Manager.app" into /Applications, registers Native Messaging
# manifests, and enables + loads the macOS LaunchAgent so the Menu Bar icon starts on every boot.
set -euo pipefail

REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${REPO_DIR}/build"
APP_NAME="HB Download Manager.app"
DEST_DIR="${1:-/Applications}"
APP_BUNDLE="${DEST_DIR}/${APP_NAME}"
CONTENTS_DIR="${APP_BUNDLE}/Contents"
MACOS_DIR="${CONTENTS_DIR}/MacOS"
RESOURCES_DIR="${CONTENTS_DIR}/Resources"
PLIST_LABEL="com.hasanbucak.hbdownloadmanager"
LAUNCH_AGENT="${HOME}/Library/LaunchAgents/${PLIST_LABEL}.plist"
VERSION="$(tr -d '[:space:]' < "${REPO_DIR}/VERSION")"

if [ ! -x "${BUILD_DIR}/hb-download-manager" ] || [ ! -x "${BUILD_DIR}/hbdm-native-host" ]; then
    echo "Building HB Download Manager first..."
    cmake -S "${REPO_DIR}" -B "${BUILD_DIR}"
    cmake --build "${BUILD_DIR}" -j"$(sysctl -n hw.ncpu)"
fi

if [ ! -w "${DEST_DIR}" ]; then
    DEST_DIR="${HOME}/Applications"
    mkdir -p "${DEST_DIR}"
    APP_BUNDLE="${DEST_DIR}/${APP_NAME}"
    CONTENTS_DIR="${APP_BUNDLE}/Contents"
    MACOS_DIR="${CONTENTS_DIR}/MacOS"
    RESOURCES_DIR="${CONTENTS_DIR}/Resources"
fi

echo "Assembling ${APP_BUNDLE} ..."
TMP_ICONSET="$(mktemp -d)/AppIcon.iconset"
mkdir -p "${TMP_ICONSET}" "${MACOS_DIR}" "${RESOURCES_DIR}"

SRC_ICON="${REPO_DIR}/resources/app_icon.png"
for sz in 16 32 128 256 512; do
    sips -z "${sz}" "${sz}" "${SRC_ICON}" --out "${TMP_ICONSET}/icon_${sz}x${sz}.png" >/dev/null 2>&1
    sz2=$((sz * 2))
    sips -z "${sz2}" "${sz2}" "${SRC_ICON}" --out "${TMP_ICONSET}/icon_${sz}x${sz}@2x.png" >/dev/null 2>&1
done
iconutil -c icns "${TMP_ICONSET}" -o "${RESOURCES_DIR}/AppIcon.icns"
rm -rf "$(dirname "${TMP_ICONSET}")"

cp -f "${BUILD_DIR}/hb-download-manager" "${MACOS_DIR}/hb-download-manager"
cp -f "${BUILD_DIR}/hbdm-native-host" "${MACOS_DIR}/hbdm-native-host"
chmod 755 "${MACOS_DIR}/hb-download-manager" "${MACOS_DIR}/hbdm-native-host"

cat > "${CONTENTS_DIR}/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleDevelopmentRegion</key>
    <string>tr</string>
    <key>CFBundleDisplayName</key>
    <string>HB Download Manager</string>
    <key>CFBundleExecutable</key>
    <string>hb-download-manager</string>
    <key>CFBundleIconFile</key>
    <string>AppIcon</string>
    <key>CFBundleIdentifier</key>
    <string>com.hasanbucak.hbdownloadmanager</string>
    <key>CFBundleInfoDictionaryVersion</key>
    <string>6.0</string>
    <key>CFBundleName</key>
    <string>HB Download Manager</string>
    <key>CFBundlePackageType</key>
    <string>APPL</string>
    <key>CFBundleShortVersionString</key>
    <string>${VERSION}</string>
    <key>CFBundleVersion</key>
    <string>${VERSION}</string>
    <key>LSApplicationCategoryType</key>
    <string>public.app-category.utilities</string>
    <key>LSMinimumSystemVersion</key>
    <string>13.0</string>
    <key>NSHighResolutionCapable</key>
    <true/>
</dict>
</plist>
EOF

# Ad-hoc sign so macOS LaunchServices, AppleEvents and Notifications recognize the bundle cleanly
codesign --force --deep --sign - "${APP_BUNDLE}"

# Register with LaunchServices immediately so Apps / Launchpad / Spotlight show it right away
LSREGISTER="/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister"
if [ -x "${LSREGISTER}" ]; then
    "${LSREGISTER}" -f "${APP_BUNDLE}" || true
fi

# Register browser Native Messaging manifests pointing to the installed .app bundle
"${MACOS_DIR}/hbdm-native-host" --install

# Stop any stray old instance before loading the LaunchAgent
UID_NUM="$(id -u)"
launchctl bootout "gui/${UID_NUM}/${PLIST_LABEL}" >/dev/null 2>&1 || true
pkill -TERM -x hb-download-manager >/dev/null 2>&1 || true
for _ in 1 2 3 4 5; do
    pgrep -x hb-download-manager >/dev/null 2>&1 || break
    sleep 0.3
done

mkdir -p "${HOME}/Library/LaunchAgents"
cat > "${LAUNCH_AGENT}" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key>
    <string>${PLIST_LABEL}</string>
    <key>ProgramArguments</key>
    <array>
        <string>${MACOS_DIR}/hb-download-manager</string>
        <string>--background</string>
    </array>
    <key>RunAtLoad</key>
    <true/>
    <key>KeepAlive</key>
    <dict>
        <key>SuccessfulExit</key>
        <false/>
    </dict>
    <key>LimitLoadToSessionType</key>
    <string>Aqua</string>
    <key>ProcessType</key>
    <string>Interactive</string>
</dict>
</plist>
EOF
chmod 644 "${LAUNCH_AGENT}"

launchctl bootstrap "gui/${UID_NUM}" "${LAUNCH_AGENT}"
launchctl kickstart -k "gui/${UID_NUM}/${PLIST_LABEL}" >/dev/null 2>&1 || true

echo "Installed: ${APP_BUNDLE}"
echo "LaunchAgent active: ${LAUNCH_AGENT}"
