#!/usr/bin/env bash
# Load one staged PD2157 KernelSU-family LKM after GhostLock is ready.
# The script never reboots and never calls rmmod.
#
# Usage:
#   bash lkm/sukisu-pd2157/reload_after_reboot.sh [stage] [module] [mode]
#
# mode is one of: load, --dry-run, --prepare.
set -euo pipefail

HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd -- "$HERE/../.." && pwd)

# shellcheck source=../../scripts/lib.sh
source "$ROOT/scripts/lib.sh"

STAGE=${1:-154}
MODULE=${2:-$HERE/kernelsu-pd2157.ko}
MODE=${3:-load}

KSU_KLN_OFFSET=${KSU_KLN_OFFSET:-0x147280}
KSU_SYSCALL_TABLE_OFFSET=${KSU_SYSCALL_TABLE_OFFSET:-0x19808a8}
KSU_ALLOW_SHELL=${KSU_ALLOW_SHELL:-1}
# Full late-load init inserts ~43 1.2-second diagnostic sleeps and takes about
# a minute; ADB_CMD_TIMEOUT's 40-second default would kill the transport while
# the device-side insmod is still running and report a false failure.
KSU_INSMOD_TIMEOUT=${KSU_INSMOD_TIMEOUT:-180}

case "$STAGE" in
    703|704|705|706|707|708|31|32|33|34|35|36|37|38|39|40|41|42|43|44|150|151|152|153|154) ;;
    *) echo "unsupported stop_at stage: $STAGE" >&2; exit 2 ;;
esac
case "$MODE" in
    load|--dry-run|--prepare) ;;
    *) echo "unsupported mode: $MODE" >&2; exit 2 ;;
esac
if [[ ! -f "$MODULE" ]]; then
    echo "missing module: $MODULE" >&2
    exit 2
fi

local_sha=$(sha256sum "$MODULE" | awk '{print $1}')
boot_before=$(adb_shell 'cat /proc/sys/kernel/random/boot_id' | tr -d '\r')
loaded=$(adb_shell 'grep kernelsu /proc/modules 2>/dev/null || true' | tr -d '\r')

if [[ -n "$loaded" && "$MODE" == load ]]; then
    echo "kernelsu is already loaded; this script never calls rmmod." >&2
    printf '%s\n' "$loaded" >&2
    echo "Use --dry-run to inspect addresses or --prepare to upload a module." >&2
    exit 2
fi

root_id=$(adb_shell '/data/local/tmp/rootc id 2>/dev/null || true' | tr -d '\r')
if ! printf '%s\n' "$root_id" | grep -q 'uid=0'; then
    echo "GhostLock root channel is not ready; run scripts/redo_chain.sh first." >&2
    exit 2
fi

perf_output=$(adb_shell '/data/local/tmp/perf_slide' | tr -d '\r')
top_ip=$(printf '%s\n' "$perf_output" | awk '
    /count=/ {
        split($1, c, "=");
        split($2, ip, "=");
        if (c[2] + 0 > max) {
            max = c[2] + 0;
            best = ip[2];
        }
    }
    END { print best }
')
if ! printf '%s\n' "$top_ip" | grep -Eq '^ffffff[0-9a-f]{10}$'; then
    echo "failed to parse perf_slide output: $top_ip" >&2
    exit 1
fi

read -r slide ktext kln sys_call_table < <(
    python3 - "$top_ip" "$KSU_KLN_OFFSET" "$KSU_SYSCALL_TABLE_OFFSET" <<'PY'
import sys

ip = int(sys.argv[1], 16)
kln_offset = int(sys.argv[2], 0)
syscall_table_offset = int(sys.argv[3], 0)
slide = (ip & ~0x1FFFFF) - 0xFFFFFF8008000000
text = 0xFFFFFF8008080000 + slide
print(hex(slide), hex(text), hex(text + kln_offset), hex(text + syscall_table_offset))
PY
)

echo "boot_before=$boot_before"
echo "perf_ip=$top_ip slide=$slide"
echo "ktext=$ktext"
echo "kln=$kln"
echo "sys_call_table=$sys_call_table"
echo "stage=$STAGE module=$MODULE"
echo "sha256=$local_sha"

if [[ "$MODE" == --dry-run ]]; then
    exit 0
fi

adb_push_file "$MODULE" /data/local/tmp/ksu.ko >/dev/null
remote_sha=$(adb_shell 'sha256sum /data/local/tmp/ksu.ko' | awk '{print $1}' | tr -d '\r')
if [[ "$remote_sha" != "$local_sha" ]]; then
    echo "uploaded module hash mismatch: local=$local_sha remote=$remote_sha" >&2
    exit 1
fi
echo "uploaded=$remote_sha"

if [[ "$MODE" == --prepare ]]; then
    exit 0
fi

adb_push_file "$HERE/load_after_reboot_device.sh" /data/local/tmp/ksu-load.sh >/dev/null
adb_shell "printf 'KLN=%s\nSYSCALL_TABLE=%s\nALLOW_SHELL=%s\nSTOP_AT=%s\n' '$kln' '$sys_call_table' '$KSU_ALLOW_SHELL' '$STAGE' > /data/local/tmp/ksu-load.args" >/dev/null

# Run the expansion-sensitive insmod line from a device-side file.  On the
# win-wb transport a literal $? in the adb argument is expanded by PowerShell
# to True before adb receives it; rootc -f keeps all expansion in Android sh.
set +e
load_output=$(ADB_CMD_TIMEOUT="$KSU_INSMOD_TIMEOUT" adb_shell '/data/local/tmp/rootc -f /data/local/tmp/ksu-load.sh' 2>&1)
load_transport_rc=$?
set -e
printf '%s\n' "$load_output"
echo "insmod_transport_rc=$load_transport_rc"
if ! printf '%s\n' "$load_output" | grep -q 'KSU_INSMOD_RC=0'; then
    echo "insmod did not report success" >&2
    exit 1
fi

boot_after=$(adb_shell 'cat /proc/sys/kernel/random/boot_id' | tr -d '\r')
progress=$(adb_shell "/data/local/tmp/rootc 'cat /sys/module/kernelsu/parameters/init_stage'" | tr -d '\r')
module_line=$(adb_shell 'grep kernelsu /proc/modules' | tr -d '\r')

echo "boot_after=$boot_after"
echo "progress=$progress"
echo "module_line=$module_line"

if [[ "$boot_after" != "$boot_before" ]]; then
    echo "boot ID changed during load; treat this stage as unverified." >&2
    exit 1
fi
if [[ "$progress" != "$STAGE" ]]; then
    echo "progress mismatch: expected=$STAGE observed=$progress" >&2
    exit 1
fi
if ! printf '%s\n' "$module_line" | grep -q 'Live'; then
    echo "kernelsu is not Live after load" >&2
    exit 1
fi
echo "KSU_STAGE_OK=$STAGE"
