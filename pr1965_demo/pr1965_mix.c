/* PR #1965 mix demo: video 4K120 (st20, RL pacing), ancillary (st40) and audio (st30) TX
 * on ONE TX scheduler (--quota), as one of several processes that run at the same time.
 *
 *   --video N    st20 2160p119.88 4:2:2 10 bit, frame level, static frames
 *   --anc M      st40, --anc-fps 119.88 (or 59.94), one ANC packet (16 UDW) a frame
 *   --audio K    st30 PCM24, 2 channels, 48 kHz, 1 ms packets, 10 ms frames
 *
 * The RX VF takes the video packets with RTP-level sessions that nobody reads (so they do
 * not go to the CNI queue); the CNI runs on its own thread. After READY the process waits
 * for --go FILE, so that all processes measure in the same seconds. One CSV row a second.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <getopt.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "st20_api.h"
#include "st30_api.h"
#include "st40_api.h"

#define FB_CNT 3
#define MAXV 16
#define MAXA 512

static const char* g_label = "?";
static int g_nv = 0, g_na = 0, g_nau = 0, g_quota = 0;
static double g_anc_fps = 119.88;

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

/* one round-robin frame ring for each session of each kind */
struct ring {
  atomic_int busy[FB_CNT];
  uint16_t next;
  _Atomic uint64_t done;
};
static int ring_next(struct ring* r, uint16_t* idx) {
  for (int k = 0; k < FB_CNT; k++) {
    uint16_t f = (r->next + k) % FB_CNT;
    if (!atomic_load(&r->busy[f])) {
      atomic_store(&r->busy[f], 1);
      *idx = f;
      r->next = (f + 1) % FB_CNT;
      return 0;
    }
  }
  return -EBUSY;
}
static void ring_done(struct ring* r, uint16_t idx) {
  atomic_store(&r->busy[idx], 0);
  atomic_fetch_add(&r->done, 1);
}

static struct ring RV[MAXV], RA[MAXA], RU[MAXA];
static st20_tx_handle HV[MAXV];
static st40_tx_handle HA[MAXA];
static st30_tx_handle HU[MAXA];

static int v_next(void* p, uint16_t* i, struct st20_tx_frame_meta* m) {
  (void)m;
  return ring_next(p, i);
}
static int v_done(void* p, uint16_t i, struct st20_tx_frame_meta* m) {
  (void)m;
  ring_done(p, i);
  return 0;
}
static int a_next(void* p, uint16_t* i, struct st40_tx_frame_meta* m) {
  (void)m;
  return ring_next(p, i);
}
static int a_done(void* p, uint16_t i, struct st40_tx_frame_meta* m) {
  (void)m;
  ring_done(p, i);
  return 0;
}
static int u_next(void* p, uint16_t* i, struct st30_tx_frame_meta* m) {
  (void)m;
  return ring_next(p, i);
}
static int u_done(void* p, uint16_t i, struct st30_tx_frame_meta* m) {
  (void)m;
  ring_done(p, i);
  return 0;
}
static int rtp_ready(void* priv) {
  (void)priv;
  return 0;
}

/* MTL log: keep the avg loop of each scheduler, print few lateness lines */
static _Atomic uint64_t g_sch_loop_ns[16];
static _Atomic uint64_t g_err_lines;
static void log_printer(enum mtl_log_level level, const char* fmt, ...) {
  char b[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof(b), fmt, ap);
  va_end(ap);
  const char* p = strstr(b, "SCH(");
  if (p && strstr(b, "avg loop")) {
    int idx;
    const char* q = strstr(b, "avg loop ");
    if (sscanf(p, "SCH(%d", &idx) == 1 && idx >= 0 && idx < 16 && q)
      atomic_store(&g_sch_loop_ns[idx], strtoull(q + 9, NULL, 10));
    return;
  }
  if (level >= MTL_LOG_LEVEL_ERR && atomic_fetch_add(&g_err_lines, 1) >= 4) return;
  if (level >= MTL_LOG_LEVEL_WARNING) printf("%s", b);
}

