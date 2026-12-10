#!/bin/bash
# tx_e830.sh start|stop|status : the demo sender on the dev host E830 (two VFs with port VLAN 151)
# to mtl-dev-9 VM 192. 15 x 2160p29.97 from the 8 NASA clips (loop in RAM), multicast 239.151.4.1-15.
# Logs: logs/tx-{out,err}.log, the command in logs/tx-cmd.txt.
set -u
D=/home/labrat/mtl/work/e830-demo
FF=$D/install/ffmpeg/bin/ffmpeg
MEDIA=/home/labrat/mtl/work/win-demo/media/clips
N=${STREAMS:-15}
LCORES=${LCORES:-40-43}
PORTS=(0000:15:01.0 0000:15:01.1)
SIPS=(192.168.151.51 192.168.151.52)
mkdir -p $D/logs
PIDF=$D/logs/tx.pid

start() {
	[ -f $PIDF ] && sudo -n kill -0 "$(cat $PIDF)" 2>/dev/null && {
		echo "already running: $(cat $PIDF)"
		return
	}
	mapfile -t CLIPS < <(python3 -c "import json; [print(c['file']) for c in json.load(open('$MEDIA/manifest.json'))]")
	local a=(-hide_banner -nostats -loglevel info) fc=() k i
	for k in "${!CLIPS[@]}"; do a+=(-f rawvideo -pix_fmt yuv422p10le -video_size 3840x2160 -framerate 30000/1001 -i "$MEDIA/${CLIPS[$k]}"); done
	local nc=${#CLIPS[@]}
	for ((k = 0; k < nc; k++)); do
		local labels="" cnt=0
		for ((i = k; i < N; i += nc)); do
			labels+="[s$i]"
			cnt=$((cnt + 1))
		done
		[ $cnt -gt 0 ] && fc+=("[$k:v]loop=loop=-1:size=120:start=0,split=$cnt$labels")
	done
	a+=(-filter_complex "$(
		IFS=';'
		echo "${fc[*]}"
	)")
	local dev=(-p_port ${PORTS[0]} -p_sip ${SIPS[0]} -p2_port ${PORTS[1]} -p2_sip ${SIPS[1]} -lcores $LCORES
		-ptp_enable 1 -sch_session_quota 60 -dedicated_sys_lcore 1 -rxtx_simd_512 1 -stat_period 2 -video_migrate 0)
	for ((i = 0; i < N; i++)); do
		a+=(-map "[s$i]" -c:v wrapped_avframe "${dev[@]}" -p_tx_port ${PORTS[$((i % 2))]} -p_tx_ip 239.151.4.$((i + 1))
			-udp_port $((20000 + i)) -payload_type 112 -f mtl_st20p "st20p_$i")
	done
	echo "$FF ${a[*]}" >$D/logs/tx-cmd.txt
	# stdin stays open (a FIFO) so a stop can send 'q'; SIGINT is the fallback.
	rm -f $D/logs/tx.stdin
	mkfifo $D/logs/tx.stdin
	sudo -n bash -c "exec 3<>$D/logs/tx.stdin; setsid $FF ${a[*]@Q} <&3 >$D/logs/tx-out.log 2>$D/logs/tx-err.log & echo \$! > $PIDF"
	sleep 1
	echo "started $(cat $PIDF)"
}

stop() {
	[ -f $PIDF ] || {
		echo "not running"
		return
	}
	local p
	p=$(cat $PIDF)
	sudo -n kill -INT "$p" 2>/dev/null
	for _ in $(seq 1 20); do
		sudo -n kill -0 "$p" 2>/dev/null || break
		sleep 1
	done
	if sudo -n kill -0 "$p" 2>/dev/null; then
		sudo -n kill -INT "$p"
		sleep 5
	fi
	if sudo -n kill -0 "$p" 2>/dev/null; then
		sudo -n kill -KILL "$p"
		echo "killed $p"
	else echo "stopped $p"; fi
	rm -f $PIDF
}

case ${1:-status} in
start) start ;;
stop) stop ;;
status)
	[ -f $PIDF ] && sudo -n kill -0 "$(cat $PIDF)" 2>/dev/null && echo "running $(cat $PIDF)" || echo "not running"
	grep -a -E 'DEV\(0\): Avr|DEV\(1\): Avr|PTP\(0\): delta|SCH\([0-9]+:' $D/logs/tx-err.log $D/logs/tx-out.log 2>/dev/null | tail -n 5
	;;
esac
