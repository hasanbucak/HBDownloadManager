#!/usr/bin/env bash
set -euo pipefail

SCRATCH="/Users/hasanbucak/.gemini/antigravity/brain/40d4e0e2-8f21-4a2a-b453-cfd616a2db99/scratch/winbuild"
REPO="/Users/hasanbucak/Desktop/HBDownloadManager"
OUT_ZIP="/Users/hasanbucak/Desktop/HBDownloadManager-Windows-x64.zip"

mkdir -p "$SCRATCH"
cd "$SCRATCH"

# 1) Install Qt 6.8.3 win64_llvm_mingw + matching mac host tools via aqtinstall
if [ ! -d "$SCRATCH/qt/6.8.3/llvm-mingw_64" ]; then
    echo "==> Downloading official Qt 6.8.3 win64_llvm_mingw SDK..."
    "$SCRATCH/venv/bin/aqt" install-qt windows desktop 6.8.3 win64_llvm_mingw -O "$SCRATCH/qt"
fi
if [ ! -d "$SCRATCH/qt-host/6.8.3/macos" ]; then
    echo "==> Downloading matching Qt 6.8.3 macOS host tools..."
    "$SCRATCH/venv/bin/aqt" install-qt mac desktop 6.8.3 clang_64 -O "$SCRATCH/qt-host"
fi

QT_WIN="$SCRATCH/qt/6.8.3/llvm-mingw_64"
QT_HOST="$SCRATCH/qt-host/6.8.3/macos"
test -d "$QT_WIN/bin"
test -d "$QT_HOST"

# 2) Download prebuilt mstorsjo/llvm-mingw UCRT universal macOS cross-toolchain
if [ ! -d "$SCRATCH/llvm-mingw" ]; then
    echo "==> Downloading prebuilt llvm-mingw UCRT macOS toolchain..."
    TARBALL_URL=$(/opt/homebrew/bin/gh api repos/mstorsjo/llvm-mingw/releases/latest --jq '.assets[].browser_download_url' | grep -E 'ucrt-macos-universal\.tar\.xz$' | head -n 1)
    if [ -z "$TARBALL_URL" ]; then
        echo "Could not resolve llvm-mingw macOS tarball URL" >&2
        exit 1
    fi
    curl -fL "$TARBALL_URL" -o "$SCRATCH/llvm-mingw.tar.xz"
    mkdir -p "$SCRATCH/llvm-mingw-extract"
    tar -xf "$SCRATCH/llvm-mingw.tar.xz" -C "$SCRATCH/llvm-mingw-extract"
    mv "$SCRATCH/llvm-mingw-extract"/llvm-mingw-* "$SCRATCH/llvm-mingw"
    rm -rf "$SCRATCH/llvm-mingw-extract" "$SCRATCH/llvm-mingw.tar.xz"
fi

TOOLCHAIN_BIN="$SCRATCH/llvm-mingw/bin"
export PATH="$TOOLCHAIN_BIN:/opt/homebrew/bin:$PATH"

# 3) Prepare CMake cross-build directory & Windows .ico/.rc icon resource
BUILD_WIN="$SCRATCH/build-win64"
mkdir -p "$BUILD_WIN"

python3 - <<'PY'
import struct, pathlib
png = pathlib.Path("/Users/hasanbucak/Desktop/HBDownloadManager/resources/app_icon.png").read_bytes()
hdr = struct.pack("<HHH", 0, 1, 1)
ent = struct.pack("<BBBBHHII", 128, 128, 0, 0, 1, 32, len(png), 22)
out = pathlib.Path("/Users/hasanbucak/.gemini/antigravity/brain/40d4e0e2-8f21-4a2a-b453-cfd616a2db99/scratch/winbuild/build-win64")
(out / "app_icon.ico").write_bytes(hdr + ent + png)
(out / "app_icon.rc").write_text('IDI_ICON1 ICON "app_icon.ico"\n', encoding="utf-8")
PY

cat > "$SCRATCH/toolchain-llvm-mingw64.cmake" <<EOF
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER "${TOOLCHAIN_BIN}/x86_64-w64-mingw32-clang")
set(CMAKE_CXX_COMPILER "${TOOLCHAIN_BIN}/x86_64-w64-mingw32-clang++")
set(CMAKE_RC_COMPILER "${TOOLCHAIN_BIN}/x86_64-w64-mingw32-windres")
set(CMAKE_FIND_ROOT_PATH "${QT_WIN}" "${SCRATCH}/llvm-mingw/x86_64-w64-mingw32")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
EOF

echo "==> Configuring CMake for Windows x86_64 Release..."
cmake -S "$REPO" -B "$BUILD_WIN" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$SCRATCH/toolchain-llvm-mingw64.cmake" \
    -DCMAKE_PREFIX_PATH="$QT_WIN" \
    -DQT_HOST_PATH="$QT_HOST" \
    -DBUILD_TESTS=OFF

echo "==> Compiling hb-download-manager.exe & hbdm-native-host.exe..."
cmake --build "$BUILD_WIN" --parallel "$(sysctl -n hw.ncpu)"

