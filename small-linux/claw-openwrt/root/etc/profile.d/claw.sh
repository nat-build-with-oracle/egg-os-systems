# What a person sees who comes in
trial=$(sed -n 's/.*claw\.try=\([0-9]*\).*/\1/p' /proc/cmdline); up=$(cut -d. -f1 /proc/uptime)
echo " claw-openwrt, version $(cat /unpacked). $(sed -n 's/^MemAvailable: *\([0-9]*\).*/\1/p' /proc/meminfo | awk '{print int($1 / 1024)}') MB free"
if [ -z "$trial" ]; then echo " Not on trial: it stays"
elif [ -e /run/stay ]; then echo " It was on trial, and somebody said stay"
else echo " On trial: it restarts in $(((trial - up) / 60)) min $(((trial - up) % 60)) s"; fi
echo " Everything is in the memory and gone after a restart. The log: dmesg. You are root here, outside the cage of thClaws"
unset trial up
