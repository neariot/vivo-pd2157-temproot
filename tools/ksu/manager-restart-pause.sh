#!/system/bin/sh
set -u

pkg=com.sukisu.nova
tool=/data/local/tmp/ksu-ptrace-grant-root
log=/data/local/tmp/manager-bootstrap.log
echo READY
i=0
while [ "$i" -lt 2500 ]; do
    pid="$(pidof "$pkg" 2>/dev/null)"
    if [ -n "$pid" ]; then
        kill -STOP "$pid" || exit 2
        break
    fi
    i=$((i + 1))
    sleep 0.002
done
[ -n "$pid" ] || exit 3

kill -STOP "$pid" || exit 2

cleanup() {
    kill -CONT "$pid" 2>/dev/null || true
}
trap cleanup EXIT

: > "$log"
"$tool" "$pid" fd-only >> "$log" 2>&1 || exit 4

count=1
for t in /proc/"$pid"/task/*; do
    tid="${t##*/}"
    [ "$tid" = "$pid" ] && continue
    "$tool" "$tid" seccomp-only >> "$log" 2>&1 || exit 5
    count=$((count + 1))
done

bad=0
for t in /proc/"$pid"/task/*; do
    tid="${t##*/}"
    seccomp="$(awk '/^Seccomp:/{print $2}' "$t/status" 2>/dev/null)"
    [ "$seccomp" = "0" ] || bad=$((bad + 1))
done

kill -CONT "$pid" || exit 6
trap - EXIT
echo "BOOTSTRAPPED pid=$pid threads=$count bad=$bad"