int main(int argc, char** argv) {
  const char *tx_port = NULL, *rx_port = NULL, *csv_path = "run.csv", *lcores = NULL;
  const char* go = NULL;
  double duration_s = 20;
  static struct option lo[] = {
      {"label", 1, 0, 'l'},  {"video", 1, 0, 'v'},   {"anc", 1, 0, 'a'},
      {"audio", 1, 0, 'u'},  {"anc-fps", 1, 0, 'f'}, {"duration", 1, 0, 'd'},
      {"csv", 1, 0, 'o'},    {"tx", 1, 0, 't'},      {"rx", 1, 0, 'r'},
      {"lcores", 1, 0, 'L'}, {"quota", 1, 0, 'q'},   {"go", 1, 0, 'g'},
      {0, 0, 0, 0}};
  int o;
  while ((o = getopt_long(argc, argv, "", lo, NULL)) != -1) {
    switch (o) {
      case 'l':
        g_label = optarg;
        break;
      case 'v':
        g_nv = atoi(optarg);
        break;
      case 'a':
        g_na = atoi(optarg);
        break;
      case 'u':
        g_nau = atoi(optarg);
        break;
      case 'f':
        g_anc_fps = atof(optarg);
        break;
      case 'd':
        duration_s = atof(optarg);
        break;
      case 'o':
        csv_path = optarg;
        break;
      case 't':
        tx_port = optarg;
        break;
      case 'r':
        rx_port = optarg;
        break;
      case 'L':
        lcores = optarg;
        break;
      case 'q':
        g_quota = atoi(optarg);
        break;
      case 'g':
        go = optarg;
        break;
      default:
        return 1;
    }
  }
  if (g_nv > MAXV) g_nv = MAXV;
  if (g_na > MAXA) g_na = MAXA;
  if (g_nau > MAXA) g_nau = MAXA;
  setvbuf(stdout, NULL, _IOLBF, 0);
  enum st_fps anc_fps = g_anc_fps > 100 ? ST_FPS_P119_88 : ST_FPS_P59_94;

  Dl_info dli;
  dladdr((void*)mtl_version(), &dli);
  printf("[%s] libmtl : %s\n[%s] version: %s\n", g_label, dli.dli_fname, g_label,
         mtl_version());
  printf(
      "[%s] test   : %d x 4K119.88 video + %d x ANC %.2f + %d x audio, one TX sch, "
      "TX %s RX %s\n",
      g_label, g_nv, g_na, g_anc_fps, g_nau, tx_port, rx_port);

  mtl_set_log_printer(log_printer);
  struct mtl_init_params p;
  memset(&p, 0, sizeof(p));
  p.num_ports = 2;
  snprintf(p.port[0], MTL_PORT_MAX_LEN, "%s", tx_port);
  snprintf(p.port[1], MTL_PORT_MAX_LEN, "%s", rx_port);
  uint8_t ip_tx[4] = {192, 168, 49, 1}, ip_rx[4] = {192, 168, 49, 2};
  memcpy(p.sip_addr[0], ip_tx, 4);
  memcpy(p.sip_addr[1], ip_rx, 4);
  int nq = g_nv + g_na + 8; /* audio RL: a few shared RL queues, not one a session */
  for (int i = 0; i < 2; i++) {
    p.pmd[i] = MTL_PMD_DPDK_USER;
    p.tx_queues_cnt[i] = nq;
    p.rx_queues_cnt[i] = g_nv + 2;
  }
  p.flags = MTL_FLAG_BIND_NUMA | MTL_FLAG_RX_SEPARATE_VIDEO_LCORE | MTL_FLAG_CNI_THREAD;
  p.log_level = MTL_LOG_LEVEL_NOTICE;
  p.dump_period_s = 2;
  p.pacing = ST21_TX_PACING_WAY_RL;
  p.data_quota_mbs_per_sch = g_quota;
  p.lcores = (char*)lcores;
  mtl_handle mt = mtl_init(&p);
  if (!mt) {
    printf("mtl_init fail\n");
    return 1;
  }

  uint16_t udp = 20000;
  for (int i = 0; i < g_nv; i++, udp += 2) {
    struct st20_rx_ops r;
    memset(&r, 0, sizeof(r));
    r.name = "rxv";
    r.num_port = 1;
    memcpy(r.ip_addr[0], ip_tx, 4);
    snprintf(r.port[0], MTL_PORT_MAX_LEN, "%s", rx_port);
    r.udp_port[0] = udp;
    r.width = 3840;
    r.height = 2160;
    r.fps = ST_FPS_P119_88;
    r.fmt = ST20_FMT_YUV_422_10BIT;
    r.payload_type = 112;
    r.type = ST20_TYPE_RTP_LEVEL;
    r.rtp_ring_size = 256;
    r.notify_rtp_ready = rtp_ready;
    if (!st20_rx_create(mt, &r)) {
      printf("st20_rx_create %d fail\n", i);
      return 1;
    }
    struct st20_tx_ops t;
    memset(&t, 0, sizeof(t));
    t.name = "txv";
    t.priv = &RV[i];
    t.num_port = 1;
    memcpy(t.dip_addr[0], ip_rx, 4);
    snprintf(t.port[0], MTL_PORT_MAX_LEN, "%s", tx_port);
    t.udp_port[0] = udp;
    t.pacing = ST21_PACING_NARROW;
    t.type = ST20_TYPE_FRAME_LEVEL;
    t.width = 3840;
    t.height = 2160;
    t.fps = ST_FPS_P119_88;
    t.fmt = ST20_FMT_YUV_422_10BIT;
    t.payload_type = 112;
    t.framebuff_cnt = FB_CNT;
    t.get_next_frame = v_next;
    t.notify_frame_done = v_done;
    HV[i] = st20_tx_create(mt, &t);
    if (!HV[i]) {
      printf("st20_tx_create %d fail\n", i);
      return 1;
    }
  }
  static uint8_t anc_udw[16] = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80,
                                0x90, 0xa0, 0xb0, 0xc0, 0xd0, 0xe0, 0xf0, 0x11};
  for (int i = 0; i < g_na; i++, udp += 2) {
    struct st40_tx_ops t;
    memset(&t, 0, sizeof(t));
    t.name = "txa";
    t.priv = &RA[i];
    t.num_port = 1;
    memcpy(t.dip_addr[0], ip_rx, 4);
    snprintf(t.port[0], MTL_PORT_MAX_LEN, "%s", tx_port);
    t.udp_port[0] = udp;
    t.type = ST40_TYPE_FRAME_LEVEL;
    t.fps = anc_fps;
    t.payload_type = 113;
    t.framebuff_cnt = FB_CNT;
    t.get_next_frame = a_next;
    t.notify_frame_done = a_done;
    HA[i] = st40_tx_create(mt, &t);
    if (!HA[i]) {
      printf("st40_tx_create %d fail\n", i);
      return 1;
    }
    for (int f = 0; f < FB_CNT; f++) {
      struct st40_frame* d = st40_tx_get_framebuffer(HA[i], f);
      d->data_size = d->meta[0].udw_size = sizeof(anc_udw);
      d->meta[0].udw_offset = 0;
      d->meta[0].c = 0;
      d->meta[0].line_number = 10;
      d->meta[0].did = 0x43;
      d->meta[0].sdid = 0x02;
      d->meta_num = 1;
      d->data = anc_udw;
    }
  }
  double au_fps = 0;
  int au_fb = st30_calculate_framebuff_size(
      ST30_FMT_PCM24, ST30_PTIME_1MS, ST30_SAMPLING_48K, 2, 10 * 1000 * 1000, &au_fps);
  for (int i = 0; i < g_nau; i++, udp += 2) {
    struct st30_tx_ops t;
    memset(&t, 0, sizeof(t));
    t.name = "txu";
    t.priv = &RU[i];
    t.num_port = 1;
    memcpy(t.dip_addr[0], ip_rx, 4);
    snprintf(t.port[0], MTL_PORT_MAX_LEN, "%s", tx_port);
    t.udp_port[0] = udp;
    t.type = ST30_TYPE_FRAME_LEVEL;
    t.fmt = ST30_FMT_PCM24;
    t.channel = 2;
    t.sampling = ST30_SAMPLING_48K;
    t.ptime = ST30_PTIME_1MS;
    t.payload_type = 111;
    t.framebuff_cnt = FB_CNT;
    t.framebuff_size = au_fb;
    t.get_next_frame = u_next;
    t.notify_frame_done = u_done;
    HU[i] = st30_tx_create(mt, &t);
    if (!HU[i]) {
      printf("st30_tx_create %d fail\n", i);
      return 1;
    }
  }
  int txsch = g_nv ? st20_tx_get_sch_idx(HV[0]) : -1;
  printf("[%s] sched  : video TX on sch %d\n", g_label, txsch);

  mtl_start(mt);
  sleep(5);
  printf("READY %d\n", getpid());
  if (go)
    while (access(go, F_OK)) usleep(20000);

  FILE* csv = fopen(csv_path, "w");
  fprintf(csv, "# label: %s\n# video: %d\n# anc: %d\n# anc_fps: %.2f\n# audio: %d\n",
          g_label, g_nv, g_na, g_anc_fps, g_nau);
  fprintf(csv, "# tx: %s\n# rx: %s\n# txsch: %d\n# pid: %d\n# libmtl: %s\n", tx_port,
          rx_port, txsch, getpid(), dli.dli_fname);
  fprintf(csv,
          "t_s,v_frames,v_pkts,a_frames,a_pkts,u_frames,u_pkts,port_pkts,err_lines,"
          "loop0,loop1,loop2,loop3\n");
  uint64_t t0 = now_ns(), lv = 0, la = 0, lu = 0, lvf = 0;
  for (int step = 0;; step++) {
    while (now_ns() < t0 + (uint64_t)step * 1000000000ull) usleep(2000);
    double t = (double)(now_ns() - t0) / 1e9;
    uint64_t vf = 0, vp = 0, af = 0, ap = 0, uf = 0, up = 0;
    for (int i = 0; i < g_nv; i++) {
      struct st20_tx_user_stats s;
      memset(&s, 0, sizeof(s));
      st20_tx_get_session_stats(HV[i], &s);
      vf += atomic_load(&RV[i].done);
      vp += s.common.port[0].packets;
    }
    for (int i = 0; i < g_na; i++) {
      struct st40_tx_user_stats s;
      memset(&s, 0, sizeof(s));
      st40_tx_get_session_stats(HA[i], &s);
      af += atomic_load(&RA[i].done);
      ap += s.common.port[0].packets;
    }
    for (int i = 0; i < g_nau; i++) {
      struct st30_tx_user_stats s;
      memset(&s, 0, sizeof(s));
      st30_tx_get_session_stats(HU[i], &s);
      uf += atomic_load(&RU[i].done);
      up += s.common.port[0].packets;
    }
    struct mtl_port_status ps;
    mtl_get_port_stats(mt, MTL_PORT_P, &ps);
    fprintf(csv,
            "%.3f,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
            ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",
            t, vf, vp, af, ap, uf, up, ps.tx_packets, atomic_load(&g_err_lines),
            atomic_load(&g_sch_loop_ns[0]), atomic_load(&g_sch_loop_ns[1]),
            atomic_load(&g_sch_loop_ns[2]), atomic_load(&g_sch_loop_ns[3]));
    fflush(csv);
    if (step)
      printf(
          "[%s] t=%3.0f s | video %5.3f Mpps (%3.0f of %3.0f fps) | ANC %5.0f of %5.0f "
          "pps "
          "| audio %6.0f of %6.0f pps\n",
          g_label, t, (vp - lv) / 1e6, (double)(vf - lvf), g_nv * 119.88,
          (double)(ap - la), g_na * (anc_fps == ST_FPS_P119_88 ? 119.88 : 59.94),
          (double)(up - lu), g_nau * 1000.0);
    lv = vp;
    lvf = vf;
    la = ap;
    lu = up;
    if (t >= duration_s) break;
  }
  fclose(csv);
  printf("[%s] RESULT: done\n", g_label);
  fflush(stdout);
  mtl_stop(mt);
  _exit(0);
}
