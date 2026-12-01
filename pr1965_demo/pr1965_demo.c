/* PR #1965 demo: what "Cut the CPU cost of the st20 RL pacing" changes.
 *
 * st20 TX sessions (1080p59.94, frame level, the frames are static) with rate limit
 * (RL) pacing on one VF, received on a second VF of the same PF.
 *
 * --mode cap    : TX capacity of ONE TX scheduler core. Every TX session goes on one
 *                 scheduler (--quota). The RX side only takes the packets (RTP level, a
 *                 small ring nobody reads), so they do not land in the CNI queue.
 *                 With more sessions than the core can build and pace, the packets a
 *                 second it sends are its saturated rate. --ramp-* feeds one more session
 *                 every step instead.
 * --mode pacing : a light load, RX frame level with the timing parser and HW timestamps:
 *                 per frame VRX, C_inst and the narrow / wide / failed verdict
 *                 (ST 2110-21:2022 6.6.1, 6.6.2, 7.1.2), to show the pacing is the same.
 *
 * Each second the main thread writes one CSV row.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <getopt.h>
#include <inttypes.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "st20_api.h"

#define W 1920
#define H 1080
#define FB_CNT 3
#define MAXS 48

enum mode { M_CAP, M_PACING };
static enum mode g_mode = M_CAP;
static const char* g_label = "?";
static int g_n = 24, g_quota = 0, g_ramp_start = 0;
static double g_ramp_step_s = 0;
static _Atomic int g_active;

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

/* ---- TX: static frames, the lib owns them ---- */
struct tx_ctx {
  int i;
  st20_tx_handle h;
  atomic_int busy[FB_CNT];
  uint16_t next;
  _Atomic uint64_t done;
};
static struct tx_ctx TXS[MAXS];

static int tx_next_frame(void* priv, uint16_t* idx, struct st20_tx_frame_meta* meta) {
  struct tx_ctx* c = priv;
  (void)meta;
  if (c->i >= atomic_load_explicit(&g_active, memory_order_relaxed)) return -EBUSY;
  for (int k = 0; k < FB_CNT; k++) {
    uint16_t f = (c->next + k) % FB_CNT;
    if (!atomic_load(&c->busy[f])) {
      atomic_store(&c->busy[f], 1);
      *idx = f;
      c->next = (f + 1) % FB_CNT;
      return 0;
    }
  }
  return -EBUSY;
}

static int tx_frame_done(void* priv, uint16_t idx, struct st20_tx_frame_meta* meta) {
  struct tx_ctx* c = priv;
  (void)meta;
  atomic_store(&c->busy[idx], 0);
  atomic_fetch_add(&c->done, 1);
  return 0;
}

/* ---- RX ---- */
struct rx_ctx {
  st20_rx_handle h;
};
static struct rx_ctx RXS[MAXS];
static _Atomic uint64_t g_rx_frames, g_rx_incomplete;
/* timing parser, per second: verdicts and the extremes, reset by the main thread */
static _Atomic uint64_t g_tp_narrow, g_tp_wide, g_tp_failed;
static _Atomic int32_t g_vrx_min = INT32_MAX, g_vrx_max = INT32_MIN,
                       g_cinst_max = INT32_MIN;

static int rtp_ready(void* priv) {
  (void)priv;
  return 0; /* nobody reads: the ring fills and the lib drops, cheaply */
}

static void amin(_Atomic int32_t* a, int32_t v) {
  int32_t o = atomic_load(a);
  while (v < o && !atomic_compare_exchange_weak(a, &o, v)) {
  }
}
static void amax(_Atomic int32_t* a, int32_t v) {
  int32_t o = atomic_load(a);
  while (v > o && !atomic_compare_exchange_weak(a, &o, v)) {
  }
}

