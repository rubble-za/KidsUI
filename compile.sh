#!/bin/bash
# Compiles nextui.elf, minarch.elf, keymon.elf and settings.elf against the libraries of the official release. Called by build.sh.
# usage: compile.sh <NextUI source> <release .system folder> <work folder> <output folder> [extra flags]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"; SRC="$(realpath "$1")/workspace"; L="$(realpath "$2")/h700/lib"; W="$(realpath "$3")"; mkdir -p "$4"; OUT="$(realpath "$4")"
PY=${PYTHON:-python3}; LINK="$W/link"; I="$LINK/inc"; rm -rf "$LINK"; mkdir -p "$I/SDL2" "$I/alsa" "$OUT"
for f in "$L"/*.so*; do cp "$f" "$LINK/"; done
cd "$LINK"
ln -sf libchdr.so.0 libchdr.so; ln -sf libcrypto.so.1.1 libcrypto.so; ln -sf liblz4.so.1 liblz4.so; ln -sf libzip.so.5 libzip.so; ln -sf libsamplerate.so.0 libsamplerate.so
cp /usr/include/SDL2/*.h "$I/SDL2/"; find /usr/include -name _real_SDL_config.h -exec cp {} "$I/SDL2/" \;
sed -i -E 's/^#define HAVE_(IMMINTRIN|LIBUNWIND|MMINTRIN|XMMINTRIN|EMMINTRIN).*//' "$I/SDL2/_real_SDL_config.h"
cp /usr/include/{zlib,zip,lz4,samplerate}.h "$I/"; find /usr/include \( -name zconf.h -o -name zipconf.h \) -exec cp {} "$I/" \;
cp -r /usr/include/{GLES2,GLES3,KHR,EGL} "$I/"; cp /usr/include/alsa/*.h "$I/alsa/"
cp -r "$W/libchdr/include/libchdr" "$I/"; mkdir -p "$I/rcheevos"; cp "$W"/rcheevos/include/*.h "$W/rcheevos/src/rc_libretro.h" "$I/rcheevos/"
cp "$SRC/h700/libmsettings/msettings.h" "$I/"; cp -r "$ROOT/src/openssl" "$I/"
CC="$PY -m ziglang cc -target aarch64-linux-gnu.2.27 -mcpu=cortex_a53"
# stand-ins for libraries that come from Anbernic's system: for linking only, never shipped
stub() { # soname file host library whose function names are copied
  local f; f=$(ls /usr/lib/*/"$3" | head -1)
  nm -D --defined-only "$f" | awk '$2=="T"||$2=="W"{sub(/@.*/,"",$3); if(!s[$3]++) print "void " $3 "(void){}"}' | grep -vE ' (_init|_fini)\(' > stub.c
  $CC -shared -w -fno-builtin -Wl,-soname,"$1" stub.c -o "$2"; rm -f stub.c
}
stub libz.so.1 libz.so libz.so
stub libGLESv2.so.2 libGLESv2.so libGLESv2.so
stub libasound.so.2 libasound.so libasound.so
for g in gio gobject glib; do stub lib$g-2.0.so.0 lib$g-2.0.so lib$g-2.0.so; done
FLAGS="-O3 -ffast-math -fomit-frame-pointer -ffunction-sections -fdata-sections -std=gnu99 -fno-sanitize=undefined -w -DUSE_SDL2 -DUSE_GLES -DGL_GLEXT_PROTOTYPES -DPLATFORM=\"h700\" -DKIDSUI_VERSION=\"${KIDSUI_VERSION:-dev}\" -DKIDSUI_UPDATE_REPO=\"${KIDSUI_UPDATE_REPO:-none/none}\" -DBUILD_DATE=\"${NEXTUI_TAG:-dev}\" -DBUILD_HASH=\"kidsui-${KIDSUI_VERSION:-dev}\""
INC="-I../common -I../../h700/platform -I$I -I$W/libretro-common/include"
LIBS="-L$LINK -ldl -lmsettings -lSDL2 -lSDL2_image -lSDL2_ttf -lGLESv2 -lpthread -lm -lz -Wl,--allow-shlib-undefined -Wl,--gc-sections"
C="../common/scaler.c ../common/utils.c ../common/config.c ../common/api.c ../../h700/platform/platform.c"
[ -f "$SRC/all/common/kids.c" ] && C="$C ../common/kids.c"
[ -f "$SRC/all/common/kids_discs.c" ] && C="$C ../common/kids_discs.c"
[ -f "$SRC/all/common/kids_safe.c" ] && C="$C ../common/kids_safe.c"
# the screens shared by the game list and the adult menu, with the signature check for updates and the QR code
MC="$W/monocypher/src"; QR="$W/qrcodegen/c"; KIDS=""; KINC=""
[ -f "$SRC/all/common/kids_screens.c" ] && { KIDS="../common/kids_screens.c $MC/monocypher.c $MC/optional/monocypher-ed25519.c $QR/qrcodegen.c"; KINC="-I$MC -I$MC/optional -I$QR"; }
cd "$SRC/all/nextui"
$CC nextui.c $C $KIDS $KINC -o "$OUT/nextui.elf" -I. $INC $FLAGS -s -no-pie $LIBS -lsamplerate -lcrypto
cd "$SRC/all/minarch"
R="$W/rcheevos/src"; RC=$(ls "$R"/rc_{client,compat,util,version,libretro}.c "$R"/rcheevos/*.c "$R"/rapi/*.c "$R"/rhash/*.c)
S=""; for f in streams/{rzip_stream,file_stream,trans_stream,trans_stream_pipe,trans_stream_zlib} vfs/vfs_implementation file/file_path file/file_path_io compat/compat_strl time/rtime string/{stdstring,rstrtod} encodings/encoding_utf; do S="$S $W/libretro-common/$f.c"; done
M="minarch.c ma_cheats.c ma_rewind.c ma_audio.c ma_input.c ma_options.c ma_frontend_opts.c ma_saves.c ma_video.c ma_core.c ma_game.c ma_environment.c ma_config.c ma_menu.c ma_runframe.c ra_integration.c chd_reader.c ../common/notification.c ../common/http.c ../common/ra_badges.c ../common/ra_offline.c ../common/ra_sync.c ../common/ra_event_queue.c"
$CC $M $C $S $RC -o "$OUT/minarch.elf" -I. $INC -I"$W/rcheevos/include" -I"$R" $FLAGS -DHAVE_ZLIB -DHAS_SRM -DRC_DISABLE_LUA -DRC_CLIENT_SUPPORTS_HASH -DHAS_CHEEVOS -DHAS_CHDR -s -no-pie $LIBS -lsamplerate -llz4 -lzip -lasound -lchdr -lcrypto
cd "$SRC/h700/keymon"
$CC keymon.c -o "$OUT/keymon.elf" -I. -I$I -Os -std=gnu99 -fno-sanitize=undefined -w -s -no-pie -L$LINK -lmsettings -lpthread -lrt -ldl -Wl,--allow-shlib-undefined
cd "$SRC/all/settings"; O="$W/settings-obj"; rm -rf "$O"; mkdir -p "$O"
for c in $C $KIDS ../common/palette.c ../common/http.c ../common/ra_auth.c ../common/ra_offline.c ../common/ra_sync.c ../common/ra_event_queue.c; do $CC -c "$c" -o "$O/$(basename "$c" .c).o" -I. $INC $KINC $FLAGS; done
cp -r /usr/include/glib-2.0 "$I/"; cp "$(ls /usr/lib/*/glib-2.0/include/glibconfig.h | head -1)" "$I/glib-2.0/"
${CC/ cc / c++ } settings.cpp menu.cpp colorpickermenu.cpp palettemenu.cpp fnbuttonmenu.cpp wifimenu.cpp btmenu.cpp keyboardprompt.cpp btagent.cpp "$O"/*.o -o "$OUT/settings.elf" \
  -I. $INC -I$I/glib-2.0 ${FLAGS/-std=gnu99/-std=c++17} -DHAS_BTAGENT -s -no-pie $LIBS -lsamplerate -lcrypto -lgio-2.0 -lgobject-2.0 -lglib-2.0
for t in nextui minarch keymon settings; do
  bad=$(readelf -V "$OUT/$t.elf" | grep -o 'GLIBC_2\.[0-9]*' | sort -u | awk -F. '$2>27' || true)
  [ -z "$bad" ] || { echo "$t.elf needs unexpected $bad"; exit 1; }
done
