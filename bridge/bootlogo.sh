#!/bin/sh
# KidsUI: the picture the handheld shows at power-on, bootlogo.bmp in its own small partition of the system card.
# launch.sh runs this at every start. It only writes when the picture differs. The output goes to logs/bootlogo.txt.
NEW=/mnt/SDCARD/.system/h700/dat/bootlogo.bmp
KEEP=/mnt/mmc/bootlogo-before-kidsui.bmp
DEVICE=/dev/mmcblk0p2
BOOT=/tmp/kidsui-boot
size() { dd if="$1" bs=1 skip=18 count=8 2>/dev/null | od -An -tx1 | tr -d " \n"; }

[ -f "$NEW" ] || { echo "no picture in the package"; exit 0; }
mkdir -p "$BOOT"
mount -t vfat -o rw,noatime "$DEVICE" "$BOOT" || { echo "could not open $DEVICE"; grep mmcblk0 /proc/mounts; rmdir "$BOOT"; exit 0; }
OLD="$BOOT/bootlogo.bmp"
if [ ! -f "$OLD" ]; then
	echo "no bootlogo.bmp there, left alone:"; ls -la "$BOOT"
elif cmp -s "$NEW" "$OLD"; then
	echo "already ours"
elif [ "$(size "$NEW")" != "$(size "$OLD")" ]; then
	echo "other screen size, left alone: $(size "$OLD")"
else
	df "$BOOT"
	[ -f "$KEEP" ] || cp "$OLD" "$KEEP"
	if cp "$NEW" "$BOOT/kidsui.new" && cmp -s "$NEW" "$BOOT/kidsui.new"; then
		sync
		mv -f "$BOOT/kidsui.new" "$OLD" && echo "replaced"
	elif cmp -s "$OLD" "$KEEP" || [ -s "$KEEP" ]; then
		# no room for both at once, so write over the old one. A copy of it is on the games partition.
		rm -f "$BOOT/kidsui.new"
		cat "$NEW" > "$OLD"
		if cmp -s "$NEW" "$OLD"; then echo "replaced in place"; else cat "$KEEP" > "$OLD"; echo "failed, old picture put back"; fi
	fi
	rm -f "$BOOT/kidsui.new"
	sync
fi
umount "$BOOT"
rmdir "$BOOT" 2>/dev/null
exit 0
