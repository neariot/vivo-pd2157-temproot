#!/usr/bin/env bash
set -u

# Rebuild the boot-scoped GhostLock root chain and start chroot sshd.
# Run after Android has finished booting.  This script never reboots the phone.

# shellcheck source=scripts/lib.sh
source "$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)/lib.sh"

NP_SCRIPTS=(
  np_pm_hb0.sh
  np_pm_node.sh
  np_pm_clr.sh
  np_pm_hb1.sh
  np_avc25.sh
  np_avc85.sh
  np_avc69.sh
  np_nosig.sh
  np_hold_victim4.sh
  np_w2i_cred.sh
  np_w3_fixuid_e766b.sh
)

work_dir=$(mktemp -d "${TMPDIR:-/tmp}/vivo-pd2157-redo.XXXXXX")
stage_dir="$work_dir/stage"
bundle="$work_dir/np_scripts.tar"
mkdir -p "$stage_dir"
trap 'rm -rf -- "$work_dir"' EXIT

echo "[0] cleanup stale hold processes / old rootsockd"
adb_shell 'rm -f /data/local/tmp/gl_park; pkill -x gl2157r; pkill -x gl2157s; true' >/dev/null 2>&1 || true
if [[ -n "${VIVO_ROOT_SSH_HOST:-}" ]]; then
  timeout 10 ssh -o ConnectTimeout=4 "$VIVO_ROOT_SSH_HOST" \
    'sudo pkill -x rootsockd; sudo pkill -x ROOT; sudo pkill -x glD0; true' \
    >/dev/null 2>&1 || true
fi

echo "[1] derive KASLR slide with perf_slide"
perf_output=$(adb_shell '/data/local/tmp/perf_slide') || exit 1
top_ip=$(printf '%s\n' "$perf_output" | awk '/count=/{split($1,a,"="); if(a[2]+0>max){max=a[2]+0; ip=$2}} END{print ip}')
if [[ -z "$top_ip" ]]; then
  echo "perf_slide did not return a sample" >&2
  exit 1
fi
ipv=${top_ip#ip=}
case "$ipv" in
  ""|*[!0-9a-fA-F]*) echo "invalid perf IP: $top_ip" >&2; exit 1 ;;
esac
slide=$(python3 -c 'import sys; ip=int(sys.argv[1], 16); print(hex((ip & ~0x1fffff) - 0xffffff8008000000))' "$ipv")
echo "  top ip: $top_ip"
echo "  slide: $slide"

echo "[2] stage per-boot scripts and push them"
for name in "${NP_SCRIPTS[@]}"; do
  cp "$ROOT_DIR/scripts/$name" "$stage_dir/$name"
  sed -i -E "s/^export GHOSTLOCK_SLIDE=.*/export GHOSTLOCK_SLIDE=$slide/" "$stage_dir/$name"
done
tar -C "$stage_dir" -cf "$bundle" "${NP_SCRIPTS[@]}"
adb_push_file "$bundle" /data/local/tmp/np_scripts.tar >/dev/null
adb_shell 'cd /data/local/tmp && tar xf np_scripts.tar && chmod 755 np_*.sh && rm np_scripts.tar' >/dev/null || exit 1

wait_match() {
  local name=$1
  local i output
  for i in $(seq 1 40); do
    output=$(adb_capture "/data/local/tmp/$name.out" 2>/dev/null || true)
    if printf '%s' "$output" | grep -q MATCH; then
      echo "  $name MATCH"
      return 0
    fi
    sleep 2
  done
  echo "  $name TIMEOUT"
  return 1
}

echo "[3] permissive_map + AVC cache + module signature gate"
node=
for name in np_pm_hb0 np_pm_node; do
  adb_shell "sh /data/local/tmp/bg_run.sh $name" >/dev/null || exit 1
  wait_match "$name" || exit 1
  if [[ "$name" == np_pm_node ]]; then
    node=$(adb_capture /data/local/tmp/np_pm_node.out | sed -n 's/.*+0x7b0 = \([0-9a-fA-F]*\).*/\1/p' | head -n 1)
    echo "  node: $node"
  fi
done
[[ -n "$node" ]] || { echo "np_pm_node did not report a node address" >&2; exit 1; }

