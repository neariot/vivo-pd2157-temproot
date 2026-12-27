#!/system/bin/sh

KS=/data/adb/ksud
PKG=com.sukisu.nova
CERT_SIZE=860
CERT_HASH=947ae944f3de4ed4c21a7e4f7953ecf351bfa2b36239da37a34111ad29993eef

echo "manager_before_begin"
"$KS" manager list 2>&1
echo "manager_before_rc=$?"
echo "manager_before_end"

echo "manager_add_begin"
"$KS" manager add "$PKG" "$CERT_SIZE" "$CERT_HASH" 2>&1
echo "manager_add_rc=$?"
echo "manager_add_end"

echo "manager_enable_begin"
"$KS" manager set-enabled true 2>&1
echo "manager_enable_rc=$?"
echo "manager_enable_end"

echo "manager_after_begin"
"$KS" manager list 2>&1
echo "manager_after_rc=$?"
echo "manager_after_end"

echo "manager_uid_status_begin"
/data/local/tmp/ksu_appctl status 10007 2>&1
echo "manager_uid_status_rc=$?"
echo "manager_uid_status_end"