static int rx_frame_ready(void* priv, void* frame, struct st20_rx_frame_meta* meta) {
  struct rx_ctx* c = priv;
  atomic_fetch_add(&g_rx_frames, 1);
  if (meta->status != ST_FRAME_STATUS_COMPLETE) atomic_fetch_add(&g_rx_incomplete, 1);
  struct st20_rx_tp_meta* tp = meta->tp[MTL_SESSION_PORT_P];
  if (tp) {
    if (tp->compliant == ST_RX_TP_COMPLIANT_NARROW)
      atomic_fetch_add(&g_tp_narrow, 1);
    else if (tp->compliant == ST_RX_TP_COMPLIANT_WIDE)
      atomic_fetch_add(&g_tp_wide, 1);
    else
      atomic_fetch_add(&g_tp_failed, 1);
    amin(&g_vrx_min, tp->vrx_min);
    amax(&g_vrx_max, tp->vrx_max);
    amax(&g_cinst_max, tp->cinst_max);
  }
  st20_rx_put_framebuff(c->h, frame);
  return 0;
}

/* ---- MTL log: count the TX lateness lines, keep the avg loop of each scheduler ---- */
static _Atomic uint64_t g_sch_loop_ns[32];
static _Atomic uint64_t g_tx_err_lines;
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
    if (sscanf(p, "SCH(%d", &idx) == 1 && idx >= 0 && idx < 32 && q)
      atomic_store(&g_sch_loop_ns[idx], strtoull(q + 9, NULL, 10));
    return;
  }
  if (strstr(b, "TX_VIDEO_SESSION")) {
    /* at saturation each session reports its late frames each dump: count, print few */
    if (atomic_fetch_add(&g_tx_err_lines, 1) >= 4) return;
  }
  if (level >= MTL_LOG_LEVEL_WARNING) printf("%s", b);
}

