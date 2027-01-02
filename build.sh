#!/bin/bash
# Builds KidsUI from pinned upstream sources into release/. Run as any user on Ubuntu 24.04 (Linux or WSL),
# not from a OneDrive path: copy the project into the Linux filesystem first, or it will be slow.
# tools/setup-ubuntu.sh installs what it needs.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"; cd "$ROOT"; set -a; . ./upstream.env; set +a
W="$ROOT/work/n"; mkdir -p "$W" release; PY=${PYTHON:-python3}
[ "$($PY -m ziglang version)" = "$ZIG_VERSION" ] || { echo "Need: pip install ziglang==$ZIG_VERSION"; exit 1; }

# 1. pinned sources, freshly patched every time
fetch() { # dir repo commit
  [ -d "$1/.git" ] || { git init -q "$1"; git -C "$1" remote add origin "$2"; }
  git -C "$1" cat-file -e "$3^{commit}" 2>/dev/null || git -C "$1" fetch -q --depth 1 origin "$3"
  git -C "$1" checkout -q -f "$3"
}
fetch "$W/NextUI" "$NEXTUI_REPO" "$NEXTUI_COMMIT"
fetch "$W/rcheevos" https://github.com/RetroAchievements/rcheevos.git "$RCHEEVOS_COMMIT"
fetch "$W/libchdr" https://github.com/rtissera/libchdr.git "$LIBCHDR_COMMIT"
fetch "$W/libretro-common" https://github.com/libretro/libretro-common.git "$LIBRETRO_COMMON_COMMIT"
fetch "$W/monocypher" https://github.com/LoupVaillant/Monocypher.git "$MONOCYPHER_COMMIT"
fetch "$W/qrcodegen" https://github.com/nayuki/QR-Code-generator.git "$QRCODEGEN_COMMIT"
for p in patches/*.patch; do git -C "$W/NextUI" apply "$ROOT/$p"; echo "applied $p"; done
cp src/kids.h src/kids.c src/kids_screens.c src/kids_colours.c src/kids_welcome.c src/kids_update.c src/kids_files.c src/kids_stick.c src/kids_saves.c src/kids_setup.c src/kids_key.h src/kids_discs.h src/kids_discs.c src/kids_safe.h src/kids_safe.c "$W/NextUI/workspace/all/common/"; cp src/kids_menu.c "$W/NextUI/workspace/all/nextui/"

# 2. official release: supplies the device libraries, tools and emulators
Z="$W/$NEXTUI_ZIP"
[ -f "$Z" ] || curl -fL --retry 3 -o "$Z" "https://github.com/LoveRetro/NextUI/releases/download/$NEXTUI_TAG/$NEXTUI_ZIP"
echo "$NEXTUI_SHA256  $Z" | sha256sum -c -
rm -rf "$W/base" "$W/sys" "$W/out" "$W/stage" "$W/pkg"; mkdir -p "$W/base" "$W/sys" "$W/stage/.system" "$W/stage/.tmp_update" "$W/stage/Tools"
unzip -q "$Z" -d "$W/base"; unzip -q "$W/base/MinUI.zip" -d "$W/sys"

# 3. our two programs
./compile.sh "$W/NextUI" "$W/sys/.system" "$W" "$W/out"

# 4. MinUI.zip, the name the start file looks for: only the parts for these handhelds
S="$W/stage"; H="$S/.system/h700"; U="$W/NextUI"
cp -a "$W/sys/.system/h700" "$W/sys/.system/res" "$W/sys/.system/version.txt" "$S/.system/"
cp -a "$W/sys/.tmp_update/h700" "$W/sys/.tmp_update/h700.sh" "$S/.tmp_update/"; cp -a "$W/sys/Tools/h700" "$S/Tools/"
echo "$KIDSUI_VERSION" > "$S/.system/kidsui-version"
cp "$W"/out/{nextui,minarch,keymon}.elf "$H/bin/"; cp "$W/out/settings.elf" "$S/Tools/h700/Settings.pak/"
cp bridge/settings.sh "$S/Tools/h700/Settings.pak/launch.sh" # settings.elf is the adult menu, this also runs its tools
rm -rf "$S/Tools/h700/Input.pak" # KidsUI has its own button test
cp "$U/skeleton/SYSTEM/h700/paks/MinUI.pak/launch.sh" "$H/paks/MinUI.pak/"
cp "$U/workspace/h700/install/boot.sh" "$S/.tmp_update/h700.sh"
cp "$U/workspace/h700/install/update.sh" "$H/bin/install.sh"; cp bridge/bootlogo.sh "$H/bin/kidsui-bootlogo.sh"; cp bridge/wifi.sh "$H/bin/kidsui-wifi.sh"
cp "$U/skeleton/SYSTEM/h700/bin/suspend" "$H/bin/suspend"; chmod 755 "$H/bin/suspend" # ours leaves Wi-Fi off while locked
$PY branding/make_splash.py "$W/splash"; cp "$W/splash/logo.png" "$S/.tmp_update/h700/"; cp "$W/splash/bootlogo.bmp" "$H/dat/"
$PY branding/make_welcome.py "$S/.system/res/kidsui"
$PY -m ziglang cc -target aarch64-linux-musl -static -Os -s src/splash.c -o "$W/out/splash"
$PY branding/make_start_file.py "$W/base/h700/dmenu.bin" "$U/workspace/h700/boot/boot.sh" "$W/out/splash" "$W/splash" "$H/dat/dmenu.bin"
# file transfer: its own small program, with the page inside
$PY tools/embed_page.py "$W/files"
$PY -m ziglang cc -target aarch64-linux-musl -static -Os -s -pthread -I"$W/files" -DKIDSUI_VERSION="\"$KIDSUI_VERSION\"" src/files.c -o "$H/bin/kidsui-files.elf"
# save backup, see src/saves.h
$PY -m ziglang cc -target aarch64-linux-musl -static -Os -s -DKIDSUI_VERSION="\"$KIDSUI_VERSION\"" src/saves_cli.c -o "$H/bin/kidsui-saves.elf"
# whether kids mode is on, asked at every start, see src/answer.c
$PY -m ziglang cc -target aarch64-linux-musl -static -Os -s src/answer.c -o "$H/bin/kidsui-answer.elf"
# stick check and smooth stick, see src/stick.c
$PY -m ziglang cc -target aarch64-linux-musl -static -Os -s -DKIDSUI_VERSION="\"$KIDSUI_VERSION\"" src/stick.c -o "$H/bin/kidsui-stick.elf"
mkdir -p "$S/.system/rg35xxplus/bin" "$S/.system/rg35xxplus/paks/MinUI.pak"
cp bridge/install.sh "$S/.system/rg35xxplus/bin/"; cp bridge/launch.sh "$S/.system/rg35xxplus/paks/MinUI.pak/"
mkdir -p "$S/.system/licences"; cp "$U/LICENSE" "$S/.system/licences/NextUI LICENSE.txt"; cp "$U/NOTICE" "$S/.system/licences/NextUI NOTICE.txt"
cp "$W/monocypher/LICENCE.md" "$S/.system/licences/Monocypher LICENCE.txt"; sed '/\*\//q' "$W/qrcodegen/c/qrcodegen.c" > "$S/.system/licences/QR Code generator LICENCE.txt"; cp package/LICENCES.txt "$S/.system/licences/KidsUI and emulators.txt"
find "$S" -name "*.sh" -exec chmod +x {} +; chmod +x "$H"/bin/* "$H/dat/dmenu.bin" "$H/paks/MinUI.pak/launch.sh" "$S/.tmp_update/h700.sh" "$S"/.system/rg35xxplus/bin/* "$S/.system/rg35xxplus/paks/MinUI.pak/launch.sh"

N="KidsUI-$KIDSUI_VERSION-RG40XX"; K="$W/pkg/$N"; mkdir -p "$K/TF1 card" "$K/TF2 card"
cp "$H/dat/dmenu.bin" "$K/TF1 card/"; cp -r "$W"/base/{Bios,Roms,Saves} "$K/TF2 card/"; find "$K" -name .keep -delete
(cd "$S" && zip -qr9X "$K/TF2 card/MinUI.zip" .system .tmp_update Tools)
sed 's/\r*$/\r/' "package/READ ME FIRST.txt" > "$K/READ ME FIRST.txt"; sed 's/\r*$/\r/' package/LICENCES.txt > "$K/LICENCES.txt"; cp "$U/LICENSE" "$K/NextUI LICENSE.txt"; cp "$U/NOTICE" "$K/NextUI NOTICE.txt"
rm -f "release/$N.zip"; (cd "$W/pkg" && zip -qr "$ROOT/release/$N.zip" "$N")
echo "Built release/$N.zip"

# 5. the signed files for the updater, when the private key is here
if [ -f private/signing-key.pem ]; then $PY tools/release.py sign private/signing-key.pem "$KIDSUI_VERSION" "$K/TF2 card/MinUI.zip" "release/update-$KIDSUI_VERSION" "${NOTES:-}"; else echo "No signing key, so no update files."; fi
