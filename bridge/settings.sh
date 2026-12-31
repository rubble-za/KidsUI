#!/bin/sh
# KidsUI: the adult menu (settings.elf). A tool chosen in it runs from here, and the menu comes back afterwards.
# build.sh puts this in as Tools/h700/Settings.pak/launch.sh.
cd "$(dirname "$0")" || exit 1
TOOL=/tmp/kidsui-tool
rm -f "$TOOL"
while true; do
	./settings.elf > settings.log 2>&1
	[ -f "$TOOL" ] || break
	path="$(cat "$TOOL")"
	rm -f "$TOOL"
	[ -f "$path/launch.sh" ] || break
	(sh "$path/launch.sh")
	# back to the menu, unless the handheld was locked meanwhile or is switching off
	[ -f "$SDCARD_PATH/.userdata/shared/enable-kids-mode" ] && [ ! -f /tmp/kidsui-adult ] && break
	[ -f /tmp/poweroff ] && break
	[ -f /tmp/reboot ] && break
done
