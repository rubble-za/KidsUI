#!/bin/bash
# Creates the emulated handheld used by the tests. Needs root. Run build.sh first.
#   apt install debootstrap qemu-user-static python3-pil xvfb x11-apps imagemagick dosfstools mtools util-linux
set -e
T="$(cd "$(dirname "$0")" && pwd)"; W="$T/../work"; R="$W/root64"; mkdir -p "$W"
# let the kernel start ARM programs through qemu. Literal backslashes: the kernel reads them itself.
mountpoint -q /proc/sys/fs/binfmt_misc || mount -t binfmt_misc binfmt_misc /proc/sys/fs/binfmt_misc # a new container does not see what an earlier one registered until this is mounted
if [ ! -e /proc/sys/fs/binfmt_misc/qemu-aarch64 ]; then
  printf '%s' ':qemu-aarch64:M::\x7fELF\x02\x01\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x02\x00\xb7\x00:\xff\xff\xff\xff\xff\xff\xff\x00\xff\xff\xff\xff\xff\xff\xff\xff\xfe\xff\xff\xff:/usr/bin/qemu-aarch64-static:F' > /proc/sys/fs/binfmt_misc/register
fi
if [ ! -e /proc/sys/fs/binfmt_misc/qemu-arm ]; then # 0.2 cards have some 32-bit programs
  printf '%s' ':qemu-arm:M::\x7fELF\x01\x01\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x02\x00\x28\x00:\xff\xff\xff\xff\xff\xff\xff\x00\xff\xff\xff\xff\xff\xff\xff\xff\xfe\xff\xff\xff:/usr/bin/qemu-arm-static:F' > /proc/sys/fs/binfmt_misc/register
