#!/bin/bash
# loopctl.sh start|stop|status : the compliance loop on the dev host (pid file logs/compliance.pid).
D=/home/labrat/mtl/work/win-demo
P=$D/logs/compliance.pid
stop() {
	[ -f $P ] && kill "$(cat $P)" 2>/dev/null
	rm -f $P
}
case ${1:-status} in
start)
	stop
	setsid /usr/bin/python3 "$(dirname "$0")/compliance_loop.py" --rx localhost --interval "${INTERVAL:-300}" --seconds 1 >>$D/logs/compliance.log 2>&1 </dev/null &
	echo $! >$P
	echo "started $(cat $P)"
	;;
stop)
	stop
	echo stopped
	;;
status) [ -f $P ] && kill -0 "$(cat $P)" 2>/dev/null && echo "running $(cat $P)" || echo "not running" ;;
esac
