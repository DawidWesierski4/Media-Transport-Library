# demo.ps1 - MTL on Windows live demo (ST 2110-20 4K over FFmpeg + MTL).
#
#   demo.ps1 -Role rx [-AutoStart] [-Browser]   receiver: the dashboard, the RX FFmpeg
#   demo.ps1 -Role tx [-AutoStart]              sender: the TX FFmpeg, its stats on /api/state
#
# One web server per machine (port 8080). The RX dashboard shows its own stats
# and the stats of the TX peer (demo.json: tx.host), and starts/stops both.
# A capture host can POST a compliance result to /api/compliance.
# Run elevated (MTL needs it). Demo code: not part of the MTL product.
param(
    [ValidateSet('rx', 'tx')][string]$Role = 'rx',
    [string]$Config = (Join-Path $PSScriptRoot 'demo.json'),
    [int]$Port = 8080,
    [switch]$AutoStart,
    [switch]$Browser
)
$ErrorActionPreference = 'Stop'
$cfg = Get-Content $Config -Raw | ConvertFrom-Json
$Web = Join-Path $PSScriptRoot 'web'
$Run = Join-Path $cfg.workdir 'run'
New-Item -ItemType Directory -Force -Path $Run | Out-Null
$HistN = 300
$TilePort0 = 9100
$Recoveries = 0
$BadSince = $null
$WatchAt = [datetime]::MinValue

function Find-Ffmpeg {
    foreach ($p in @($cfg.ffmpeg, "$env:ProgramFiles\MTL\bin\ffmpeg.exe", 'C:\mtl\demo\ffbuild\install\bin\ffmpeg.exe')) {
        if ($p -and (Test-Path $p)) { return $p }
    }
    $c = Get-Command ffmpeg.exe -ErrorAction SilentlyContinue
    if ($c) { return $c.Source }
    throw 'no ffmpeg.exe with the MTL devices'
}
$Ffmpeg = Find-Ffmpeg

Add-Type -TypeDefinition @"
using System; using System.Diagnostics; using System.IO;
public static class MtlTileSink {
    // Each RX stream sends its JPEG tiles (image2pipe) over TCP to 127.0.0.1:port0+i.
    // The sink keeps the newest complete JPEG of each stream in memory: no file, no disk.
    static readonly System.Collections.Concurrent.ConcurrentDictionary<int, byte[]> latest = new System.Collections.Concurrent.ConcurrentDictionary<int, byte[]>();
    static readonly System.Collections.Generic.List<System.Net.Sockets.TcpListener> listeners = new System.Collections.Generic.List<System.Net.Sockets.TcpListener>();
    public static long Frames;
    public static void Start(int port0, int n) {
        lock (listeners) {
            if (listeners.Count >= n) return;
            for (int i = listeners.Count; i < n; i++) {
                var l = new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback, port0 + i);
                l.Start(); listeners.Add(l);
                int idx = i;
                var t = new System.Threading.Thread(() => Serve(l, idx)); t.IsBackground = true; t.Start();
            }
        }
    }
    static void Serve(System.Net.Sockets.TcpListener l, int idx) {
        while (true) {
            try {
                using (var c = l.AcceptTcpClient()) using (var st = c.GetStream()) {
                    var buf = new byte[4 << 20]; int len = 0; var chunk = new byte[1 << 16]; int n;
                    while ((n = st.Read(chunk, 0, chunk.Length)) > 0) {
                        if (len + n > buf.Length) len = 0;
                        Buffer.BlockCopy(chunk, 0, buf, len, n); len += n;
                        int start = 0;
                        for (int k = 1; k < len; k++) {
                            if (buf[k - 1] == 0xFF && buf[k] == 0xD9) {
                                int soi = start; while (soi + 1 < k && !(buf[soi] == 0xFF && buf[soi + 1] == 0xD8)) soi++;
                                if (soi + 1 < k) { var img = new byte[k + 1 - soi]; Buffer.BlockCopy(buf, soi, img, 0, img.Length); latest[idx] = img; System.Threading.Interlocked.Increment(ref Frames); }
                                start = k + 1;
                            }
                        }
                        if (start > 0) { Buffer.BlockCopy(buf, start, buf, 0, len - start); len -= start; }
                    }
                }
            } catch { System.Threading.Thread.Sleep(200); }
        }
    }
    public static byte[] Get(int i) { byte[] b; return latest.TryGetValue(i, out b) ? b : null; }
}
public static class MtlConsoleBreak {
    // Send Ctrl+C to a console process with no window: attach to its console, send the event
    // to the console group, detach. FFmpeg handles it as SIGINT and closes its inputs and outputs.
    [System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)] static extern bool AttachConsole(uint pid);
    [System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)] static extern bool FreeConsole();
    [System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)] static extern bool GenerateConsoleCtrlEvent(uint ev, uint group);
    [System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)] static extern bool SetConsoleCtrlHandler(IntPtr h, bool add);
    public static bool CtrlC(int pid) {
        FreeConsole();
        if (!AttachConsole((uint)pid)) return false;
        SetConsoleCtrlHandler(IntPtr.Zero, true);   // this process ignores the event
        bool ok = GenerateConsoleCtrlEvent(0, 0);
        System.Threading.Thread.Sleep(200);
        FreeConsole();
        SetConsoleCtrlHandler(IntPtr.Zero, false);
        return ok;
    }
}
public static class MtlDemoPump {
    static void Pump(Stream src, string path) {
        var dst = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.ReadWrite, 1);
        src.CopyToAsync(dst, 65536).ContinueWith(t => dst.Dispose());
    }
    public static Process Start(string exe, string args, string outPath, string errPath, string cwd, string path) {
        var psi = new ProcessStartInfo(exe, args);
        psi.UseShellExecute = false; psi.CreateNoWindow = true; psi.WorkingDirectory = cwd;
        psi.RedirectStandardInput = true; psi.RedirectStandardOutput = true; psi.RedirectStandardError = true;
        psi.EnvironmentVariables["PATH"] = path;
        var p = Process.Start(psi);
        Pump(p.StandardOutput.BaseStream, outPath);
        Pump(p.StandardError.BaseStream, errPath);
        return p;
    }
}
"@

