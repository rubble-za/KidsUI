#!/bin/sh
# Only for cards that ran KidsUI 0.2 or older: the old start file on the system card opens this path.
# KidsUI replaces that start file by itself during this first start.
/mnt/sdcard/.system/h700/bin/install.sh
exec /mnt/sdcard/.system/h700/paks/MinUI.pak/launch.sh
