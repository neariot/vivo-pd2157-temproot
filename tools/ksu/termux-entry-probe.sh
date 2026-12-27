#!/system/bin/sh

# Diagnostic only: this helper starts in the GhostLock u:r:kernel:s0 domain and
# tries to setcon() into the Termux domain. On this kernel/boot that transition
# SIGSEGVs inside the /proc/self/attr/current write. The validated entry is
# tools/termux-native-probe.sh, launched by a real Termux shell.

PREFIX=/data/data/com.termux/files/usr
HOME=/data/data/com.termux/files/home
TERMUX_CTX=u:r:untrusted_app_27:s0:c144,c259,c512,c768
TERMUX_GROUPS=3003,9997,20912,50912,99909997
TERMUX_UID=10912

export TERMUX_RUN_GROUPS=$TERMUX_GROUPS
export HOME
export PREFIX
export PATH=$PREFIX/bin:/system/bin:/system/xbin
export TMPDIR=$PREFIX/tmp
export SHELL=$PREFIX/bin/bash
export TERM=xterm-256color
export LANG=en_US.UTF-8
export LD_PRELOAD=$PREFIX/lib/libtermux-exec-ld-preload.so
export TERMUX_RUN_TRACE=1

echo "probe_env uid=$(id -u) groups=$(id -G) context=$(cat /proc/self/attr/current)"

echo "probe_helper_basic_begin"
nogroups() {
    TERMUX_RUN_GROUPS=- /data/local/tmp/termux-run "$1" "$2" "$3"
}
nogroups 0 u:r:kernel:s0 /system/bin/id
echo "probe_helper_basic_rc=$?"

echo "probe_helper_uid_only_begin"
nogroups "$TERMUX_UID" u:r:kernel:s0 /system/bin/id
echo "probe_helper_uid_only_rc=$?"

echo "probe_helper_context_only_begin"
nogroups 0 "$TERMUX_CTX" /system/bin/id
echo "probe_helper_context_only_rc=$?"

echo "probe_helper_setcon_s0_begin"
nogroups 0 u:r:untrusted_app_27:s0 /system/bin/id
echo "probe_helper_setcon_s0_rc=$?"

echo "probe_helper_setcon_c144_begin"
nogroups 0 u:r:untrusted_app_27:s0:c144 /system/bin/id
echo "probe_helper_setcon_c144_rc=$?"

echo "probe_helper_groups_only_begin"
TERMUX_RUN_GROUPS=$TERMUX_GROUPS /data/local/tmp/termux-run 0 u:r:kernel:s0 /system/bin/id
echo "probe_helper_groups_only_rc=$?"

echo "probe_helper_uid_context_begin"
nogroups "$TERMUX_UID" "$TERMUX_CTX" /system/bin/id
echo "probe_helper_uid_context_rc=$?"

echo "probe_helper_no_preload_begin"
old_preload=$LD_PRELOAD
unset LD_PRELOAD
/data/local/tmp/termux-run "$TERMUX_UID" "$TERMUX_CTX" "$PREFIX/bin/id"
echo "probe_helper_no_preload_rc=$?"
export LD_PRELOAD=$old_preload

echo "probe_id_begin"
/data/local/tmp/termux-run "$TERMUX_UID" "$TERMUX_CTX" "$PREFIX/bin/id"
echo "probe_id_rc=$?"

echo "probe_bash_begin"
/data/local/tmp/termux-run "$TERMUX_UID" "$TERMUX_CTX" "$PREFIX/bin/bash" -lc '
printf "bash_uid=%s bash_groups=%s bash_ctx=%s\\n" "$(id -u)" "$(id -G)" "$(cat /proc/self/attr/current)"
printf "bash_path=%s\\n" "$PATH"
printf "bash_ld_preload=%s\\n" "$LD_PRELOAD"
'
echo "probe_bash_rc=$?"

echo "probe_ksu_su_begin"
/data/local/tmp/termux-run "$TERMUX_UID" "$TERMUX_CTX" /data/local/tmp/ksu-su -c 'id; cat /proc/self/attr/current'
echo "probe_ksu_su_rc=$?"

echo "probe_ubuntu_begin"
/data/local/tmp/termux-run "$TERMUX_UID" "$TERMUX_CTX" "$PREFIX/bin/ubuntu" true
echo "probe_ubuntu_rc=$?"

echo "probe_dmesg_begin"
dmesg | tail -n 40
echo "probe_dmesg_rc=$?"