# ---------------------------------------------------------------- state
function New-State {
    @{
        role = $Role; host = $env:COMPUTERNAME; running = $false; started = $null; pid = 0
        phase = 'stopped'; message = ''
        rate_gbps = 0.0; ports = @{}; sch = @(); ptp = @{ locked = $false; delta_avg = $null; delta_min = $null; delta_max = $null; mode = ''; gm = ''; time = ''; domain = '' }
        sessions = @{}; latency = @{}; incomplete = 0; errors = @(); dma = @{}; dma_dev = ''
        hist = @{ t = New-Object System.Collections.ArrayList; rate = New-Object System.Collections.ArrayList; ptp = New-Object System.Collections.ArrayList; lat = New-Object System.Collections.ArrayList; loop = New-Object System.Collections.ArrayList; drops = New-Object System.Collections.ArrayList; inc = New-Object System.Collections.ArrayList; late = New-Object System.Collections.ArrayList; ptpmax = New-Object System.Collections.ArrayList }
        streams = @(); last_dump = $null; recoveries = 0; stall_tools = @()
    }
}
$S = New-State
$Proc = $null
$LogPos = @{}
$Pending = @{ ports = @{}; sch = @(); sessions = @{}; hwdrop = 0; inc = 0; late = 0 }
$Compliance = @{ results = New-Object System.Collections.ArrayList }
$Peer = $null
$PeerAt = [datetime]::MinValue
$ParseAt = [datetime]::MinValue
$GmNext = $false

function Push-Hist($key, $v) {
    $a = $S.hist[$key]; [void]$a.Add($v); while ($a.Count -gt $HistN) { $a.RemoveAt(0) }
}

# ---------------------------------------------------------------- streams
function Get-Clips {
    $m = Join-Path $cfg.media 'manifest.json'
    if (Test-Path $m) { return @(Get-Content $m -Raw | ConvertFrom-Json) }
    return @(Get-ChildItem $cfg.media -Filter *.yuv | ForEach-Object { [pscustomobject]@{ name = $_.BaseName; title = $_.BaseName; file = $_.Name } })
}
function Get-Streams {
    $clips = Get-Clips
    $n = [int]$cfg.streams
    $ports = @(if ($Role -eq 'tx') { $cfg.tx.ports } else { $cfg.rx.ports })
    $out = @()
    for ($i = 0; $i -lt $n; $i++) {
        $c = if ($clips.Count) { $clips[$i % $clips.Count] } else { $null }
        # Unicast (VF to VF inside the NIC) for all streams but the ones in multicast_streams:
        # a multicast stream also goes out on the uplink, so it costs the E810 twice.
        $pi = $i % $ports.Count
        $mc = (-not $cfg.unicast) -or (@($cfg.multicast_streams) -contains $i)
        $dst = if ($mc) { "$($cfg.group_base)$($i + 1)" } elseif ($Role -eq 'tx') { @($cfg.rx.ports)[$pi].ip } else { @($cfg.tx.ports)[$pi].ip }
        $out += [pscustomobject]@{
            idx = $i; group = $dst; udp = [int]$cfg.udp_base + $i; multicast = $mc
            port = $ports[$pi].bdf
            clip = if ($c) { $c.name } else { '' }; title = if ($c) { $c.title } else { "Stream $($i + 1)" }
            file = if ($c) { Join-Path $cfg.media $c.file } else { '' }
        }
    }
    return $out
}

