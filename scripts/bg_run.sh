#!/system/bin/sh
name="$1"
nohup sh /data/local/tmp/"$name".sh > /data/local/tmp/"$name".out 2>&1 < /dev/null &
echo "BG_PID=$!"
