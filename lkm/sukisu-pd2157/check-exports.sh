#!/usr/bin/env bash
# Every UND symbol of the module must be EXPORT_SYMBOL'ed by the device kernel,
# otherwise insmod fails with "Unknown symbol" - and testing that costs a reboot
# (one escalation per boot, docs/01 §7.5).  Check it offline instead.
#
#   ./check-exports.sh <ko> [kallsyms.txt]
#
# The symbol list can be either a /proc/kallsyms dump or a reconstructed
# Module.symvers.  On newer arm64 kernels the ksymtab entries are PREL32
# section names (___ksymtab+foo) and do not appear as __ksymtab_foo symbols
# in kallsyms, so the vmlinux-derived Module.symvers is the reliable source.
set -uo pipefail

KO=${1:?usage: check-exports.sh <ko> [kallsyms.txt]}
HERE=$(cd "$(dirname "$0")" && pwd)
KALLSYMS=${2:-$HERE/../../refs/kernel/kallsyms.txt}

[ -f "$KO" ] || { echo "no such ko: $KO" >&2; exit 1; }
[ -f "$KALLSYMS" ] || { echo "no such kallsyms dump: $KALLSYMS" >&2; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

readelf -sW "$KO" | awk '$7 == "UND" && $8 != "" { print $8 }' | sort -u > "$tmp/und"
awk '$1 ~ /^0x/ && NF >= 4 { print $2; next }
     $3 ~ /^__ksymtab_/ { n = $3; sub(/^__ksymtab_/, "", n); print n }' "$KALLSYMS" | sort -u > "$tmp/exp"

echo "undefined symbols: $(wc -l < "$tmp/und")   device exports: $(wc -l < "$tmp/exp")"

# Empty result means every import resolves.  Anything listed here will fail
# insmod: add a shim/pointer in compat/shims419.c (see the file header).
missing=$(comm -23 "$tmp/und" "$tmp/exp")
if [ -n "$missing" ]; then
	echo "!! not exported by the device kernel:" >&2
	echo "$missing" | sed 's/^/   /' >&2
	exit 1
fi
echo "ok: all imports resolve against the device export table"
