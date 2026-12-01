/* PR #1964 demo: what st20p_tx_convert_block() and the RX per-packet streaming change.
 *
 * N x 1080p59.94 st20p sessions, VF -> VF on one PF, one process.
 *
 * --mode tx_full  : the app renders the WHOLE yuv422p10le frame (8.3 MB) into its own
 *                   buffer, then st20p_tx_put_ext_frame() on a converting session.
 *                   (the PR's baseline; works on both builds)
 * --mode tx_block : the app renders 8 lines at a time into a 60 KiB buffer and converts
 *                   each block itself with st20_yuv422p10le_to_rfc4175_422be10()
 *                   (ordinary stores) into the wire frame of a session that converts
 *                   nothing. (what an app can do without the PR; both builds)
 * --mode tx_nt    : the same blocks, converted with the NEW st20p_tx_convert_block()
 *                   (NT stores through the session scratch). Only the PR build has it.
 * --mode rx       : static TX -> st20p RX with ST20P_RX_FLAG_PKT_CONVERT to yuv422p10le.
 *                   Same app code on both builds; the PR changes the lib (4 KiB stage +
 *                   streaming stores).
 *
 * In every mode an RX app thread checks the content: once a second per session it
 * checksums one received frame and compares it with the expected picture.
 * Each second the main thread writes one CSV row: frames, app CPU time, checks.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <getopt.h>
#include <inttypes.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <x86intrin.h>

#include "st_convert_api.h"
#include "st_pipeline_api.h"

#define W 1920
#define H 1080
#define BLK 8
#define MAXS 32
#define Y_LS (W * 2)
#define C_LS (W)
#define PLANAR_SZ ((size_t)Y_LS * H + 2 * (size_t)C_LS * H)
#define WIRE_LS (W / 2 * 5)
#define WIRE_SZ ((size_t)WIRE_LS * H)

enum mode { M_TX_FULL, M_TX_BLOCK, M_TX_NT, M_RX, M_TX_NT_OFF, M_NMODES };
static const char* mode_name[] = {"tx_full", "tx_block", "tx_nt", "rx", "tx_nt_off"};
static enum mode g_mode = M_RX;
static const char* g_label = "?";
static int g_n = 8;
static int g_rx_no_nt = 0;       /* rx mode: add ST20P_RX_FLAG_DISABLE_NT_CONVERT */
static int g_quota = 0;          /* data_quota_mbs_per_sch, 0 = MTL default */
static int g_ramp_start = 0;     /* rx mode: start with this many sessions fed ... */
static double g_ramp_step_s = 0; /* ... and feed one more each step */
static _Atomic int g_active = 0; /* sessions the TX app thread feeds */
static atomic_int g_stop;
static double g_tsc_mhz = 2600;

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

/* ---- the picture: the same every frame, so its checksum is fixed ---- */
static void render_lines(uint16_t* y, uint16_t* u, uint16_t* v, size_t y_ls, size_t c_ls,
                         uint32_t line0, uint32_t n) {
  for (uint32_t l = 0; l < n; l++) {
    uint32_t line = line0 + l;
    uint16_t* yy = (uint16_t*)((uint8_t*)y + l * y_ls);
    uint16_t* uu = (uint16_t*)((uint8_t*)u + l * c_ls);
    uint16_t* vv = (uint16_t*)((uint8_t*)v + l * c_ls);
    for (uint32_t x = 0; x < W; x++) yy[x] = (x * 3 + line * 7) & 0x3ff;
    for (uint32_t x = 0; x < W / 2; x++) {
      uu[x] = (x * 5 + line) & 0x3ff;
      vv[x] = (1023 - x - line * 3) & 0x3ff;
    }
  }
}

