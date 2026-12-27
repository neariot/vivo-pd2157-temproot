#!/usr/bin/env bash
set -euo pipefail

# shellcheck source=scripts/lib.sh
source "$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)/lib.sh"

required=(
  "$ROOT_DIR/dist/gl2157r"
  "$ROOT_DIR/dist/gl2157s"
  "$ROOT_DIR/dist/rootsockd"
  "$ROOT_DIR/dist/rootc"
  "$ROOT_DIR/dist/perf_slide"
)

for path in "${required[@]}"; do
  if [[ ! -f "$path" ]]; then
    echo "missing $path; run make first" >&2
    exit 1
  fi
done

for name in gl2157r gl2157s rootsockd rootc perf_slide; do
  adb_push_file "$ROOT_DIR/dist/$name" "/data/local/tmp/$name"
done

for path in \
  "$ROOT_DIR/scripts/bg_run.sh" \
  "$ROOT_DIR/scripts/root_loop.sh" \
  "$ROOT_DIR/scripts/chroot_ssh_start_cmd.sh" \
  "$ROOT_DIR/scripts"/np_*.sh \
  "$ROOT_DIR/chroot/chrootubuntu-ssh.sh" \
  "$ROOT_DIR/chroot/start-chrootubuntu.sh"; do
  adb_push_file "$path" "/data/local/tmp/$(basename -- "$path")"
done

for path in "$ROOT_DIR/tools/ksu"/*.sh; do
  adb_push_file "$path" "/data/local/tmp/$(basename -- "$path")"
done

adb_shell 'chmod 755 /data/local/tmp/gl2157r /data/local/tmp/gl2157s /data/local/tmp/rootsockd /data/local/tmp/rootc /data/local/tmp/perf_slide /data/local/tmp/bg_run.sh /data/local/tmp/root_loop.sh /data/local/tmp/np_*.sh /data/local/tmp/chrootubuntu-ssh.sh /data/local/tmp/start-chrootubuntu.sh /data/local/tmp/chroot_ssh_start_cmd.sh /data/local/tmp/ksu-*.sh /data/local/tmp/manager-*.sh /data/local/tmp/termux-*.sh /data/local/tmp/install-termux-native-probe.sh'

echo "deployed runtime files to /data/local/tmp"
