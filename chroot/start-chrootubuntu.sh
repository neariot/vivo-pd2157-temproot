#!/system/bin/sh
# Headless Ubuntu 24.04 chroot launcher (no X11).
# Run as root: sh /data/local/tmp/start-chrootubuntu.sh
set -u

CHROOT=/data/local/tmp/chrootubuntu
BB=/system/bin/toybox
CHROOT_PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
CHROOT_TMP=/tmp
CHROOT_HOME=/root
PIDFILE="$CHROOT/run/sshd.pid"
ADDED_MOUNTS=

if [ "$(id -u)" != 0 ]; then
  echo "root required: sh $0" >&2
  exit 1
fi

# Article's setuid fix; harmless if the kernel rejects the remount.
$BB mount -o remount,dev,suid /data 2>/dev/null || \
  echo "warning: /data remount with suid failed" >&2

is_mounted() { grep -qs " $1 " /proc/mounts; }

sshd_running() {
  [ -s "$PIDFILE" ] || return 1
  read -r sshd_pid < "$PIDFILE" 2>/dev/null || return 1
  case "$sshd_pid" in
    ""|*[!0-9]*) return 1 ;;
  esac
  kill -0 "$sshd_pid" 2>/dev/null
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

prepare_mounts() {
  mount_path "$CHROOT/dev" --bind /dev || return 1
  mount_path "$CHROOT/proc" --bind /proc || return 1
  mount_path "$CHROOT/sys" --bind /sys || return 1
  $BB mkdir -p "$CHROOT/dev/pts" "$CHROOT/dev/shm"
  mount_path "$CHROOT/dev/pts" -t devpts devpts || return 1
  mount_path "$CHROOT/dev/shm" -t tmpfs -o size=256M tmpfs || return 1
  $BB mkdir -p "$CHROOT/sdcard"
  mount_path "$CHROOT/sdcard" --bind /sdcard || return 1
}

if ! prepare_mounts; then
  echo "failed to prepare chroot mounts" >&2
  cleanup_added_mounts || true
  exit 1
fi

if [ "$#" -gt 0 ]; then
  PATH="$CHROOT_PATH" HOME="$CHROOT_HOME" TMPDIR="$CHROOT_TMP" \
    TMP="$CHROOT_TMP" TEMP="$CHROOT_TMP" \
    $BB chroot "$CHROOT" /bin/bash -c "$*"
  rc=$?
else
  PATH="$CHROOT_PATH" HOME="$CHROOT_HOME" TMPDIR="$CHROOT_TMP" \
    TMP="$CHROOT_TMP" TEMP="$CHROOT_TMP" \
    $BB chroot "$CHROOT" /bin/bash -l
  rc=$?
fi

if sshd_running; then
  echo "sshd is running; leaving chroot mounts active" >&2
else
  cleanup_all_mounts || true
fi
exit $rc
