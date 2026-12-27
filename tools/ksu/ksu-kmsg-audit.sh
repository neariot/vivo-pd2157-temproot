#!/system/bin/sh

echo "dmesg_begin"
dmesg 2>/dev/null | grep -E 'manager setresuid hook|ksu fd installed|direct setresuid' | tail -40 || true
echo "dmesg_end"

echo "kmsg_begin"
timeout 2 cat /proc/kmsg 2>/dev/null | \
    grep -E 'manager setresuid hook|ksu fd installed|direct setresuid' | tail -40 || true
echo "kmsg_end"