function Get-DevArgs([object]$side) {
    $a = @()
    # TX loads extra ports as p2_port..; RX has no p2_port: the 2nd port is r_port
    # (no r_rx_ip, so it is not a redundant path) and p_rx_port selects the VF.
    if ($Role -eq 'tx') { $names = @('p_port', 'p2_port', 'p3_port', 'p4_port'); $sips = @('p_sip', 'p2_sip', 'p3_sip', 'p4_sip') }
    else { $names = @('p_port', 'r_port'); $sips = @('p_sip', 'r_sip') }
    $sp = @($side.ports)
    for ($i = 0; $i -lt $sp.Count; $i++) { $a += @("-$($names[$i])", $sp[$i].bdf, "-$($sips[$i])", $sp[$i].ip) }
    $a += @('-lcores', $side.lcores)
    $skip = @($side.skip_options)
    foreach ($p in $cfg.dev_options.PSObject.Properties) { if ($skip -notcontains $p.Name) { $a += @("-$($p.Name)", [string]$p.Value) } }
    if ($side.dev_extra) { foreach ($p in $side.dev_extra.PSObject.Properties) { if ([string]$p.Value) { $a += @("-$($p.Name)", [string]$p.Value) } } }
    return $a
}

function Get-FfmpegArgs {
    $streams = Get-Streams
    $S.streams = $streams
    $v = "$($cfg.width)x$($cfg.height)"
    $a = @('-hide_banner', '-nostats', '-loglevel', 'info')
    if ($Role -eq 'tx') {
        $dev = Get-DevArgs $cfg.tx
        # One input and one loop filter per clip: its frames stay in RAM, so after the first
        # pass there is no file read and no allocation per frame. split feeds each stream of the clip.
        $files = @($streams | ForEach-Object { $_.file } | Select-Object -Unique)
        foreach ($f in $files) { $a += @('-f', 'rawvideo', '-pix_fmt', 'yuv422p10le', '-video_size', $v, '-framerate', $cfg.fps, '-i', $f) }
        $fc = @()
        for ($k = 0; $k -lt $files.Count; $k++) {
            $mine = @($streams | Where-Object { $_.file -eq $files[$k] })
            $labels = ($mine | ForEach-Object { "[s$($_.idx)]" }) -join ''
            $fc += "[$($k):v]loop=loop=-1:size=$($cfg.loop_frames):start=0,split=$($mine.Count)$labels"
        }
        $a += @('-filter_complex', ($fc -join ';'))
        foreach ($s in $streams) {
            $a += @('-map', "[s$($s.idx)]", '-c:v', 'wrapped_avframe') + $dev + @('-p_tx_port', $s.port, '-p_tx_ip', $s.group, '-udp_port', $s.udp, '-payload_type', '112', '-f', 'mtl_st20p', "st20p_$($s.idx)")
        }
    } else {
        $dev = Get-DevArgs $cfg.rx
        foreach ($s in $streams) {
            $a += $dev + @('-p_rx_port', $s.port, '-p_rx_ip', $s.group, '-udp_port', $s.udp, '-payload_type', '112',
                '-video_size', $v, '-fps', $cfg.fps, '-pix_fmt', 'yuv422p10le', '-latency_stat', '1') + $cfg.rx_options + @('-f', 'mtl_st20p', '-i', "st20p_$($s.idx)")
        }
        # Full-rate tiles: with fps=2 the dts of each image output moves in 0.5 s steps, and
        # FFmpeg holds an input that runs more than 100 ms ahead of the trailing output.
        $rate = if ([int]$cfg.tile_fps -gt 0) { "fps=$($cfg.tile_fps)," } else { '' }
        $fc = ($streams | ForEach-Object { "[$($_.idx):v]$($rate)scale=$($cfg.tile_w):$($cfg.tile_h):flags=fast_bilinear,format=yuvj420p[t$($_.idx)]" }) -join ';'
        $a += @('-copyts', '-filter_complex', $fc)
        # Tiles go over local TCP into MtlTileSink (RAM), not to the disk.
        [MtlTileSink]::Start($TilePort0, $streams.Count)
        foreach ($s in $streams) { $a += @('-map', "[t$($s.idx)]", '-c:v', 'mjpeg', '-q:v', '6', '-f', 'image2pipe', "tcp://127.0.0.1:$($TilePort0 + $s.idx)") }
    }
    return $a
}

