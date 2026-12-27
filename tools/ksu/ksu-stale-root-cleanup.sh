#!/system/bin/sh

# Only terminate an old manager root-service shell that has been reparented to
# init.  The active Manager owns its root-shell children directly.
stale=""

for daemon in $(ps -A -o PID,USER,NAME 2>/dev/null | \
    awk '$2 == "root" && $3 == "com.sukisu.nova:root:0" {print $1}'); do
    parent=$(awk '/^PPid:/{print $2}' "/proc/$daemon/status" 2>/dev/null)
    [ -n "$parent" ] || continue
    parent_uid=$(awk '/^Uid:/{print $2}' "/proc/$parent/status" 2>/dev/null)
    parent_ppid=$(awk '/^PPid:/{print $2}' "/proc/$parent/status" 2>/dev/null)
    parent_name=$(cat "/proc/$parent/comm" 2>/dev/null)
    if [ "$parent_uid" = "0" ] && [ "$parent_ppid" = "1" ] && [ "$parent_name" = "sh" ]; then
        echo "stale_daemon=$daemon stale_shell=$parent"
        stale="$stale $daemon $parent"
    fi
done

# A killed Manager can also leave its sibling libsu shell orphaned by init.
# Current Manager-owned shells remain direct children of the app process.
for shell in $(ps -A -o PID,USER,NAME 2>/dev/null | \
    awk '$2 == "root" && $3 == "sh" {print $1}'); do
    parent=$(awk '/^PPid:/{print $2}' "/proc/$shell/status" 2>/dev/null)
    [ "$parent" = "1" ] || continue
    cmdline=$(tr '\000' ' ' < "/proc/$shell/cmdline" 2>/dev/null)
    if [ "$cmdline" = "sh" ] || [ "$cmdline" = "sh " ]; then
        echo "orphan_shell=$shell"
        stale="$stale $shell"
    fi
done

if [ -z "$stale" ]; then
    echo "stale=none"
    exit 0
fi

kill -TERM $stale 2>/dev/null || true
sleep 1

remaining=""
for pid in $stale; do
    [ -e "/proc/$pid" ] && remaining="$remaining $pid"
done
if [ -n "$remaining" ]; then
    echo "kill_remaining=$remaining"
    kill -KILL $remaining 2>/dev/null || true
fi

echo "cleanup_complete"
