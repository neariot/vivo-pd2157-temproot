#!/system/bin/sh
# Manage headless OpenSSH (port 2222) inside the Ubuntu 24.04 chroot.
# Run through rootc or another root shell:
#   sh /data/local/tmp/chrootubuntu-ssh.sh start|stop|status
set -u

CHROOT=/data/local/tmp/chrootubuntu
BB=/system/bin/toybox
CHROOT_PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
PIDFILE="$CHROOT/run/sshd.pid"
LOG=/data/local/tmp/chrootubuntu-sshd.log
ADDED_MOUNTS=
SSHD_PID=

if [ "$(id -u)" != 0 ]; then
  echo "root required: sh $0 start|stop|status" >&2
  exit 1
fi

is_mounted() { grep -qs " $1 " /proc/mounts; }

sshd_running() {
  SSHD_PID=
  [ -s "$PIDFILE" ] || return 1
  read -r SSHD_PID < "$PIDFILE" 2>/dev/null || return 1
  case "$SSHD_PID" in
    ""|*[!0-9]*) SSHD_PID=; return 1 ;;
  esac
  if ! kill -0 "$SSHD_PID" 2>/dev/null; then
    SSHD_PID=
    return 1
  fi
  # A stale pidfile after a reboot can point at an unrelated process.
  if [ "$($BB readlink "/proc/$SSHD_PID/root" 2>/dev/null)" != "$CHROOT" ]; then
    SSHD_PID=
    return 1
  fi
  case "$($BB cat "/proc/$SSHD_PID/comm" 2>/dev/null || true)" in
    sshd*) ;;
    *) SSHD_PID=; return 1 ;;
  esac
}

port_listening() {
  if command -v ss >/dev/null 2>&1; then
    ss -ltn 2>/dev/null | grep -q ':2222 '
  else
    grep -qiE ':(08AE) ' /proc/net/tcp /proc/net/tcp6 2>/dev/null
  fi
}

mount_path() {
  target=$1
  shift
  if is_mounted "$target"; then
    return 0
  fi
  $BB mount "$@" "$target" || return 1
  ADDED_MOUNTS="$ADDED_MOUNTS $target"
}

prepare_mounts() {
  $BB mount -o remount,dev,suid /data 2>/dev/null || \
    echo "warning: /data remount with suid failed" >&2
  mount_path "$CHROOT/dev" --bind /dev || return 1
  mount_path "$CHROOT/proc" --bind /proc || return 1
  mount_path "$CHROOT/sys" --bind /sys || return 1
  $BB mkdir -p "$CHROOT/dev/pts" "$CHROOT/dev/shm"
  mount_path "$CHROOT/dev/pts" -t devpts devpts || return 1
  mount_path "$CHROOT/dev/shm" -t tmpfs -o size=256M tmpfs || return 1
  $BB mkdir -p "$CHROOT/sdcard"
  mount_path "$CHROOT/sdcard" --bind /sdcard || return 1
}

cleanup_added_mounts() {
  rc=0
  for m in "$CHROOT/sdcard" "$CHROOT/dev/shm" "$CHROOT/dev/pts" \
           "$CHROOT/sys" "$CHROOT/proc" "$CHROOT/dev"; do
    case " $ADDED_MOUNTS " in
      *" $m "*)
        if ! $BB umount "$m" 2>/dev/null; then
          echo "warning: could not unmount $m" >&2
          rc=1
        fi
        ;;
    esac
  done
  return $rc
}

cleanup_all_mounts() {
  rc=0
  for m in "$CHROOT/sdcard" "$CHROOT/dev/shm" "$CHROOT/dev/pts" \
           "$CHROOT/sys" "$CHROOT/proc" "$CHROOT/dev"; do
    if is_mounted "$m" && ! $BB umount "$m" 2>/dev/null; then
      echo "warning: could not unmount $m" >&2
      rc=1
    fi
  done
  return $rc
}