function Quote([string]$x) { if ($x -match '[\s";&|<>^]') { return '"' + ($x -replace '"', '\"') + '"' } return $x }

# ---------------------------------------------------------------- process
function Start-Pipeline {
    if ($script:Proc -and -not $script:Proc.HasExited) { return 'already running' }
    $ffa = (Get-FfmpegArgs | ForEach-Object { Quote ([string]$_) }) -join ' '
    $out = Join-Path $Run "$Role-out.log"; $err = Join-Path $Run "$Role-err.log"
    Remove-Item -Force -ErrorAction SilentlyContinue $out, $err, (Join-Path $Run 'tile_*.jpg')
    "`"$Ffmpeg`" $ffa" | Out-File -Encoding ascii (Join-Path $Run "$Role-cmd.txt")
    # No cmd.exe: its 8191-character line limit is too short for 15 inputs.
    $dllPath = @((Split-Path $Ffmpeg)) + @($cfg.dll_dirs | Where-Object { $_ }) + @($env:PATH)
    $script:Proc = [MtlDemoPump]::Start($Ffmpeg, $ffa, $out, $err, $Run, ($dllPath -join ';'))
    $script:LogPos = @{}
    $script:S = New-State
    $script:S.streams = Get-Streams
    $script:S.running = $true; $script:S.started = (Get-Date).ToString('o'); $script:S.pid = $script:Proc.Id; $script:S.phase = 'starting'
    return "started pid $($script:Proc.Id)"
}

function Stop-Pipeline {
    if (-not $script:Proc) { return 'not running' }
    if (-not $script:Proc.HasExited) {
        # A clean stop matters: a killed MTL process leaves its VFs active, and the next start
        # resets them. Ctrl+C up to 3 times (FFmpeg exits by itself after the 3rd), then kill.
        $clean = $false
        for ($i = 0; $i -lt 3 -and -not $clean; $i++) {
            [void][MtlConsoleBreak]::CtrlC($script:Proc.Id)
            $clean = $script:Proc.WaitForExit(12000)
        }
        if (-not $clean) { try { $script:Proc.Kill() } catch {}; [void]$script:Proc.WaitForExit(10000); $script:S.message = 'stop: FFmpeg killed' }
        else { $script:S.message = 'stop: clean' }
    }
    # A hung FFmpeg holds the VFs: no FFmpeg of the demo may stay.
    Get-Process ffmpeg -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $Ffmpeg } | Stop-Process -Force -ErrorAction SilentlyContinue
    if ($false) {
    }
    $script:S.running = $false; $script:S.phase = 'stopped'
    return 'stopped'
}

# ---------------------------------------------------------------- log parse
$reDev = [regex]'DEV\((\d+)\): Avr rate, tx: ([\d.]+) Mb/s, rx: ([\d.]+) Mb/s'
$reSch = [regex]'SCH\((\d+):([^)]+)\): tasklets (\d+), lcore (\d+)\(t_pid: \d+\), avg loop (\d+) ns'
$rePtpD = [regex]'PTP\(0\): delta avg (-?\d+), min (-?\d+), max (-?\d+), cnt (\d+)'
$rePtpT = [regex]'PTP\(0\): time (\d+), (.+)$'
$rePtpM = [regex]'PTP\(0\): mode (\w+), sync cnt (\d+)'
$reGm = [regex]'clk_id: ([0-9a-f:]+)'
$reMaster = [regex]'master initialized, mode (\w+) utc_offset (-?\d+) domain_number (\d+)'
$reSess = [regex]'(TX|RX)_VIDEO_SESSION\((\d+),(\d+):[^)]*\): fps ([\d.]+) frames (\d+)'
$reThr = [regex]'(TX|RX)_VIDEO_SESSION\((\d+),(\d+)\): throughput ([\d.]+) Mb/s.*cpu busy ([\d.]+)'
$reInc = [regex]'RX_VIDEO_SESSION\((\d+),(\d+)\): incomplete frames (\d+)'
$reLat = [regex]'mtl_st20p_rx\((\d+)\), latency frames (\d+) first_pkt avg (-?\d+) min (-?\d+) max (-?\d+) us, app avg (-?\d+) min (-?\d+) max (-?\d+) us'
$reDma = [regex]'DMA\((\d+)\), s (\d+) c (\d+) e (\d+)'
$reHwDrop = [regex]'DEV\((\d+)\): Status: rx_hw_dropped_packets (\d+)'
$reLate = [regex]'frames may break VRX|frames fall behind|epoch drop'
$reDmaDev = [regex]'dma dev id (\d+) name (\S+)'
$reErr = [regex]'(?i)(error|failed|fail |segfault|Conversion failed)'

function Read-NewLines([string]$path) {
    if (-not (Test-Path $path)) { return @() }
    $fs = [IO.File]::Open($path, 'Open', 'Read', 'ReadWrite')
    try {
        $pos = if ($script:LogPos.ContainsKey($path)) { $script:LogPos[$path] } else { 0 }
        if ($fs.Length -lt $pos) { $pos = 0 }
        if ($fs.Length - $pos -gt 8MB) { $pos = $fs.Length - 8MB }
        $fs.Seek($pos, 'Begin') | Out-Null
        $buf = New-Object byte[] ($fs.Length - $pos)
        $n = $fs.Read($buf, 0, $buf.Length)
        $txt = [Text.Encoding]::ASCII.GetString($buf, 0, $n)
        $last = $txt.LastIndexOf("`n")
        if ($last -lt 0) { return @() }
        $script:LogPos[$path] = $pos + $last + 1
        return $txt.Substring(0, $last).Split("`n")
    } finally { $fs.Close() }
}

