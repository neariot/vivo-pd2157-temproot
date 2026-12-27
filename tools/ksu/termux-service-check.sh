#!/system/bin/sh

HOME_DIR=/data/data/com.termux/files/home
PREFIX=/data/data/com.termux/files/usr

echo "termux_properties_begin"
if [ -f "$HOME_DIR/.termux/termux.properties" ]; then
    cat "$HOME_DIR/.termux/termux.properties"
else
    echo "missing $HOME_DIR/.termux/termux.properties"
fi
echo "termux_properties_end"

ls -ldZ "$HOME_DIR/.termux" "$HOME_DIR" "$PREFIX" "$PREFIX/bin"
ls -lZ "$PREFIX/bin/bash" "$PREFIX/bin/ubuntu" "$PREFIX/lib/libtermux-exec-ld-preload.so"
ls -lZ /data/local/tmp/ksu-su "$PREFIX/bin/ksu-su" 2>/dev/null || true
sha256sum /data/local/tmp/ksu-su "$PREFIX/bin/ksu-su" 2>/dev/null || true

if [ -f "$HOME_DIR/pd2157-native-probe.out" ]; then
    echo "native_probe_output_begin"
    cat "$HOME_DIR/pd2157-native-probe.out"
    echo "native_probe_output_end"
else
    echo "missing $HOME_DIR/pd2157-native-probe.out"
fi

echo "termux_processes_begin"
ps -AZ -o USER,PID,PPID,STAT,NAME,ARGS | grep -E 'u0_a912|pd2157-native|ssh .*2222' || true
echo "termux_processes_end"