static uint64_t csum(const void* p, size_t ls, size_t row_bytes, uint32_t rows,
                     uint64_t h) {
  for (uint32_t r = 0; r < rows; r++) {
    const uint64_t* q = (const uint64_t*)((const uint8_t*)p + r * ls);
    for (size_t i = 0; i < row_bytes / 8; i++) h = (h ^ q[i]) * 0x100000001b3ull;
  }
  return h;
}
static uint64_t csum_planar(void* const addr[], const size_t ls[]) {
  uint64_t h = 1469598103934665603ull;
  h = csum(addr[0], ls[0], Y_LS, H, h);
  h = csum(addr[1], ls[1], C_LS, H, h);
  return csum(addr[2], ls[2], C_LS, H, h);
}
static uint64_t csum_wire(const void* addr, size_t ls) {
  return csum(addr, ls, WIRE_LS, H, 1469598103934665603ull);
}

static uint8_t* g_ref_planar; /* the whole picture, yuv422p10le */
static uint8_t* g_ref_wire;   /* the same picture, rfc4175 422be10 */
static uint64_t g_csum_planar, g_csum_wire;

/* ---- sessions and their counters ---- */
struct sess {
  int i;
  st20p_tx_handle tx;
  st20p_rx_handle rx;
  pthread_t app;
  clockid_t app_clk;
  int app_tid;
  _Atomic uint64_t tx_frames, rx_frames;
  _Atomic uint64_t render_cyc, conv_cyc; /* rdtsc, app thread */
  uint64_t last_check_ns;
  void* filled[4]; /* rx mode: TX frames already filled with the picture */
};
static struct sess S[MAXS];
static _Atomic uint64_t g_ok, g_bad, g_incomplete, g_err;
static int g_app_cpus[64], g_n_app_cpus;
static pthread_t g_rx_app, g_tx_app;
static int g_rx_app_tid, g_tx_app_tid;

static void pin(int k, const char* name) {
  if (g_n_app_cpus) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(g_app_cpus[k % g_n_app_cpus], &set);
    pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
  }
  pthread_setname_np(pthread_self(), name);
}

/* TX app thread of one session: get a frame, make the picture, put it */
static void* tx_app(void* arg) {
  struct sess* s = arg;
  char name[16];
  snprintf(name, sizeof(name), "app_tx_%d", s->i);
  pin(s->i, name);
  s->app_tid = gettid();
  uint8_t *full[2] = {NULL}, *blk = NULL;
  if (g_mode == M_TX_FULL)
    for (int k = 0; k < 2; k++) posix_memalign((void**)&full[k], 64, PLANAR_SZ);
  else
    posix_memalign((void**)&blk, 64, (size_t)(Y_LS + 2 * C_LS) * BLK);
  uint16_t* by = (uint16_t*)blk;
  uint16_t* bu = (uint16_t*)(blk + Y_LS * BLK);
  uint16_t* bv = (uint16_t*)(blk + (Y_LS + C_LS) * BLK);
  int k = 0;

  while (!atomic_load(&g_stop)) {
    struct st_frame* f = st20p_tx_get_frame(s->tx); /* blocks, no CPU while waiting */
    if (!f) continue;
    int ret = 0;
    if (g_mode == M_TX_FULL) {
      uint8_t* p = full[k];
      k ^= 1;
      uint16_t* y = (uint16_t*)p;
      uint16_t* u = (uint16_t*)(p + (size_t)Y_LS * H);
      uint16_t* v = (uint16_t*)(p + (size_t)(Y_LS + C_LS) * H);
      uint64_t c0 = __rdtsc();
      render_lines(y, u, v, Y_LS, C_LS, 0, H); /* the whole frame lands in DRAM */
      uint64_t c1 = __rdtsc();
      struct st_ext_frame ext;
      memset(&ext, 0, sizeof(ext));
      ext.addr[0] = y;
      ext.addr[1] = u;
      ext.addr[2] = v;
      ext.linesize[0] = Y_LS;
      ext.linesize[1] = ext.linesize[2] = C_LS;
      ext.size = PLANAR_SZ;
      ret = st20p_tx_put_ext_frame(s->tx, f, &ext); /* MTL converts it, in this thread */
      atomic_fetch_add(&s->render_cyc, c1 - c0);
      atomic_fetch_add(&s->conv_cyc, __rdtsc() - c1);
    } else {
      uint8_t* wire = f->addr[0];
      uint64_t rc = 0, cc = 0;
      for (uint32_t l = 0; l < H && !ret; l += BLK) {
        uint64_t c0 = __rdtsc();
        render_lines(by, bu, bv, Y_LS, C_LS, l, BLK); /* 60 KiB, stays in L2 */
        uint64_t c1 = __rdtsc();
        rc += c1 - c0;
        if (g_mode == M_TX_BLOCK) {
          ret = st20_yuv422p10le_to_rfc4175_422be10(
              by, bu, bv, (struct st20_rfc4175_422_10_pg2_be*)(wire + l * f->linesize[0]),
              W, BLK);
        } else {
#ifdef HAVE_CONVERT_BLOCK
          struct st_frame b;
          memset(&b, 0, sizeof(b));
          b.fmt = ST_FRAME_FMT_YUV422PLANAR10LE;
          b.width = W;
          b.height = BLK;
          b.addr[0] = by;
          b.addr[1] = bu;
          b.addr[2] = bv;
          b.linesize[0] = Y_LS;
          b.linesize[1] = b.linesize[2] = C_LS;
          ret = st20p_tx_convert_block(s->tx, f, &b, l, BLK); /* NEW in PR #1964 */
#else
          ret = -ENOTSUP;
#endif
        }
        cc += __rdtsc() - c1;
      }
      atomic_fetch_add(&s->render_cyc, rc);
      atomic_fetch_add(&s->conv_cyc, cc);
      if (ret < 0) {
        st20p_tx_put_frame_abort(s->tx, f);
      } else {
        ret = st20p_tx_put_frame(s->tx, f);
      }
    }
    if (ret < 0) {
      if (atomic_fetch_add(&g_err, 1) < 3)
        printf("[%s][%s] session %d: frame error %d\n", g_label, mode_name[g_mode], s->i,
               ret);
      continue;
    }
    atomic_fetch_add(&s->tx_frames, 1);
  }
  return NULL;
}