function Commit-Dump {
    $P = $script:Pending
    $sum = 0.0
    foreach ($k in $P.ports.Keys) { $sum += if ($Role -eq 'tx') { $P.ports[$k].tx } else { $P.ports[$k].rx } }
    $S.ports = $P.ports; $S.rate_gbps = [math]::Round($sum / 1000, 3)
    if ($P.sch.Count) { $S.sch = $P.sch }
    foreach ($k in $P.sessions.Keys) { $S.sessions[$k] = $P.sessions[$k] }
    $S.last_dump = (Get-Date).ToString('o')
    $loop = 0
    foreach ($x in @($S.sch)) { if ($x.loop -gt $loop) { $loop = $x.loop } }
    $latAvg = $null; $ls = 0.0; $ln = 0
    foreach ($x in @($S.latency.Values)) { if ($x.frames -gt 0) { $ls += $x.first_avg; $ln++ } }
    if ($ln) { $latAvg = [math]::Round($ls / $ln, 1) }
    Push-Hist 't' ([DateTimeOffset]::Now.ToUnixTimeMilliseconds())
    Push-Hist 'rate' $S.rate_gbps
    Push-Hist 'ptp' $S.ptp.delta_avg
    Push-Hist 'lat' $latAvg
    Push-Hist 'loop' $loop
    Push-Hist 'drops' $P.hwdrop; Push-Hist 'inc' $P.inc; Push-Hist 'late' $P.late
    Push-Hist 'ptpmax' $(if ($S.ptp.delta_min -ne $null) { [math]::Max([math]::Abs($S.ptp.delta_min), [math]::Abs($S.ptp.delta_max)) } else { $null })
    if ($S.rate_gbps -gt 0.5) { $S.phase = 'streaming' }
    $script:Pending = @{ ports = @{}; sch = @(); sessions = @{}; hwdrop = 0; inc = 0; late = 0 }
}