sed -i -E "s/^export GHOSTLOCK_TARGET=.*/export GHOSTLOCK_TARGET=0x$node/" "$stage_dir/np_pm_clr.sh"
adb_push_file "$stage_dir/np_pm_clr.sh" /data/local/tmp/np_pm_clr.sh >/dev/null || exit 1
adb_shell 'chmod 755 /data/local/tmp/np_pm_clr.sh' >/dev/null || exit 1

for name in np_pm_clr np_pm_hb1 np_avc25 np_avc85 np_avc69 np_nosig; do
  adb_shell "sh /data/local/tmp/bg_run.sh $name" >/dev/null || exit 1
  wait_match "$name" || exit 1
done

echo "[4] hold victim + W2 + W3"
adb_shell 'sh /data/local/tmp/bg_run.sh np_hold_victim4' >/dev/null || exit 1
cred=
for _ in $(seq 1 40); do
  output=$(adb_capture /data/local/tmp/np_hold_victim4.out 2>/dev/null || true)
  cred=$(printf '%s\n' "$output" | sed -n 's/.*VICTIM_TASK=[0-9a-fA-F]* tid=[0-9]* cred=\([0-9a-fA-F]*\).*/\1/p' | head -n 1)
  [[ -n "$cred" ]] && break
  sleep 2
done
echo "  victim cred: $cred"
[[ -n "$cred" ]] || { echo "victim cred was not reported" >&2; exit 1; }

sed -i -E "s/^export GHOSTLOCK_TARGET=.*/export GHOSTLOCK_TARGET=0x$cred/" "$stage_dir/np_w2i_cred.sh"
adb_push_file "$stage_dir/np_w2i_cred.sh" /data/local/tmp/np_w2i_cred.sh >/dev/null || exit 1
adb_shell 'chmod 755 /data/local/tmp/np_w2i_cred.sh' >/dev/null || exit 1
adb_shell 'sh /data/local/tmp/bg_run.sh np_w2i_cred' >/dev/null || exit 1
wait_match np_w2i_cred || exit 1
adb_shell 'sh /data/local/tmp/bg_run.sh np_w3_fixuid_e766b' >/dev/null || exit 1
wait_match np_w3_fixuid_e766b || exit 1

echo "[5] wait for rootsockd"
alive=0
for _ in $(seq 1 30); do
  output=$(adb_shell "/data/local/tmp/rootc 'echo alive'" 2>/dev/null || true)
  if printf '%s' "$output" | grep -q alive; then
    echo "  rootsockd alive: $output"
    alive=1
    break
  fi
  sleep 2
done
[[ "$alive" == 1 ]] || { echo "rootsockd not answering" >&2; exit 1; }

echo "[6] start chroot sshd and park idle GhostLock threads"
adb_push_file "$ROOT_DIR/scripts/chroot_ssh_start_cmd.sh" /data/local/tmp/chroot_ssh_start_cmd.sh >/dev/null || exit 1
adb_shell 'chmod 755 /data/local/tmp/chroot_ssh_start_cmd.sh' >/dev/null || exit 1
adb_shell "/data/local/tmp/rootc 'sh /data/local/tmp/chroot_ssh_start_cmd.sh'" >/dev/null 2>&1 || true
for _ in $(seq 1 20); do
  output=$(adb_capture /data/local/tmp/chroot_ssh_start.log 2>/dev/null || true)
  if printf '%s' "$output" | grep -q 'start_rc=0'; then
    adb_shell 'touch /data/local/tmp/gl_park' >/dev/null 2>&1 || true
    echo "  sshd started"
    echo "  parked"

    echo "[7] restore SELinux enforcing"
    adb_shell "/data/local/tmp/rootc 'echo 1 > /sys/fs/selinux/enforce'" >/dev/null 2>&1 || {
      echo "failed to restore SELinux enforcing" >&2
      exit 1
    }
    enforce=$(adb_shell 'cat /sys/fs/selinux/enforce' 2>/dev/null | tr -d '\r\n')
    if [[ "$enforce" != 1 ]]; then
      echo "SELinux restore verification failed: enforce=$enforce" >&2
      exit 1
    fi
    echo "  SELinux enforcing"
    exit 0
  fi
  sleep 2
done

echo "sshd start failed or timed out" >&2
exit 1
