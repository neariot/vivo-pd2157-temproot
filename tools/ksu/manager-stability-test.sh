#!/system/bin/sh

PKG=com.sukisu.nova

i=1
while [ "$i" -le 3 ]; do
    echo "restart_run=$i begin"
    am force-stop "$PKG"
    sleep 1
    monkey -p "$PKG" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1

    pid=
    j=0
    while [ "$j" -lt 100 ]; do
        pid=$(pidof "$PKG" 2>/dev/null)
        [ -n "$pid" ] && break
        j=$((j + 1))
        sleep 0.1
    done
    if [ -z "$pid" ]; then
        echo "restart_run=$i failed_to_start"
        exit 1
    fi

    sleep 3
    echo "restart_run=$i pid=$pid"
    /data/local/tmp/rootc -f /data/local/tmp/manager-verify.sh
    rc=$?
    echo "restart_run=$i verify_rc=$rc"
    [ "$rc" -eq 0 ] || exit "$rc"
    i=$((i + 1))
done

echo "MANAGER_STABILITY_OK=3"