/* rx mode TX: a static picture, written once into each TX frame */
static void* tx_static_app(void* arg) {
  (void)arg;
  pin(0, "app_tx_static");
  g_tx_app_tid = gettid();
  while (!atomic_load(&g_stop)) {
    bool any = false;
    int active = atomic_load(&g_active);
    for (int i = 0; i < active; i++) {
      struct sess* s = &S[i];
      if (!s->tx) continue;
      struct st_frame* f = st20p_tx_get_frame(s->tx);
      if (!f) continue;
      any = true;
      bool done = false;
      for (int k = 0; k < 4; k++)
        if (s->filled[k] == f->addr[0]) done = true;
      for (int k = 0; !done && k < 4; k++)
        if (!s->filled[k]) {
          memcpy(f->addr[0], g_ref_wire, WIRE_SZ);
          s->filled[k] = f->addr[0];
          done = true;
        }
      st20p_tx_put_frame(s->tx, f);
      atomic_fetch_add(&s->tx_frames, 1);
    }
    if (!any) usleep(200);
  }
  return NULL;
}

/* one RX app thread for all sessions: count frames, check one a second per session */
static void* rx_app(void* arg) {
  (void)arg;
  pin(g_mode == M_RX ? 1 : g_n, "app_rx");
  g_rx_app_tid = gettid();
  while (!atomic_load(&g_stop)) {
    bool any = false;
    for (int i = 0; i < g_n; i++) {
      struct sess* s = &S[i];
      if (!s->rx) continue;
      struct st_frame* f = st20p_rx_get_frame(s->rx);
      if (!f) continue;
      any = true;
      if (f->status != ST_FRAME_STATUS_COMPLETE) atomic_fetch_add(&g_incomplete, 1);
      uint64_t t = now_ns();
      if (t - s->last_check_ns > 1000000000ull) {
        s->last_check_ns = t;
        bool ok = (g_mode == M_RX) ? csum_planar(f->addr, f->linesize) == g_csum_planar
                                   : csum_wire(f->addr[0], f->linesize[0]) == g_csum_wire;
        atomic_fetch_add(ok ? &g_ok : &g_bad, 1);
      }
      atomic_fetch_add(&s->rx_frames, 1);
      st20p_rx_put_frame(s->rx, f);
    }
    if (!any) usleep(50);
  }
  return NULL;
}