function Parse-Logs {
    foreach ($f in @((Join-Path $Run "$Role-out.log"), (Join-Path $Run "$Role-err.log"))) {
        foreach ($line in (Read-NewLines $f)) {
            if ($line.Contains('M T    D E V   S T A T E')) { $script:Pending = @{ ports = @{}; sch = @(); sessions = @{}; hwdrop = 0; inc = 0; late = 0 }; continue }
            if ($line.Contains('E N D    S T A T E')) { Commit-Dump; continue }
            $m = $reDev.Match($line); if ($m.Success) { $script:Pending.ports[$m.Groups[1].Value] = @{ tx = [double]$m.Groups[2].Value; rx = [double]$m.Groups[3].Value }; continue }
            $m = $reSch.Match($line); if ($m.Success) { $script:Pending.sch += @{ idx = [int]$m.Groups[1].Value; name = $m.Groups[2].Value; tasklets = [int]$m.Groups[3].Value; lcore = [int]$m.Groups[4].Value; loop = [int]$m.Groups[5].Value }; continue }
            $m = $rePtpD.Match($line); if ($m.Success) {
                $avg = [double]$m.Groups[1].Value; $mn = [double]$m.Groups[2].Value; $mx = [double]$m.Groups[3].Value
                $S.ptp.delta_avg = $avg; $S.ptp.delta_min = $mn; $S.ptp.delta_max = $mx
                $S.ptp.locked = ([math]::Abs($mn) -lt 100000 -and [math]::Abs($mx) -lt 100000); continue
            }
            $m = $rePtpT.Match($line); if ($m.Success) { $S.ptp.time = $m.Groups[2].Value.Trim(); $S.ptp.time_ns = [double]$m.Groups[1].Value; $S.ptp.time_at = [DateTimeOffset]::Now.ToUnixTimeMilliseconds(); continue }
            $m = $rePtpM.Match($line); if ($m.Success) { $S.ptp.mode = $m.Groups[1].Value; continue }
            $m = $reMaster.Match($line); if ($m.Success) { $S.ptp.domain = $m.Groups[3].Value; $script:GmNext = $true; continue }
            $m = $reGm.Match($line); if ($m.Success) { if ($script:GmNext) { $S.ptp.gm = $m.Groups[1].Value; $script:GmNext = $false }; continue }
            $m = $reSess.Match($line); if ($m.Success) {
                $k = $m.Groups[3].Value
                if (-not $script:Pending.sessions.ContainsKey($k)) { $script:Pending.sessions[$k] = @{} }
                $script:Pending.sessions[$k].fps = [double]$m.Groups[4].Value; $script:Pending.sessions[$k].frames = [int64]$m.Groups[5].Value; continue
            }
            $m = $reThr.Match($line); if ($m.Success) {
                $k = $m.Groups[3].Value
                if (-not $script:Pending.sessions.ContainsKey($k)) { $script:Pending.sessions[$k] = @{} }
                $script:Pending.sessions[$k].mbps = [double]$m.Groups[4].Value; $script:Pending.sessions[$k].busy = [double]$m.Groups[5].Value; continue
            }
            $m = $reDma.Match($line); if ($m.Success) { $S.dma[$m.Groups[1].Value] = @{ submitted = [int64]$m.Groups[2].Value; completed = [int64]$m.Groups[3].Value; errors = [int64]$m.Groups[4].Value }; continue }
            $m = $reDmaDev.Match($line); if ($m.Success) { $S.dma_dev = $m.Groups[2].Value; continue }
            $m = $reInc.Match($line); if ($m.Success) { $S.incomplete += [int64]$m.Groups[3].Value; $script:Pending.inc += [int64]$m.Groups[3].Value; continue }
            $m = $reHwDrop.Match($line); if ($m.Success) { $script:Pending.hwdrop += [int64]$m.Groups[2].Value; continue }
            if ($reLate.IsMatch($line)) { $script:Pending.late++ }
            $m = $reLat.Match($line); if ($m.Success) {
                $S.latency[$m.Groups[1].Value] = @{ frames = [int]$m.Groups[2].Value; first_avg = [double]$m.Groups[3].Value; first_min = [double]$m.Groups[4].Value; first_max = [double]$m.Groups[5].Value; app_avg = [double]$m.Groups[6].Value; app_min = [double]$m.Groups[7].Value; app_max = [double]$m.Groups[8].Value }
                continue
            }
            if ($reErr.IsMatch($line) -and $line -notmatch 'error 0|errors 0|tx time error|rx time error|delta result error') {
                $e = New-Object System.Collections.ArrayList; foreach ($x in @($S.errors)) { [void]$e.Add($x) }
                $t = $line.Trim(); if ($t.Length -gt 220) { $t = $t.Substring(0, 220) }
                [void]$e.Add($t); while ($e.Count -gt 8) { $e.RemoveAt(0) }
                $S.errors = $e.ToArray()
            }
        }
    }
    if ($script:Proc -and $script:Proc.HasExited -and $S.running) {
        $S.running = $false; $S.phase = 'exited'; $S.message = "ffmpeg exit code $($script:Proc.ExitCode)"
    }
}

