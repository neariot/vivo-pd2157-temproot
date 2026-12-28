#!/system/bin/sh

log=/data/local/tmp/manager-binder-audit.log
kmsg=/data/local/tmp/manager-binder-audit.kmsg
logcat -d -v brief 2>/dev/null > "$log"
timeout 2 cat /proc/kmsg 2>/dev/null > "$kmsg" || true

log_bad=$(grep -Eic \
    'BR_FAILED_REPLY|FAILED BINDER TRANSACTION|binder:.*transaction failed|29201/-1' \
    "$log" 2>/dev/null || true)
kmsg_bad=$(grep -Eic \
    'BR_FAILED_REPLY|FAILED BINDER TRANSACTION|binder:.*transaction failed|29201/-1' \
    "$kmsg" 2>/dev/null || true)

echo "logcat_binder_failures_in_buffer=${log_bad:-0}"
echo "kmsg_binder_failures_since_last_read=${kmsg_bad:-0}"
echo "logcat_matches_begin"
grep -Ei \
    'BR_FAILED_REPLY|FAILED BINDER TRANSACTION|binder:.*transaction failed|29201/-1|KernelSU|KsuCli|install result|Displayed com.sukisu.nova' \
    "$log" 2>/dev/null | tail -120 || true
echo "logcat_matches_end"
echo "kmsg_matches_begin"
grep -Ei \
    'BR_FAILED_REPLY|FAILED BINDER TRANSACTION|binder:.*transaction failed|29201/-1' \
    "$kmsg" 2>/dev/null | tail -80 || true
echo "kmsg_matches_end"