file "$BUILD_WIN/hb-download-manager.exe" "$BUILD_WIN/hbdm-native-host.exe"

# 4) Stage portable Windows x64 distribution directory
DIST_ROOT="$SCRATCH/dist"
PKG_DIR="$DIST_ROOT/HBDownloadManager-Windows-x64"
rm -rf "$DIST_ROOT"
mkdir -p "$PKG_DIR"

cp -f "$BUILD_WIN/hb-download-manager.exe" "$PKG_DIR/"
cp -f "$BUILD_WIN/hbdm-native-host.exe" "$PKG_DIR/"
cp -R "$REPO/extension" "$PKG_DIR/extension"

# Copy required Qt 6 plugin directories (platforms, styles, tls, imageformats, iconengines, networkinformation)
for plug in platforms styles tls imageformats iconengines networkinformation; do
    if [ -d "$QT_WIN/plugins/$plug" ]; then
        mkdir -p "$PKG_DIR/$plug"
        find "$QT_WIN/plugins/$plug" -maxdepth 1 -name "*.dll" ! -name "*_debug.dll" -exec cp -f {} "$PKG_DIR/$plug/" \;
    fi
done
# Remove unneeded debug/software-opengl bloat if present
rm -f "$PKG_DIR/platforms/qminimal.dll" "$PKG_DIR/platforms/qoffscreen.dll" "$PKG_DIR/platforms/qdirect2d.dll" 2>/dev/null || true

# Resolve and copy ALL transitive non-system DLL dependencies via llvm-objdump PE header inspection
python3 - "$PKG_DIR" "$QT_WIN/bin" "$SCRATCH/llvm-mingw/x86_64-w64-mingw32/bin" "$TOOLCHAIN_BIN/x86_64-w64-mingw32-objdump" <<'PY'
import os, re, shutil, subprocess, sys
from pathlib import Path

pkg_dir = Path(sys.argv[1])
search_dirs = [Path(sys.argv[2]), Path(sys.argv[3])]
objdump = sys.argv[4]

queue = list(pkg_dir.rglob("*.exe")) + list(pkg_dir.rglob("*.dll"))
seen = {p.name.lower() for p in queue}

while queue:
    target = queue.pop(0)
    out = subprocess.check_output([objdump, "-p", str(target)], text=True, errors="ignore")
    for m in re.finditer(r"DLL Name:\s*(\S+)", out):
        dll = m.group(1).strip()
        low = dll.lower()
        if low in seen or low.startswith("api-ms-win-") or low.startswith("ext-ms-"):
            continue
        for sdir in search_dirs:
            cand = sdir / dll
            if not cand.exists():
                matches = [p for p in sdir.glob("*.dll") if p.name.lower() == low]
                cand = matches[0] if matches else None
            if cand and cand.exists():
                dst = pkg_dir / cand.name
                shutil.copy2(cand, dst)
                seen.add(low)
                queue.append(dst)
                print(f"  + Bundled DLL: {cand.name}")
                break
PY

# 5) Bundle official 64-bit yt-dlp.exe & ffmpeg.exe so video/MP3 downloads work out-of-the-box
echo "==> Downloading official yt-dlp.exe (x64)..."
curl -fL "https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe" -o "$PKG_DIR/yt-dlp.exe"

echo "==> Downloading official ffmpeg.exe (x64)..."
curl -fL "https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl.zip" -o "$SCRATCH/ffmpeg-win64.zip"
unzip -q -j "$SCRATCH/ffmpeg-win64.zip" "*/bin/ffmpeg.exe" -d "$PKG_DIR/"
rm -f "$SCRATCH/ffmpeg-win64.zip"

cat > "$PKG_DIR/BENI-OKU.txt" <<'EOF'
HB Download Manager — Windows 64-Bit (Kurulumsuz / Portable Paket)
==================================================================

1. "hb-download-manager.exe" dosyasina cift tiklayarak calistirin.
2. Uygulama icinde Ayarlar > "Tarayici Eklenti Koprusunu Kur" butonuna tiklayin
   (Chrome, Edge, Brave, Chromium, Vivaldi ve Firefox kayitlarini otomatik yapar).
3. Tarayicida "chrome://extensions" (veya "edge://extensions") sayfasina gidin,
   sag ustten "Gelistirici modu"nu acin, "Paketlenmemis oge yukle" (Load unpacked)
   diyerek bu klasordeki "extension" klasorunu secin.
4. Video ve MP3 indirmeleri icin gereken "yt-dlp.exe" ve "ffmpeg.exe" paketin
   icine hazir gomulmustur; ekstra hicbir kurulum yapmaniza gerek yoktur.
EOF

echo "==> Creating $OUT_ZIP ..."
rm -f "$OUT_ZIP"
(cd "$DIST_ROOT" && zip -qr "$OUT_ZIP" "HBDownloadManager-Windows-x64")
ls -lh "$OUT_ZIP"
echo "WINDOWS_X64_BUILD_COMPLETE"
