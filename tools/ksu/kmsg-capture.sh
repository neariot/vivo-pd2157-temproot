#!/system/bin/sh
set -u

out=${1:?output path required}
exec 3>>"$out"

# /proc/kmsg is destructive.  Persist policy and fault lines synchronously so
# an unexpected reset still leaves the tail needed to distinguish the crash.
while IFS= read -r line; do
    printf '%s\n' "$line" >&3
    case "$line" in
        *KernelSU*|*SELinux*|*selinux*|*BUG:*|*Oops*|*panic*|*Panic*|\
        *watchdog*|*Watchdog*|*Call\ trace*|*scheduling\ while*|*Hard\ LOCKUP*)
            sync
            ;;
    esac
done < /proc/kmsg