# ---------------------------------------------------------------- watchdog
# Tools that poll every CPU (Task Manager, Resource Monitor, perfmon) stall the MTL cores.
$StallTools = @('Taskmgr', 'resmon', 'perfmon', 'procexp', 'procexp64', 'ProcessHacker', 'SystemInformer')
function Watch {
    $S.stall_tools = @(Get-Process -Name $StallTools -ErrorAction SilentlyContinue | ForEach-Object { $_.ProcessName } | Select-Object -Unique)
    $S.recoveries = $script:Recoveries
    if ($Role -ne 'rx' -or -not $cfg.watchdog.enabled -or -not $S.running -or -not $S.started) { $script:BadSince = $null; return }
    if (((Get-Date) - [datetime]$S.started).TotalSeconds -lt [int]$cfg.watchdog.grace_s) { return }
    $fps = @($S.sessions.Values | ForEach-Object { $_.fps })
    $min = if ($fps.Count) { ($fps | Measure-Object -Minimum).Minimum } else { 0 }
    $peerSelf = $null; if ($script:Peer) { try { $peerSelf = ($script:Peer | ConvertFrom-Json).self } catch {} }
    $bad = ($min -lt [double]$cfg.watchdog.min_fps) -or ($peerSelf -and -not $peerSelf.running)
    if (-not $bad) { $script:BadSince = $null; return }
    if (-not $script:BadSince) { $script:BadSince = Get-Date; return }
    if (((Get-Date) - $script:BadSince).TotalSeconds -lt [int]$cfg.watchdog.bad_s) { return }
    $script:Recoveries++; $script:BadSince = $null
    $why = "auto-restart $($script:Recoveries): RX min $([math]::Round($min, 1)) fps for $($cfg.watchdog.bad_s) s"
    $null = Invoke-Peer 'POST' '/api/stop' 30000
    Stop-Pipeline | Out-Null
    Start-Sleep -Seconds 3
    Start-Pipeline | Out-Null
    Start-Sleep -Seconds 6
    $null = Invoke-Peer 'POST' '/api/start' 15000
    $S.message = $why; $S.recoveries = $script:Recoveries
}

# ---------------------------------------------------------------- peer / http
function Invoke-Peer([string]$method, [string]$path, [int]$timeoutMs = 1500) {
    if ($Role -ne 'rx' -or -not $cfg.tx.host) { return $null }
    try {
        $req = [Net.HttpWebRequest]::Create("http://$($cfg.tx.host):$Port$path")
        $req.Method = $method; $req.Timeout = $timeoutMs; $req.ReadWriteTimeout = $timeoutMs; $req.Proxy = $null
        if ($method -eq 'POST') { $req.ContentLength = 0 }
        $resp = $req.GetResponse()
        $sr = New-Object IO.StreamReader($resp.GetResponseStream()); $t = $sr.ReadToEnd(); $resp.Close()
        return $t
    } catch { return $null }
}

function Send($ctx, [int]$code, [string]$type, [byte[]]$body) {
    $r = $ctx.Response
    $r.StatusCode = $code; $r.ContentType = $type
    $r.Headers.Add('Cache-Control', 'no-store'); $r.Headers.Add('Access-Control-Allow-Origin', '*')
    $r.ContentLength64 = $body.Length
    $r.OutputStream.Write($body, 0, $body.Length); $r.OutputStream.Close()
}
function SendText($ctx, [int]$code, [string]$type, [string]$t) { Send $ctx $code $type ([Text.Encoding]::UTF8.GetBytes($t)) }

function Get-StateJson {
    $o = @{ self = $S; time = (Get-Date).ToString('o'); ffmpeg = $Ffmpeg; config = @{ streams = $cfg.streams; width = $cfg.width; height = $cfg.height; fps = $cfg.fps } }
    if ($Role -eq 'rx') { $o.peer_json = '@@PEER@@'; $o.compliance = $Compliance.results }
    $j = $o | ConvertTo-Json -Depth 8 -Compress
    if ($Role -eq 'rx') { $p = if ($script:Peer) { $script:Peer } else { 'null' }; $j = $j.Replace('"@@PEER@@"', $p) }
    return $j
}

$Mime = @{ '.html' = 'text/html; charset=utf-8'; '.js' = 'application/javascript'; '.css' = 'text/css'; '.jpg' = 'image/jpeg'; '.png' = 'image/png'; '.svg' = 'image/svg+xml'; '.json' = 'application/json' }

