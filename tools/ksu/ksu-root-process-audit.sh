#!/system/bin/sh

echo "manager_begin"
ps -A -o USER,PID,PPID,STAT,LABEL,NAME 2>/dev/null | \
    grep -E 'sukisu|^USER' || true
echo "manager_end"

for pid in $(ps -A -o PID,USER,NAME 2>/dev/null | \
    awk '$2 == "root" && ($3 == "sh" || $3 == "com.sukisu.nova:root:0") {print $1}'); do
    echo "pid=$pid begin"
    sed -n '/^Name:/p;/^Pid:/p;/^PPid:/p;/^Threads:/p;/^Uid:/p;/^Gid:/p;/^Seccomp:/p' \
        "/proc/$pid/status" 2>/dev/null
    echo "context=$(cat "/proc/$pid/attr/current" 2>/dev/null)"
    echo -n "cmdline="
    tr '\000' ' ' < "/proc/$pid/cmdline" 2>/dev/null
    echo
    echo "wchan=$(cat "/proc/$pid/wchan" 2>/dev/null)"
    ls -l "/proc/$pid/fd" 2>/dev/null | \
        grep -E 'ksu_driver|socket|pipe|/dev/null' | head -40 || true
    echo "pid=$pid end"
done
