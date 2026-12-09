#!/bin/bash
# tunnel.sh: keep localhost:8080 (dashboard) and localhost:13389 (RDP) of the dev host -> VM 124.
while true; do
	ssh -N -o BatchMode=yes -o ExitOnForwardFailure=yes -o ServerAliveInterval=15 -o ServerAliveCountMax=3 \
		-L 127.0.0.1:8080:localhost:8080 -L 127.0.0.1:13389:localhost:3389 "mtl-dev-win1@${RX:-10.211.116.148}"
	sleep 5
done