function Handle($ctx) {
    $req = $ctx.Request; $path = $req.Url.AbsolutePath
    if ($path -eq '/api/state') { return SendText $ctx 200 'application/json' (Get-StateJson) }
    if ($path -eq '/api/start' -and $req.HttpMethod -eq 'POST') {
        $m = Start-Pipeline
        if ($Role -eq 'rx') { Start-Sleep -Seconds 6; $null = Invoke-Peer 'POST' '/api/start' 15000 }
        return SendText $ctx 200 'application/json' (@{ result = $m } | ConvertTo-Json -Compress)
    }
    if ($path -eq '/api/stop' -and $req.HttpMethod -eq 'POST') {
        if ($Role -eq 'rx') { $null = Invoke-Peer 'POST' '/api/stop' 30000 }
        $m = Stop-Pipeline
        return SendText $ctx 200 'application/json' (@{ result = $m } | ConvertTo-Json -Compress)
    }
    if ($path -eq '/api/compliance' -and $req.HttpMethod -eq 'POST') {
        $sr = New-Object IO.StreamReader($req.InputStream); $t = $sr.ReadToEnd()
        $o = $t | ConvertFrom-Json
        [void]$Compliance.results.Insert(0, $o); while ($Compliance.results.Count -gt 20) { $Compliance.results.RemoveAt(20) }
        return SendText $ctx 200 'application/json' '{"ok":true}'
    }
    if ($path -match '^/tile/(\d+)\.jpg$') {
        $img = [MtlTileSink]::Get([int]$Matches[1])
        if ($img) { return Send $ctx 200 'image/jpeg' $img }
        return SendText $ctx 404 'text/plain' 'no tile'
    }
    if ($path -match '^/poster/([\w-]+)\.jpg$') {
        $f = Join-Path $cfg.media "$($Matches[1]).jpg"
        if (Test-Path $f) { return Send $ctx 200 'image/jpeg' ([IO.File]::ReadAllBytes($f)) }
        return SendText $ctx 404 'text/plain' 'no poster'
    }
    if ($path -eq '/') { $path = '/index.html' }
    $f = Join-Path $Web ($path.TrimStart('/') -replace '/', '\')
    $full = [IO.Path]::GetFullPath($f)
    if ($full.StartsWith([IO.Path]::GetFullPath($Web)) -and (Test-Path $full -PathType Leaf)) {
        $ext = [IO.Path]::GetExtension($full)
        return Send $ctx 200 ($(if ($Mime[$ext]) { $Mime[$ext] } else { 'application/octet-stream' })) ([IO.File]::ReadAllBytes($full))
    }
    SendText $ctx 404 'text/plain' 'not found'
}

# ---------------------------------------------------------------- main
& netsh.exe advfirewall firewall delete rule name="MTL demo $Port" | Out-Null
& netsh.exe advfirewall firewall add rule name="MTL demo $Port" dir=in action=allow protocol=TCP localport=$Port | Out-Null
$L = New-Object Net.HttpListener
$L.Prefixes.Add("http://+:$Port/")
$L.Start()
"MTL demo $Role on http://localhost:$Port/ (ffmpeg: $Ffmpeg)"
if ($AutoStart) { if ($Role -eq 'rx') { Start-Pipeline | Out-Host; Start-Sleep -Seconds 6; $null = Invoke-Peer 'POST' '/api/start' 15000 } else { Start-Pipeline | Out-Host } }
if ($Browser) {
    $edge = @("${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe", "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
    if ($edge) { Start-Process $edge "--app=http://localhost:$Port/ --start-fullscreen --no-first-run" }
}
try {
    while ($L.IsListening) {
        $t = $L.GetContextAsync()
        while (-not $t.AsyncWaitHandle.WaitOne(200)) {
            if (((Get-Date) - $ParseAt).TotalMilliseconds -gt 500) { $ParseAt = Get-Date; try { Parse-Logs } catch { $S.message = "parse: $_" } }
            if ($Role -eq 'rx' -and ((Get-Date) - $PeerAt).TotalSeconds -gt 2) { $PeerAt = Get-Date; $Peer = Invoke-Peer 'GET' '/api/state' 1200 }
            if (((Get-Date) - $WatchAt).TotalSeconds -gt 5) { $WatchAt = Get-Date; try { Watch } catch { $S.message = "watch: $_" } }
        }
        try { Handle $t.Result } catch { try { SendText $t.Result 500 'text/plain' "$_" } catch {} }
    }
} finally {
    Stop-Pipeline | Out-Null
    $L.Stop()
}
