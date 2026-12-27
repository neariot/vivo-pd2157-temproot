#!/system/bin/sh

# Read-only: does the running manager process own a [ksu_driver] fd?
for pid in $(pidof com.sukisu.nova 2>/dev/null); do
    echo "manager_pid=$pid"
    grep -E '^(Name|Uid|Gid|PPid):' "/proc/$pid/status" 2>&1
    echo 'fd_list_begin'
    ls -l "/proc/$pid/fd" 2>&1 | sed -n '1,100p'
    echo 'fd_list_end'
    echo 'maps_ksu_begin'
    grep -i ksu "/proc/$pid/maps" 2>&1 | sed -n '1,20p'
    echo 'maps_ksu_end'
done
