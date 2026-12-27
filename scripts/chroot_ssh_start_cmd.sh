#!/system/bin/sh
{
  echo "=== chroot ssh start $(date)"
  sh /data/local/tmp/chrootubuntu-ssh.sh start 2>&1
  echo "start_rc=$?"
  echo CHROOT_SSH_START_DONE
} > /data/local/tmp/chroot_ssh_start.log 2>&1
