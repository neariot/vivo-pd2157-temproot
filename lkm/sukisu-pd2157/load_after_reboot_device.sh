#!/system/bin/sh
# Device-side insmod driver.  rootc -f sends this file to the root daemon, so
# expansion of $? happens in Android sh rather than Windows PowerShell.

. /data/local/tmp/ksu-load.args

insmod /data/local/tmp/ksu.ko \
    kln="$KLN" \
    sys_call_table="$SYSCALL_TABLE" \
    allow_shell="$ALLOW_SHELL" \
    stop_at="$STOP_AT" \
    tracepoint_noop=0 \
    elevate_stage=0
rc=$?

echo "KSU_INSMOD_RC=$rc"
exit "$rc"
