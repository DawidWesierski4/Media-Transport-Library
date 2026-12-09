#!/bin/bash
# Run ffmpeg/ffprobe from the linuxserver image on ${MEDIA:-$PWD/media} (mounted at /m).
tool=${FF_TOOL:-ffmpeg}
exec docker run --rm -i --user "$(id -u):$(id -g)" -e http_proxy -e https_proxy -e no_proxy \
	-v "${MEDIA:-$PWD/media}":/m -w /m --entrypoint "$tool" linuxserver/ffmpeg -hide_banner "$@"
