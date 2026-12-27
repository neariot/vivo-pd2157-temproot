#!/bin/sh
# usage: manager-threads.sh <pid>
pid="$1"
for t in /proc/"$pid"/task/*; do
  tid="${t##*/}"
  state="$(sed 's/.*) //' "$t/stat" 2>/dev/null | cut -d' ' -f1)"
  comm="$(cat "$t/comm" 2>/dev/null)"
  uid="$(awk '/^Uid:/{print $2}' "$t/status" 2>/dev/null)"
  ctx="$(cat "$t/attr/current" 2>/dev/null | tr -d '\0')"
  wchan="$(cat "$t/wchan" 2>/dev/null)"
  printf '%s %s %s %s %s %s\n' "$tid" "$state" "$uid" "$comm" "$wchan" "$ctx"
done
