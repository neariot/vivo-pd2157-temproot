#!/system/bin/sh

P=/sys/module/kernelsu/parameters
echo "boot=$(cat /proc/sys/kernel/random/boot_id)"
echo "selinux=$(getenforce)"
echo "module=$(grep '^kernelsu ' /proc/modules)"

for name in ksu_progress init_stage stop_at elevate_stage tracepoint_noop mark_all \
    ksu_mark_pid_count ksu_mark_pids dbg_hook_count dbg_last_id dbg_last_uid \
    dbg_last_euid dbg_last_compat dbg_setresuid_count dbg_manager_setresuid; do
    if [ -e "$P/$name" ]; then
        echo "$name=$(cat "$P/$name" 2>/dev/null)"
    else
        echo "$name=<absent>"
    fi
done

echo "zygote_begin"
for name in zygote zygote64; do
    for pid in $(pidof "$name" 2>/dev/null); do
        echo "$name pid=$pid"
        sed -n '/^Name:/p;/^Pid:/p;/^Uid:/p;/^Gid:/p;/^Seccomp:/p' "/proc/$pid/status"
    done
done
echo "zygote_end"

echo "manager_begin"
for pid in $(pidof com.sukisu.nova 2>/dev/null); do
    echo "manager pid=$pid"
    sed -n '/^Name:/p;/^Pid:/p;/^Uid:/p;/^Gid:/p;/^Seccomp:/p' "/proc/$pid/status"
    echo "manager_context=$(cat "/proc/$pid/attr/current" 2>/dev/null)"
    total=0
    bad=0
    for t in "/proc/$pid/task"/*; do
        total=$((total + 1))
        seccomp=$(awk '/^Seccomp:/{print $2}' "$t/status" 2>/dev/null)
        [ "$seccomp" = "0" ] || bad=$((bad + 1))
    done
    echo "manager_threads=$total manager_bad_seccomp=$bad"
    ls -l "/proc/$pid/fd" 2>/dev/null | grep -F '[ksu_driver]' || true
done
echo "manager_end"

if [ -r /data/local/tmp/ksu_handoff.log ]; then
    echo "handoff_log_begin"
    tail -40 /data/local/tmp/ksu_handoff.log
    echo "handoff_log_end"
fi