/* ---- MTL log: keep warnings/errors, take the "avg loop" of each scheduler ---- */
static _Atomic uint64_t g_sch_loop_ns[32];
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
  if (level >= MTL_LOG_LEVEL_WARNING) printf("%s", b);
}

static void parse_cpus(const char* s) {
  char* d = strdup(s);
  for (char* tok = strtok(d, ","); tok; tok = strtok(NULL, ",")) {
    int a, b;
    if (sscanf(tok, "%d-%d", &a, &b) != 2) b = a = atoi(tok);
    for (int c = a; c <= b && g_n_app_cpus < 64; c++) g_app_cpus[g_n_app_cpus++] = c;
  }
  free(d);
}

int main(int argc, char** argv) {
  const char *tx_port = "0000:4b:01.0", *rx_port = "0000:4b:01.1";
  const char *csv_path = "run.csv", *lcores = NULL;
  double duration_s = 30;
  static struct option lo[] = {{"mode", 1, 0, 'm'},      {"label", 1, 0, 'l'},
                               {"sessions", 1, 0, 'n'},  {"duration", 1, 0, 'd'},
                               {"csv", 1, 0, 'o'},       {"tx", 1, 0, 't'},
                               {"rx", 1, 0, 'r'},        {"app-cpus", 1, 0, 'a'},
                               {"lcores", 1, 0, 'L'},    {"rx-no-nt", 0, 0, 'N'},
                               {"quota", 1, 0, 'q'},     {"ramp-start", 1, 0, 's'},
                               {"ramp-step", 1, 0, 'p'}, {0, 0, 0, 0}};
  int o;
  while ((o = getopt_long(argc, argv, "", lo, NULL)) != -1) {
    switch (o) {
      case 'm':
        for (int i = 0; i < M_NMODES; i++)
          if (!strcmp(optarg, mode_name[i])) g_mode = i;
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
      case 'a':
        parse_cpus(optarg);
        break;
      case 'L':
        lcores = optarg;
        break;
      case 'q':
        g_quota = atoi(optarg);
        break;
      case 'N':
        g_rx_no_nt = 1;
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
#ifndef HAVE_CONVERT_BLOCK
  if (g_mode == M_TX_NT || g_mode == M_TX_NT_OFF) {
    printf("[%s][tx_nt] this build has no st20p_tx_convert_block(): it needs PR #1964\n",
           g_label);
    return 2;
  }
#endif

  /* the reference picture and its two checksums */
  g_ref_planar = aligned_alloc(64, PLANAR_SZ);
  g_ref_wire = aligned_alloc(64, WIRE_SZ);
  uint16_t* ry = (uint16_t*)g_ref_planar;
  uint16_t* ru = (uint16_t*)(g_ref_planar + (size_t)Y_LS * H);
  uint16_t* rv = (uint16_t*)(g_ref_planar + (size_t)(Y_LS + C_LS) * H);
  render_lines(ry, ru, rv, Y_LS, C_LS, 0, H);
  st20_yuv422p10le_to_rfc4175_422be10(
      ry, ru, rv, (struct st20_rfc4175_422_10_pg2_be*)g_ref_wire, W, H);
  void* ra[3] = {ry, ru, rv};
  size_t rl[3] = {Y_LS, C_LS, C_LS};
  g_csum_planar = csum_planar(ra, rl);
  g_csum_wire = csum_wire(g_ref_wire, WIRE_LS);

  Dl_info dli;
  dladdr((void*)mtl_version(), &dli);
  printf("[%s][%s] libmtl : %s\n", g_label, mode_name[g_mode], dli.dli_fname);
  printf("[%s][%s] version: %s\n", g_label, mode_name[g_mode], mtl_version());

  mtl_set_log_printer(log_printer);
  struct mtl_init_params p;
  memset(&p, 0, sizeof(p));
  p.num_ports = 2;
  snprintf(p.port[0], MTL_PORT_MAX_LEN, "%s", tx_port);
  snprintf(p.port[1], MTL_PORT_MAX_LEN, "%s", rx_port);
  uint8_t ip_tx[4] = {192, 168, 47, 1}, ip_rx[4] = {192, 168, 47, 2};
  memcpy(p.sip_addr[0], ip_tx, 4);
  memcpy(p.sip_addr[1], ip_rx, 4);
  for (int i = 0; i < 2; i++) {
    p.pmd[i] = MTL_PMD_DPDK_USER;
    p.tx_queues_cnt[i] = g_n + 1;
    p.rx_queues_cnt[i] = g_n + 1;
  }
  p.flags = MTL_FLAG_BIND_NUMA | MTL_FLAG_RX_SEPARATE_VIDEO_LCORE;
  p.log_level = MTL_LOG_LEVEL_NOTICE; /* for the "avg loop" lines; the printer filters */
  p.dump_period_s = 2;                /* avg loop is computed every 2 s */
  p.lcores = (char*)lcores;
  p.data_quota_mbs_per_sch = g_quota;
  mtl_handle mt = mtl_init(&p);
  if (!mt) {
    printf("mtl_init fail\n");
    return 1;
  }

  for (int i = 0; i < g_n; i++) {
    struct sess* s = &S[i];
    s->i = i;
    struct st20p_rx_ops r;
    memset(&r, 0, sizeof(r));
    r.name = "rx";
    r.priv = s;
    r.port.num_port = 1;
    memcpy(r.port.ip_addr[0], ip_tx, 4);
    snprintf(r.port.port[0], MTL_PORT_MAX_LEN, "%s", rx_port);
    r.port.udp_port[0] = 20000 + 2 * i;
    r.port.payload_type = 112;
    r.width = W;
    r.height = H;
    r.fps = ST_FPS_P59_94;
    r.transport_fmt = ST20_FMT_YUV_422_10BIT;
    r.output_fmt = g_mode == M_RX ? ST_FRAME_FMT_YUV422PLANAR10LE
                                  : ST_FRAME_FMT_YUV422RFC4175PG2BE10;
    r.flags = g_mode == M_RX ? ST20P_RX_FLAG_PKT_CONVERT : 0;
    if (g_rx_no_nt) r.flags |= ST20P_RX_FLAG_DISABLE_NT_CONVERT;
    r.framebuff_cnt = 3;
    s->rx = st20p_rx_create(mt, &r);
    if (!s->rx) {
      printf("st20p_rx_create %d fail\n", i);
      return 1;
    }

    struct st20p_tx_ops t;
    memset(&t, 0, sizeof(t));
    t.name = "tx";
    t.priv = s;
    t.port.num_port = 1;
    memcpy(t.port.dip_addr[0], ip_rx, 4);
    snprintf(t.port.port[0], MTL_PORT_MAX_LEN, "%s", tx_port);
    t.port.udp_port[0] = 20000 + 2 * i;
    t.port.payload_type = 112;
    t.width = W;
    t.height = H;
    t.fps = ST_FPS_P59_94;
    t.transport_fmt = ST20_FMT_YUV_422_10BIT;
    t.transport_pacing = ST21_PACING_NARROW;
    t.input_fmt = g_mode == M_TX_FULL ? ST_FRAME_FMT_YUV422PLANAR10LE
                                      : ST_FRAME_FMT_YUV422RFC4175PG2BE10;
    t.flags = g_mode == M_RX ? 0 : ST20P_TX_FLAG_BLOCK_GET;
    if (g_mode == M_TX_FULL) t.flags |= ST20P_TX_FLAG_EXT_FRAME;
    if (g_mode == M_TX_NT_OFF) t.flags |= ST20P_TX_FLAG_DISABLE_NT_CONVERT;
    t.framebuff_cnt = 3;
    s->tx = st20p_tx_create(mt, &t);
    if (!s->tx) {
      printf("st20p_tx_create %d fail\n", i);
      return 1;
    }
  }

  char rx_sch[128] = "", tx_sch[128] = "";
  for (int i = 0; i < g_n; i++) {
    snprintf(rx_sch + strlen(rx_sch), sizeof(rx_sch) - strlen(rx_sch), "%s%d",
             i ? " " : "", st20p_rx_get_sch_idx(S[i].rx));
    snprintf(tx_sch + strlen(tx_sch), sizeof(tx_sch) - strlen(tx_sch), "%s%d",
             i ? " " : "", st20p_tx_get_sch_idx(S[i].tx));
  }
  const char* what[] = {
      "app renders the WHOLE frame (8.3 MB), then st20p_tx_put_ext_frame() converts it",
      "app renders 8-line blocks (60 KiB) and converts each itself, ordinary stores",
      "app renders 8-line blocks (60 KiB), st20p_tx_convert_block() (NEW) converts each",
      "static TX -> st20p RX, ST20P_RX_FLAG_PKT_CONVERT to yuv422p10le",
      "app renders 8-line blocks, st20p_tx_convert_block() + "
      "ST20P_TX_FLAG_DISABLE_NT_CONVERT"};
  printf("[%s][%s] test   : %d x 1080p59.94: %s\n", g_label, mode_name[g_mode], g_n,
         what[g_mode]);
  printf("[%s][%s] sched  : TX sessions on sch [%s], RX sessions on sch [%s]\n", g_label,
         mode_name[g_mode], tx_sch, rx_sch);

  atomic_store(&g_active, g_ramp_step_s > 0 ? g_ramp_start : g_n);
  mtl_start(mt);
  if (g_mode == M_RX)
    pthread_create(&g_tx_app, NULL, tx_static_app, NULL);
  else
    for (int i = 0; i < g_n; i++) pthread_create(&S[i].app, NULL, tx_app, &S[i]);
  pthread_create(&g_rx_app, NULL, rx_app, NULL);
  sleep(4); /* warm up: ARP, first frames */
  if (g_mode != M_RX)
    for (int i = 0; i < g_n; i++) pthread_getcpuclockid(S[i].app, &S[i].app_clk);

  { /* TSC MHz, for the rdtsc split of the app time */
    uint64_t a = now_ns(), c = __rdtsc();
    usleep(200000);
    g_tsc_mhz = (double)(__rdtsc() - c) / ((double)(now_ns() - a) / 1000.0);
  }
  FILE* csv = fopen(csv_path, "w");
  fprintf(csv, "# tsc_mhz: %.1f\n# rx_no_nt: %d\n# quota: %d\n", g_tsc_mhz, g_rx_no_nt,
          g_quota);
  fprintf(csv, "# label: %s\n# mode: %s\n# sessions: %d\n# libmtl: %s\n# version: %s\n",
          g_label, mode_name[g_mode], g_n, dli.dli_fname, mtl_version());
  fprintf(csv, "# rx_sch: %s\n# tx_sch: %s\n# pid: %d\n# what: %s\n", rx_sch, tx_sch,
          getpid(), what[g_mode]);
  fprintf(csv,
          "t_s,tx_frames,rx_frames,app_cpu_ns,ok,bad,incomplete,err,sch_loop_ns,render_"
          "cyc,conv_cyc,active\n");
  printf("READY %d\n", getpid()); /* the run script starts perf here */

  uint64_t t0 = now_ns();
  uint64_t last_tx = 0, last_rx = 0, last_cpu = 0, last_rcy = 0, last_ccy = 0;
  for (int i = 0; i < g_n; i++) { /* the baseline at t = 0 */
    last_rcy += atomic_load(&S[i].render_cyc);
    last_ccy += atomic_load(&S[i].conv_cyc);
    last_tx += atomic_load(&S[i].tx_frames);
    last_rx += atomic_load(&S[i].rx_frames);
    if (g_mode != M_RX) {
      struct timespec ts;
      clock_gettime(S[i].app_clk, &ts);
      last_cpu += (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
    }
  }
  int first_rx_sch = st20p_rx_get_sch_idx(S[0].rx);
  for (int step = 1;; step++) {
    while (now_ns() < t0 + (uint64_t)step * 1000000000ull) usleep(2000);
    double t = (double)(now_ns() - t0) / 1e9;
    uint64_t tx = 0, rx = 0, cpu = 0, rcy = 0, ccy = 0;
    for (int i = 0; i < g_n; i++) {
      rcy += atomic_load(&S[i].render_cyc);
      ccy += atomic_load(&S[i].conv_cyc);
      tx += atomic_load(&S[i].tx_frames);
      rx += atomic_load(&S[i].rx_frames);
      if (g_mode != M_RX) {
        struct timespec ts;
        clock_gettime(S[i].app_clk, &ts);
        cpu += (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
      }
    }
    if (g_ramp_step_s > 0) {
      int a = g_ramp_start + (int)(t / g_ramp_step_s);
      if (a > g_n) a = g_n;
      if (a != atomic_load(&g_active)) atomic_store(&g_active, a);
    }
    uint64_t loop = atomic_load(&g_sch_loop_ns[first_rx_sch]);
    fprintf(csv,
            "%.3f,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
            ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%d\n",
            t, tx, rx, cpu, atomic_load(&g_ok), atomic_load(&g_bad),
            atomic_load(&g_incomplete), atomic_load(&g_err), loop, rcy, ccy,
            atomic_load(&g_active));
    fflush(csv);
    double dtx = tx - last_tx, drx = rx - last_rx;
    if (step > 1 || 1) {
      if (g_mode == M_RX)
        printf(
            "[%s][%s] t=%4.0f s | TX %6.1f fps | RX %6.1f fps (%2d x 59.94 = %6.1f) | "
            "RX sch %d avg loop %" PRIu64 " ns | content ok %" PRIu64 " bad %" PRIu64
            "\n",
            g_label, mode_name[g_mode], t, dtx, drx, atomic_load(&g_active),
            atomic_load(&g_active) * 59.94, first_rx_sch, loop, atomic_load(&g_ok),
            atomic_load(&g_bad));
      else
        printf(
            "[%s][%s] t=%4.0f s | app CPU %6.0f us/frame (render %5.0f + convert %5.0f) "
            "| "
            "TX %5.1f fps | RX %5.1f fps | content ok %" PRIu64 " bad %" PRIu64 "\n",
            g_label, mode_name[g_mode], t,
            dtx > 0 ? (double)(cpu - last_cpu) / 1000.0 / dtx : 0,
            dtx > 0 ? (double)(rcy - last_rcy) / g_tsc_mhz / dtx : 0,
            dtx > 0 ? (double)(ccy - last_ccy) / g_tsc_mhz / dtx : 0, dtx, drx,
            atomic_load(&g_ok), atomic_load(&g_bad));
    }
    last_tx = tx;
    last_rx = rx;
    last_cpu = cpu;
    last_rcy = rcy;
    last_ccy = ccy;
    if (t >= duration_s) break;
  }
  fclose(csv);
  atomic_store(&g_stop, 1);
  printf("[%s][%s] RESULT: content checks ok %" PRIu64 " bad %" PRIu64
         ", incomplete %" PRIu64 ", errors %" PRIu64 "\n",
         g_label, mode_name[g_mode], atomic_load(&g_ok), atomic_load(&g_bad),
         atomic_load(&g_incomplete), atomic_load(&g_err));
  fflush(stdout);
  /* the TX app threads may wait in a blocking get_frame; mtl_stop wakes them */
  mtl_stop(mt);
  _exit(atomic_load(&g_bad) ? 4 : 0); /* skip the free path: not what we look at */
}
