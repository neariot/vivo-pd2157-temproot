#!/system/bin/sh

set -eu

HOME_DIR=/data/data/com.termux/files/home
PREFIX=/data/data/com.termux/files/usr
UID_TERMUX=$(stat -c %u "$HOME_DIR")
GID_TERMUX=$(stat -c %g "$HOME_DIR")
CTX=$(stat -c %C "$HOME_DIR")

cp /data/local/tmp/termux-native-probe.sh "$HOME_DIR/pd2157-native-probe.sh"
chown "$UID_TERMUX:$GID_TERMUX" "$HOME_DIR/pd2157-native-probe.sh"
chmod 700 "$HOME_DIR/pd2157-native-probe.sh"
chcon "$CTX" "$HOME_DIR/pd2157-native-probe.sh"

chown "$UID_TERMUX:$GID_TERMUX" "$PREFIX/bin/ubuntu"
chmod 755 "$PREFIX/bin/ubuntu"
chcon "$CTX" "$PREFIX/bin/ubuntu"

cp /data/local/tmp/ksu-su "$PREFIX/bin/ksu-su"
chown "$UID_TERMUX:$GID_TERMUX" "$PREFIX/bin/ksu-su"
chmod 755 "$PREFIX/bin/ksu-su"
chcon "$CTX" "$PREFIX/bin/ksu-su"

rm -f "$HOME_DIR/pd2157-native-probe.out"
ls -lZ "$HOME_DIR/pd2157-native-probe.sh" "$PREFIX/bin/ubuntu" "$PREFIX/bin/ksu-su"
