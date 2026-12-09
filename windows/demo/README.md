# MTL on Windows: live demo

Demo code, not part of the MTL product. It uses the product as a user gets it:
the setup.exe of MTL with the task `ffmpeg` (FFmpeg with the MTL devices).

One Windows host sends 15 looped UHD clips (ST 2110-20, 3840x2160 29.97,
YCbCr 4:2:2 10-bit, multicast, PTP) with one FFmpeg process. A second Windows
host receives all 15 in one FFmpeg process. Each side uses one MTL scheduler
core. The receiver shows a dashboard in Edge: the video wall, TX and RX Gb/s,
the PTP offset and grandmaster, the latency, the round time of the scheduler
core, the DSA (DMA) copies, and the wire compliance results.

## Parts

| File | What it does |
| --- | --- |
| `demo.ps1` | Web server on port 8080 (`-Role tx` or `-Role rx`). Starts and stops FFmpeg, reads the MTL stat dump, gives `/api/state`. The RX page also shows and controls the TX host. |
| `demo.json` | Hosts, ports (BDF and IP), lcores, streams, MTL device options. `ffmpeg` empty: the FFmpeg of the MTL installer. |
| `web/` | The dashboard. No external file. |
| `launcher/` | The desktop app "MTL Live Demo": `build_launcher.ps1` draws the icon (`make_icon.ps1`), compiles `MtlLiveDemo.cs` with the csc of .NET Framework 4, and puts the shortcut on the desktop. The app starts the RX server and the streams when needed, then opens the dashboard in its own Edge window. |
| `install_demo.ps1` | Copies the demo to `C:\mtl\demo\app`, opens TCP 8080, makes the desktop shortcut "MTL demo". |
| `launch_demo.ps1` | Starts `demo.ps1` detached (WMI), for a start over SSH. |
| `media/manifest.json` | The clips: NASA public domain videos from Wikimedia Commons, 120 frames each. |
| `tools/make_clip.sh` | Makes a clip (4 s ping-pong loop, raw yuv422p10le) from a source video, with Docker FFmpeg. |
| `tools/compliance_loop.py` | On the capture host: each 5 min, one stream: netsniff-ng capture, RTP check, EBU LIST, POST to the dashboard. |
| `tools/tunnel.sh` | SSH tunnel to the dashboard (the lab network lets only TCP 22 in). |

## Run it

1. On both hosts: install the MTL setup.exe with the tasks `host`, `drivers`
   and `ffmpeg`, and restart.
2. Copy the clips (`media/*.yuv`) to `C:\mtl\demo\media` of the TX host.
3. Edit `demo.json`: the ports, the IP addresses and `tx.host`.
4. On both hosts: `install_demo.ps1 -Role tx` or `install_demo.ps1 -Role rx`.
5. Start "MTL demo" on the TX host, then on the RX host. The RX host opens
   the dashboard and starts both sides.

## How FFmpeg is used

TX: one `loop` filter for each clip keeps its 120 frames in memory, `split`
gives each stream its copy, and `-c:v wrapped_avframe` gives the frames to
`mtl_st20p` with no file read and no allocation per frame.

RX: 15 `mtl_st20p` inputs with `-zero_copy 1` (the packet holds the MTL
frame) and `-ts_mode epoch` with `-copyts` (the pts is the PTP epoch index, so
FFmpeg keeps the inputs in step). Each input gives a 480x270 JPEG tile.

MTL device options: `-sch_session_quota 60` (all sessions on one scheduler),
`-video_migrate 0`, `-dedicated_sys_lcore 1`, `-rxtx_simd_512 1`,
`-ptp_enable 1`, `-latency_stat 1`, `-stat_period 2`, and on RX
`-dma_dev <DSA BDF>`.
