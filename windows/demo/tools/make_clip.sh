#!/bin/bash
# make_clip.sh SHORT START_S MODE(pingpong|xfade)
# Writes clips/SHORT.yuv (120 frames 3840x2160 yuv422p10le 30000/1001), clips/SHORT.jpg, clips/SHORT.mp4
set -euo pipefail
s=$1
st=$2
mode=$3
pre="fps=30000/1001,scale=3840:2160:force_original_aspect_ratio=increase:flags=lanczos,crop=3840:2160,setsar=1,format=yuv422p10le"
if [ "$mode" = pingpong ]; then
	# 61 forward frames (0..60), then 59..1 reversed: 120 frames, no repeated frame at either turn
	core="[0:v]$pre,trim=end_frame=61,setpts=PTS-STARTPTS,split[a][b];[b]reverse,trim=start_frame=1:end_frame=60,setpts=PTS-STARTPTS[r];[a][r]concat=n=2:v=1:a=0[out]"
	dur=2.2
else
	# S = 135 frames; A = S[15..135), B = S[0..15); last 15 frames of A fade into B; A[0] follows B on loop
	core="[0:v]$pre,trim=end_frame=135,setpts=PTS-STARTPTS,split[s1][s2];[s1]trim=start_frame=15:end_frame=135,setpts=PTS-STARTPTS[A];[s2]trim=end_frame=15,setpts=PTS-STARTPTS[B];[A][B]xfade=transition=fade:duration=0.5005:offset=3.5035,fps=30000/1001[out]"
	dur=4.8
fi
fg="$core;[out]trim=end_frame=120,format=yuv422p10le,split=3[o1][o2][o3];[o2]scale=960:540:flags=bicubic,format=yuv420p[p];[o3]select='eq(n\,30)',scale=640:360:flags=lanczos,format=yuvj420p[j]"
/home/labrat/mtl/work/win-demo/scripts/ff.sh -y -v error -stats -ss "$st" -t "$dur" -i "src/$s.webm" -filter_complex "$fg" \
	-map '[o1]' -fps_mode passthrough -frames:v 120 -f rawvideo "clips/$s.yuv" \
	-map '[p]' -fps_mode passthrough -frames:v 120 -c:v libx264 -preset medium -crf 23 -movflags +faststart "clips/$s.mp4" \
	-map '[j]' -frames:v 1 -update 1 "clips/$s.jpg"
ls -l "clips/$s.yuv"