int main(int argc, char** argv) {
  const char *tx_port = "0000:4b:01.0", *rx_port = "0000:4b:01.1";
  const char *csv_path = "run.csv", *lcores = NULL;
  double duration_s = 20;
  static struct option lo[] = {
      {"mode", 1, 0, 'm'},       {"label", 1, 0, 'l'},     {"sessions", 1, 0, 'n'},
      {"duration", 1, 0, 'd'},   {"csv", 1, 0, 'o'},       {"tx", 1, 0, 't'},
      {"rx", 1, 0, 'r'},         {"lcores", 1, 0, 'L'},    {"quota", 1, 0, 'q'},
      {"ramp-start", 1, 0, 's'}, {"ramp-step", 1, 0, 'p'}, {0, 0, 0, 0}};
  int o;
  while ((o = getopt_long(argc, argv, "", lo, NULL)) != -1) {
    switch (o) {
      case 'm':
        g_mode = strcmp(optarg, "pacing") ? M_CAP : M_PACING;
        break;
      case 'l':
        g_label = optarg;
        break;
      case 'n':
        g_n = atoi(optarg);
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
      case 's':
        g_ramp_start = atoi(optarg);
        break;
      case 'p':
        g_ramp_step_s = atof(optarg);
        break;
      default:
        return 1;
    }
  }
  if (g_n > MAXS) g_n = MAXS;
  setvbuf(stdout, NULL, _IOLBF, 0);
  const char* mname = g_mode == M_CAP ? "cap" : "pacing";

  Dl_info dli;
  dladdr((void*)mtl_version(), &dli);
  printf("[%s][%s] libmtl : %s\n", g_label, mname, dli.dli_fname);
  printf("[%s][%s] version: %s\n", g_label, mname, mtl_version());

  mtl_set_log_printer(log_printer);
  struct mtl_init_params p;
  memset(&p, 0, sizeof(p));
  p.num_ports = 2;
  snprintf(p.port[0], MTL_PORT_MAX_LEN, "%s", tx_port);
  snprintf(p.port[1], MTL_PORT_MAX_LEN, "%s", rx_port);
  uint8_t ip_tx[4] = {192, 168, 48, 1}, ip_rx[4] = {192, 168, 48, 2};
  memcpy(p.sip_addr[0], ip_tx, 4);
  memcpy(p.sip_addr[1], ip_rx, 4);
  for (int i = 0; i < 2; i++) {
    p.pmd[i] = MTL_PMD_DPDK_USER;
    p.tx_queues_cnt[i] = g_n + 1;
    p.rx_queues_cnt[i] = g_n + 1;
  }
  p.flags = MTL_FLAG_BIND_NUMA | MTL_FLAG_RX_SEPARATE_VIDEO_LCORE;
  if (g_mode == M_PACING) p.flags |= MTL_FLAG_ENABLE_HW_TIMESTAMP;
  p.log_level = MTL_LOG_LEVEL_NOTICE; /* for the "avg loop" lines; the printer filters */
  p.dump_period_s = 2;
  p.pacing = ST21_TX_PACING_WAY_RL;
  p.data_quota_mbs_per_sch = g_quota;
  p.lcores = (char*)lcores;
  mtl_handle mt = mtl_init(&p);
  if (!mt) {
    printf("mtl_init fail\n");
    return 1;
  }

  for (int i = 0; i < g_n; i++) {
    struct st20_rx_ops r;
    memset(&r, 0, sizeof(r));
    r.name = "rx";
    r.priv = &RXS[i];
    r.num_port = 1;
    memcpy(r.ip_addr[0], ip_tx, 4);
    snprintf(r.port[0], MTL_PORT_MAX_LEN, "%s", rx_port);
    r.udp_port[0] = 20000 + 2 * i;
    r.width = W;
    r.height = H;
    r.fps = ST_FPS_P59_94;
    r.fmt = ST20_FMT_YUV_422_10BIT;
    r.payload_type = 112;
    if (g_mode == M_CAP) {
      r.type = ST20_TYPE_RTP_LEVEL;
      r.rtp_ring_size = 256;
      r.notify_rtp_ready = rtp_ready;
    } else {
      r.type = ST20_TYPE_FRAME_LEVEL;
      r.framebuff_cnt = FB_CNT;
      r.notify_frame_ready = rx_frame_ready;
      r.flags = ST20_RX_FLAG_TIMING_PARSER_META;
    }
    RXS[i].h = st20_rx_create(mt, &r);
    if (!RXS[i].h) {
      printf("st20_rx_create %d fail\n", i);
      return 1;
    }

    struct st20_tx_ops t;
    memset(&t, 0, sizeof(t));
    t.name = "tx";
    TXS[i].i = i;
    t.priv = &TXS[i];
    t.num_port = 1;
    memcpy(t.dip_addr[0], ip_rx, 4);
    snprintf(t.port[0], MTL_PORT_MAX_LEN, "%s", tx_port);
    t.udp_port[0] = 20000 + 2 * i;
    t.pacing = ST21_PACING_NARROW;
    t.type = ST20_TYPE_FRAME_LEVEL;
    t.width = W;
    t.height = H;
    t.fps = ST_FPS_P59_94;
    t.fmt = ST20_FMT_YUV_422_10BIT;
    t.payload_type = 112;
    t.framebuff_cnt = FB_CNT;
    t.get_next_frame = tx_next_frame;
    t.notify_frame_done = tx_frame_done;
    TXS[i].h = st20_tx_create(mt, &t);
    if (!TXS[i].h) {
      printf("st20_tx_create %d fail\n", i);
      return 1;
    }
  }

  char tx_sch[160] = "";
  for (int i = 0; i < g_n; i++)
    snprintf(tx_sch + strlen(tx_sch), sizeof(tx_sch) - strlen(tx_sch), "%s%d",
             i ? " " : "", st20_tx_get_sch_idx(TXS[i].h));
  int sch0 = st20_tx_get_sch_idx(TXS[0].h);
  printf("[%s][%s] test   : %d x st20 1080p59.94 TX, RL pacing, %s\n", g_label, mname,
         g_n,
         g_mode == M_CAP ? "as many as one TX core can send" : "timing parser on RX");
  printf("[%s][%s] sched  : TX sessions on sch [%s]\n", g_label, mname, tx_sch);

  atomic_store(&g_active, g_ramp_step_s > 0 ? g_ramp_start : g_n);
  mtl_start(mt);
  sleep(4);

  FILE* csv = fopen(csv_path, "w");
  fprintf(csv, "# label: %s\n# mode: %s\n# sessions: %d\n# libmtl: %s\n# version: %s\n",
          g_label, mname, g_n, dli.dli_fname, mtl_version());
  fprintf(csv, "# tx_sch: %s\n# quota: %d\n# pid: %d\n", tx_sch, g_quota, getpid());
  fprintf(csv,
          "t_s,active,tx_frames,tx_video_pkts,port_tx_pkts,epoch_drop,frames_dropped,"
          "sch_loop_ns,tx_err_lines,rx_frames,rx_incomplete,tp_narrow,tp_wide,tp_failed,"
          "vrx_min,vrx_max,cinst_max\n");
  printf("READY %d\n", getpid());

  uint64_t t0 = now_ns(), last_vp = 0, last_pp = 0, last_fr = 0, last_rx = 0;
  bool first = true;
  for (int step = 0;; step++) {
    while (now_ns() < t0 + (uint64_t)step * 1000000000ull) usleep(2000);
    double t = (double)(now_ns() - t0) / 1e9;
    if (g_ramp_step_s > 0) {
      int a = g_ramp_start + (int)(t / g_ramp_step_s);
      atomic_store(&g_active, a > g_n ? g_n : a);
    }
    uint64_t fr = 0, vp = 0, ed = 0, fd = 0;
    for (int i = 0; i < g_n; i++) {
      struct st20_tx_user_stats s;
      memset(&s, 0, sizeof(s));
      st20_tx_get_session_stats(TXS[i].h, &s);
      fr += atomic_load(&TXS[i].done);
      vp += s.common.port[0].packets;
      ed += s.common.stat_epoch_drop;
      fd += s.common.stat_frames_dropped;
    }
    struct mtl_port_status ps;
    mtl_get_port_stats(mt, MTL_PORT_P, &ps);
    uint64_t rx = atomic_load(&g_rx_frames);
    int32_t vmin = atomic_exchange(&g_vrx_min, INT32_MAX);
    int32_t vmax = atomic_exchange(&g_vrx_max, INT32_MIN);
    int32_t cmax = atomic_exchange(&g_cinst_max, INT32_MIN);
    uint64_t nn = atomic_exchange(&g_tp_narrow, 0), nw = atomic_exchange(&g_tp_wide, 0),
             nf = atomic_exchange(&g_tp_failed, 0);
    uint64_t loop = atomic_load(&g_sch_loop_ns[sch0 >= 0 && sch0 < 32 ? sch0 : 0]);
    fprintf(csv,
            "%.3f,%d,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
            ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
            ",%d,%d,%d\n",
            t, atomic_load(&g_active), fr, vp, ps.tx_packets, ed, fd, loop,
            atomic_load(&g_tx_err_lines), rx, atomic_load(&g_rx_incomplete), nn, nw, nf,
            vmin == INT32_MAX ? 0 : vmin, vmax == INT32_MIN ? 0 : vmax,
            cmax == INT32_MIN ? 0 : cmax);
    fflush(csv);
    if (!first) {
      int a = atomic_load(&g_active);
      if (g_mode == M_CAP)
        printf(
            "[%s][cap] t=%3.0f s | %2d sessions fed (%6.0f fps wanted) | TX %6.0f fps | "
            "video %5.3f Mpps | port %5.3f Mpps | TX sch loop %" PRIu64 " ns\n",
            g_label, t, a, a * 59.94, (double)(fr - last_fr), (vp - last_vp) / 1e6,
            (ps.tx_packets - last_pp) / 1e6, loop);
      else
        printf(
            "[%s][pacing] t=%3.0f s | TX %4.0f fps | RX %4.0f fps | frames narrow "
            "%" PRIu64 " wide %" PRIu64 " failed %" PRIu64
            " | VRX %d..%d | C_inst max %d\n",
            g_label, t, (double)(fr - last_fr), (double)(rx - last_rx), nn, nw, nf,
            vmin == INT32_MAX ? 0 : vmin, vmax == INT32_MIN ? 0 : vmax,
            cmax == INT32_MIN ? 0 : cmax);
    }
    first = false;
    last_fr = fr;
    last_vp = vp;
    last_pp = ps.tx_packets;
    last_rx = rx;
    if (t >= duration_s) break;
  }
  fclose(csv);
  printf("[%s][%s] RESULT: done, MTL TX lateness lines %" PRIu64 "\n", g_label, mname,
         atomic_load(&g_tx_err_lines));
  fflush(stdout);
  mtl_stop(mt);
  _exit(0);
}
