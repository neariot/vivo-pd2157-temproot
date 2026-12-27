#!/data/data/com.termux/files/usr/bin/bash

set +e
PREFIX=/data/data/com.termux/files/usr
HOME_DIR=/data/data/com.termux/files/home
OUT=$HOME_DIR/pd2157-native-probe.out

exec >"$OUT" 2>&1

echo "native_begin"
id
printf 'groups=%s\n' "$(id -G)"
printf 'context=%s\n' "$(cat /proc/self/attr/current)"
printf 'pid=%s ppid=%s\n' "$$" "$PPID"
printf 'HOME=%s\nPREFIX=%s\nPATH=%s\nTMPDIR=%s\nLD_PRELOAD=%s\n' \
    "$HOME" "$PREFIX" "$PATH" "$TMPDIR" "$LD_PRELOAD"

echo "ksu_su_repeat_begin"
for n in 1 2 3 4 5 6 7 8 9 10; do
    result=$(timeout 20 "$PREFIX/bin/ksu-su" -c \
        'id -u; /system/bin/getenforce; cat /proc/sys/kernel/random/boot_id; cat /proc/self/attr/current | tr -d "\\000"' 2>&1)
    rc=$?
    printf 'ksu_su[%s] rc=%s result=%s\n' "$n" "$rc" "$result"
done
echo "ksu_su_repeat_end"

echo "ubuntu_repeat_begin"
for n in 1 2 3; do
    result=$(timeout --foreground 20 "$PREFIX/bin/ubuntu" \
        'id -un; hostname; uname -r; sed -n "s/^PRETTY_NAME=//p" /etc/os-release' 2>&1)
    rc=$?
    printf 'ubuntu[%s] rc=%s result=%s\n' "$n" "$rc" "$result"
done
echo "ubuntu_repeat_end"

echo "native_end"
chmod 600 "$OUT"
