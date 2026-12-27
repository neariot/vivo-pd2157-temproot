#!/system/bin/sh

MANAGER_UID=$(awk '$1 == "com.sukisu.nova" { print $2; exit }' /data/system/packages.list)
TERMUX_UID=10912

echo "boot=$(cat /proc/sys/kernel/random/boot_id)"
echo "selinux=$(getenforce)"
echo "stage=$(cat /sys/module/kernelsu/parameters/init_stage)"
echo "module=$(grep '^kernelsu ' /proc/modules)"
echo "manager_uid=${MANAGER_UID:-missing}"

if [ -n "$MANAGER_UID" ]; then
    echo "manager_status_begin"
    /data/local/tmp/ksu_appctl status "$MANAGER_UID" 2>&1
    echo "manager_status_rc=$?"
    echo "manager_status_end"
fi

echo "termux_status_begin"
/data/local/tmp/ksu_appctl status "$TERMUX_UID" 2>&1
echo "termux_status_rc=$?"
echo "termux_status_end"

echo "ksu_runtime_paths_begin"
ls -ldZ /data/adb /data/adb/ksu /data/adb/ksu/bin /data/adb/modules 2>&1 || true
ls -lZ /data/adb/ksud /data/adb/ksu/bin/ksud 2>&1 || true
echo "ksu_runtime_paths_end"
