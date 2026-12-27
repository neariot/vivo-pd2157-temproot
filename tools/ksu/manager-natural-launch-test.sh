#!/system/bin/sh

PKG=com.sukisu.nova
P=/sys/module/kernelsu/parameters

echo "boot=$(cat /proc/sys/kernel/random/boot_id)"
echo "selinux=$(getenforce)"
echo "before_uid=$(cat "$P/dbg_last_uid" 2>/dev/null)"
echo "before_setresuid=$(cat "$P/dbg_setresuid_count" 2>/dev/null)"
echo "before_manager_hook=$(cat "$P/dbg_manager_setresuid" 2>/dev/null)"
echo "before_last_setresuid=$(cat "$P/dbg_last_setresuid" 2>/dev/null)"

am force-stop "$PKG"
sleep 1
logcat -c 2>/dev/null || true
monkey -p "$PKG" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1

pid=
i=0
while [ "$i" -lt 100 ]; do
    pid=$(pidof "$PKG" 2>/dev/null)
    [ -n "$pid" ] && break
    i=$((i + 1))
    sleep 0.1
done

echo "manager_pid=${pid:-missing}"
if [ -n "$pid" ]; then
    sleep 2
    echo "manager_status_begin"
    sed -n '/^Name:/p;/^Pid:/p;/^Uid:/p;/^Gid:/p;/^Seccomp:/p' "/proc/$pid/status"
    echo "manager_context=$(cat "/proc/$pid/attr/current" 2>/dev/null)"
    echo "manager_status_end"

    total=0
    bad=0
    for t in "/proc/$pid/task"/*; do
        total=$((total + 1))
        sec=$(awk '/^Seccomp:/{print $2}' "$t/status" 2>/dev/null)
        [ "$sec" = "0" ] || bad=$((bad + 1))
    done
    echo "threads=$total bad_seccomp=$bad"

    echo "manager_fd_begin"
    ls -l "/proc/$pid/fd" 2>/dev/null | grep -F '[ksu_driver]' || true
    echo "manager_fd_end"
fi

echo "after_setresuid=$(cat "$P/dbg_setresuid_count" 2>/dev/null)"
echo "after_manager_hook=$(cat "$P/dbg_manager_setresuid" 2>/dev/null)"
echo "after_last_setresuid=$(cat "$P/dbg_last_setresuid" 2>/dev/null)"

echo "logcat_ksu_begin"
logcat -d -v brief 2>/dev/null | grep -Ei 'KernelSU|KsuCli|sukisu|seccomp|libsu' | tail -120 || true
echo "logcat_ksu_end"
