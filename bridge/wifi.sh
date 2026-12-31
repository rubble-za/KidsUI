#!/bin/sh
# KidsUI: Wi-Fi is off in kids mode, comes on by itself in adult mode and goes off again at every lock.
# launch.sh starts this in the background, build.sh puts it in as bin/kidsui-wifi.sh.
# The radio is only touched when the lock changes, so an adult's own switch under Network holds.
INIT="$SYSTEM_PATH/etc/wifi/wifi_init.sh"
locked() { [ -f "$SDCARD_PATH/.userdata/shared/enable-kids-mode" ] && [ ! -f /tmp/kidsui-adult ]; }

# at the start: off while locked, otherwise as the setting says
if locked; then
	was=1
	"$INIT" stop > /dev/null 2>&1
else
	was=0
	if [ "$(nextval.elf wifi | sed -n 's/.*"wifi": \([0-9]*\).*/\1/p')" = "0" ]; then
		"$INIT" stop > /dev/null 2>&1
	else
		"$INIT" start > /dev/null 2>&1
	fi
fi

# one after the other, so a start and a stop never overlap
while sleep 1; do
	if locked; then is=1; else is=0; fi
	[ "$is" = "$was" ] && continue
	was=$is
	if [ "$is" = "1" ]; then
		"$INIT" stop > /dev/null 2>&1
	else
		"$INIT" start > /dev/null 2>&1
	fi
done