fi
if [ ! -d "$R/usr/lib/aarch64-linux-gnu/dri" ]; then
  debootstrap --foreign --arch=arm64 --variant=minbase --components=main,universe \
    --include=libsdl2-2.0-0,libstdc++6,zlib1g,libgles2,libegl1,libgl1-mesa-dri,libegl-mesa0,libasound2,unzip,procps,psmisc,file,binutils,libpng16-16,libsqlite3-0,libfreetype6,libglib2.0-0 jammy "$R" http://ports.ubuntu.com/ubuntu-ports
  for d in "$R"/var/cache/apt/archives/*.deb; do dpkg -x "$d" "$R" 2>/dev/null || true; done
fi
if [ ! -d "$R/usr/lib/arm-linux-gnueabihf" ]; then
  A="$(mktemp -d)"; F=$(curl -fsS http://ports.ubuntu.com/ubuntu-ports/dists/jammy/main/binary-armhf/Packages.gz | gunzip | grep -m1 '^Filename: .*/libc6_' | cut -d' ' -f2)
  curl -fsS -o "$A/c.deb" "http://ports.ubuntu.com/ubuntu-ports/$F"; dpkg -x "$A/c.deb" "$A/x"; mkdir -p "$R/usr/lib/arm-linux-gnueabihf"; cp -a "$A"/x/lib/arm-linux-gnueabihf/* "$R/usr/lib/arm-linux-gnueabihf/"; ln -sf /usr/lib/arm-linux-gnueabihf/ld-linux-armhf.so.3 "$R/lib/ld-linux-armhf.so.3"; rm -rf "$A"
fi
${PYTHON:-python3} -m ziglang cc -target aarch64-linux-gnu.2.27 -shared -fPIC "$T/shim.c" -o "$R/usr/lib/kidsui-shim.so" -s
# the SDL in the package only knows the real screen, so Ubuntu's copy takes its place
printf "/usr/lib/kidsui-shim.so\n/usr/lib/aarch64-linux-gnu/libSDL2-2.0.so.0\n" > "$R/etc/ld.so.preload"
# never the real thing
for c in poweroff reboot; do rm -f "$R/sbin/$c" "$R/usr/sbin/$c"; printf '#!/bin/sh\necho %s >> /run/power\nkill -9 -1\n' $c > "$R/usr/bin/$c"; chmod +x "$R/usr/bin/$c"; done
for c in systemctl loginctl amixer; do printf '#!/bin/sh\nexit 1\n' > "$R/usr/bin/$c"; chmod +x "$R/usr/bin/$c"; done
# the same, but slow while /run/slow-suspend is there, to plug a charger in while the handheld prepares to suspend
printf '#!/bin/sh\n[ -f /run/slow-suspend ] && sleep 4\nexit 1\n' > "$R/usr/bin/alsactl"; chmod +x "$R/usr/bin/alsactl"
# records what Wi-Fi is told: unblock is on, block is off. Bluetooth uses the same program and is left out
rm -f "$R/usr/sbin/rfkill"; printf '#!/bin/sh\n[ "$2" = wifi ] && echo $1 >> /run/wifi\n' > "$R/usr/bin/rfkill"; chmod +x "$R/usr/bin/rfkill"
mkdir -p "$R/sys/class/net/wlan0" # or wifi_init.sh waits for the radio
# Wi-Fi counts as connected only while /run/wifi-online is there, with this computer's own address. Otherwise the
# commands fail, as they did when they were missing
cat > "$R/usr/bin/wpa_cli" <<'X'
#!/bin/sh
if [ -f /run/wifi-scan ] && [ ! -f /run/wifi-online ]; then # a pretend network to join, and what Wi-Fi is told is kept
  printf '%s\n' "$*" >> /run/wpa
  case "$*" in
    *scan_results*) printf 'bssid / frequency / signal level / flags / ssid\n00:11:22:33:44:55\t2437\t-50\t[WPA2-PSK-CCMP][ESS]\tTest Net\n' ;;
    *list_networks*) printf 'network id / ssid / bssid / flags\n' ;;
    *add_network*) echo 0 ;;
    *status*) echo wpa_state=INACTIVE ;;
  esac
  exit 0
fi
[ -f /run/wifi-online ] || exit 127
case "$*" in *status*) printf 'wpa_state=COMPLETED\nssid=Home\nfreq=2437\n' ;; esac
X
printf '#!/bin/sh\n[ -f /run/wifi-online ] || exit 127\ncase "$*" in *"addr show"*) echo "    inet 127.0.0.1/8 scope host wlan0" ;; esac\n' > "$R/usr/bin/ip"
printf '#!/bin/sh\n[ -f /run/wifi-online ] || exit 127\necho "signal: -50 dBm"\n' > "$R/usr/bin/iw"
chmod +x "$R/usr/bin/wpa_cli" "$R/usr/bin/ip" "$R/usr/bin/iw"
# cards are folders here, see harness.py
[ -e "$R/usr/bin/mount.real" ] || mv "$R/usr/bin/mount" "$R/usr/bin/mount.real"
cat > "$R/usr/bin/mount" <<'X'
#!/bin/sh
case "$*" in *"/dev/mmcblk0p2 "*) for to in "$@"; do :; done; exec mount.real --bind /cards/boot "$to" ;; *"/dev/mmcblk1p1 "*) [ -e /dev/mmcblk1p1 ] || exit 32; for to in "$@"; do :; done; exec mount.real --bind /cards/2 "$to" ;; esac
exec mount.real "$@"
X
chmod +x "$R/usr/bin/mount"
mkdir -p "$R/cards/boot" "$R/sys/class/graphics/fb0"; echo "U:640x480p-60" > "$R/sys/class/graphics/fb0/modes"
mkdir -p "$R"/mnt/{mmc,sdcard,vendor/bin} "$R/dev/input" "$R/dev/shm" "$R/run" "$R/sys/class/power_supply/axp2202-battery" "$R/proc"
printf '#!/bin/sh\n: <<X\nRG40xxV\nX\necho started >> /run/stock-menu\nsleep 1000\n' > "$R/mnt/vendor/bin/dmenu.bin"; chmod +x "$R/mnt/vendor/bin/dmenu.bin"
# NextUI blanks the screen by writing zeros until it is full, so this has to report being full
rm -f "$R/dev/fb0"; mknod "$R/dev/fb0" c 1 7
for d in null zero urandom random; do [ -e "$R/dev/$d" ] || cp -a "/dev/$d" "$R/dev/"; done
