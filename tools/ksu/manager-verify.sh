#!/system/bin/sh

PKG=com.sukisu.nova
P=/sys/module/kernelsu/parameters

pid=$(pidof "$PKG" 2>/dev/null)
echo "boot=$(cat /proc/sys/kernel/random/boot_id)"
echo "selinux=$(getenforce)"
echo "module=$(grep '^kernelsu ' /proc/modules)"
echo "manager_hook=$(cat "$P/dbg_manager_setresuid" 2>/dev/null)"

if [ -z "$pid" ]; then
    echo "manager_pid=missing"
    exit 1
fi

echo "manager_pid=$pid"
sec=$(awk '/^Seccomp:/{print $2}' "/proc/$pid/status")
echo "manager_seccomp=$sec"
echo "manager_context=$(cat "/proc/$pid/attr/current" 2>/dev/null)"

total=0
bad=0
for t in "/proc/$pid/task"/*; do
    total=$((total + 1))
    thread_sec=$(awk '/^Seccomp:/{print $2}' "$t/status" 2>/dev/null)
    [ "$thread_sec" = "0" ] || bad=$((bad + 1))
done
echo "manager_threads=$total manager_bad_seccomp=$bad"

fd_count=$(ls -l "/proc/$pid/fd" 2>/dev/null | grep -Fc '[ksu_driver]' || true)
root_count=$(ps -A -o NAME 2>/dev/null | grep -Fc 'com.sukisu.nova:root:0' || true)
echo "manager_driver_fds=${fd_count:-0}"
echo "root_daemons=${root_count:-0}"

ps -A -o USER,PID,PPID,LABEL,NAME 2>/dev/null | \
    grep -E 'sukisu|^USER' || true

# The root service performs the startup queries and exits after each helper
# invocation, so root_daemons is snapshot-dependent and informational.  The
# stable readiness markers are the cleared seccomp filters and ksu_driver FD.
[ "$sec" = "0" ] && [ "$bad" -eq 0 ] && [ "${fd_count:-0}" -ge 1 ]
