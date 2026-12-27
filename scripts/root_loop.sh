#!/system/bin/sh
# root_loop.sh -> rootsockd (C daemon, socket-only)
#   * TCP 127.0.0.1:39001: client rootc sends a command, gets combined output + 4-byte rc
# Run with -f so the GhostLock root child stays alive as the daemon.
exec /data/local/tmp/rootsockd -f