# PIDs of sshd processes whose root is $CHROOT.  Filtering on comm with the
# shell builtin first avoids spawning busybox for every process in /proc.
chroot_sshd_pids() {
  for comm_file in /proc/[0-9]*/comm; do
    [ -r "$comm_file" ] || continue
    read -r comm <"$comm_file" 2>/dev/null || continue
    case "$comm" in
      sshd*) ;;
      *) continue ;;
    esac
    pid=${comm_file#/proc/}
    pid=${pid%/comm}
    [ "$($BB readlink "/proc/$pid/root" 2>/dev/null)" = "$CHROOT" ] || continue
    printf '%s\n' "$pid"
  done
}

chroot_has_sshd() {
  [ -n "$(chroot_sshd_pids)" ]
}

signal_chroot_sshd() {
  sig=$1
  for pid in $(chroot_sshd_pids); do
    kill "-$sig" "$pid" 2>/dev/null || true
  done
}

start_sshd() {
  if sshd_running; then
    echo "sshd already running (pid $SSHD_PID, port 2222)"
    return 0
  fi
  rm -f "$PIDFILE"
  if ! prepare_mounts; then
    echo "failed to prepare chroot mounts" >&2
    cleanup_added_mounts || true
    return 1
  fi
  if ! $BB chroot "$CHROOT" /bin/mkdir -p /run/sshd || \
     ! $BB chroot "$CHROOT" /bin/chmod 755 /run/sshd; then
    echo "failed to prepare /run/sshd" >&2
    cleanup_added_mounts || true
    return 1
  fi
  : > "$LOG"
  $BB chroot "$CHROOT" /usr/bin/env -i \
    PATH="$CHROOT_PATH" HOME=/root TMPDIR=/tmp TMP=/tmp TEMP=/tmp \
    /usr/sbin/sshd -f /etc/ssh/sshd_config </dev/null >>"$LOG" 2>&1
  rc=$?
  if [ "$rc" -ne 0 ]; then
    echo "sshd failed to start (rc=$rc)" >&2
    tail -n 12 "$LOG" 2>/dev/null >&2 || true
    cleanup_added_mounts || true
    return 1
  fi
  i=0
  while [ "$i" -lt 25 ]; do
    if sshd_running; then
      break
    fi
    $BB sleep 0.2
    i=$((i + 1))
  done
  if ! sshd_running || ! port_listening; then
    echo "sshd did not become ready on port 2222" >&2
    tail -n 12 "$LOG" 2>/dev/null >&2 || true
    signal_chroot_sshd TERM
    cleanup_added_mounts || true
    return 1
  fi
  echo "sshd started: pid $SSHD_PID, port 2222"
  echo "mounts stay active; stop with: sh $0 stop"
}

stop_sshd() {
  if sshd_running; then
    echo "stopping sshd (pid $SSHD_PID)"
    kill -TERM "$SSHD_PID" 2>/dev/null || true
  else
    echo "sshd is not running"
  fi
  signal_chroot_sshd TERM
  i=0
  while [ "$i" -lt 10 ]; do
    if ! chroot_has_sshd; then
      break
    fi
    $BB sleep 0.2
    i=$((i + 1))
  done
  signal_chroot_sshd KILL
  rm -f "$PIDFILE"
  if cleanup_all_mounts; then
    echo "sshd stopped; chroot mounts cleaned"
  else
    echo "sshd stopped, but one or more chroot mounts are still busy" >&2
    return 1
  fi
}

status_sshd() {
  if sshd_running; then
    echo "sshd: running (pid $SSHD_PID)"
  else
    echo "sshd: stopped"
  fi
  if port_listening; then
    echo "listener: port 2222"
  else
    echo "listener: none"
  fi
  found=0
  for m in "$CHROOT/dev" "$CHROOT/proc" "$CHROOT/sys" \
           "$CHROOT/dev/pts" "$CHROOT/dev/shm" "$CHROOT/sdcard"; do
    if is_mounted "$m"; then
      echo "mounted: $m"
      found=1
    fi
  done
  [ "$found" -eq 1 ] || echo "mounted: none"
}

case "${1:-status}" in
  start) start_sshd ;;
  stop) stop_sshd ;;
  status) status_sshd ;;
  *)
    echo "usage: sh $0 start|stop|status" >&2
    exit 2
    ;;
esac
