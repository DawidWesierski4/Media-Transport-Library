/* PR #1946 demo: an RX video callback that calls a control API on its OWN session.
 *
 * 2 TX st20 sessions (port 0) -> 2 RX st20 sessions (port 1), VF to VF.
 * RX A and RX B share ONE RX scheduler (MTL_FLAG_RX_SEPARATE_VIDEO_LCORE keeps TX
 * on another one). At --trigger seconds, the next frame callback of RX A calls
 * --call {update|free|stats} on RX A itself, i.e. on the scheduler thread, while
 * the tasklet holds RX A's spinlock.
 *
 *   without PR: the call spins on that spinlock for ever -> the RX scheduler stops
 *               -> RX A AND RX B get 0 fps. TX keeps sending (other scheduler).
 *   with PR:    the call returns -EBUSY at once -> nothing stops.
 *
 * Every 100 ms the main thread writes the frame counters to the CSV (--csv).
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <getopt.h>
#include <inttypes.h>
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
#define UDP_A 20000
#define UDP_B 20002

enum call_kind { CALL_UPDATE, CALL_FREE, CALL_STATS };
static const char* call_name[] = {"st20_rx_update_source", "st20_rx_free",
                                  "st20_rx_get_session_stats"};
static const char* call_arg[] = {"update", "free", "stats"};

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

static uint64_t g_t0;
static double tsec(uint64_t ns) {
  return (double)(ns - g_t0) / 1e9;
}

/* ---- the trigger, shared by the main thread and the RX callback ---- */
static enum call_kind g_kind = CALL_UPDATE;
static atomic_int g_armed;      /* 1: main thread asks; 2: callback took it */
static atomic_int g_call_state; /* 0 not called, 1 inside the call, 2 returned */
static atomic_int g_call_ret;
static _Atomic uint64_t g_call_t0, g_call_t1;
static struct st_rx_source_info g_src_a;

/* ---- RX ---- */
struct rx_ctx {
  const char* name;
  st20_rx_handle h;
  bool caller;
  _Atomic uint64_t frames;
};

static int rx_frame_ready(void* priv, void* frame, struct st20_rx_frame_meta* meta) {
  struct rx_ctx* c = priv;
  (void)meta;
  atomic_fetch_add(&c->frames, 1);

  int expect = 1;
  if (c->caller && atomic_compare_exchange_strong(&g_armed, &expect, 2)) {
    /* we are on the RX scheduler thread, inside rvs_pkt_rx_tasklet_handler(),
     * and that tasklet holds mgr->mutex[idx] of THIS session right now */
    struct st20_rx_user_stats st;
    int ret = -1;
    atomic_store(&g_call_t0, now_ns());
    atomic_store(&g_call_state, 1);
    switch (g_kind) {
      case CALL_UPDATE:
        ret = st20_rx_update_source(c->h, &g_src_a);
        break;
      case CALL_FREE:
        ret = st20_rx_free(c->h);
        break;
      case CALL_STATS:
        ret = st20_rx_get_session_stats(c->h, &st);
        break;
    }
    atomic_store(&g_call_t1, now_ns());
    atomic_store(&g_call_ret, ret);
    atomic_store(&g_call_state, 2);
    if (g_kind == CALL_FREE && ret == 0) {
      c->h = NULL; /* freed for real: the frame is gone with it */
      return 0;
    }
  }
  st20_rx_put_framebuff(c->h, frame);
  return 0;
}

/* ---- TX: send frame after frame, content does not matter ---- */
struct tx_ctx {
  st20_tx_handle h;
  _Atomic uint64_t frames;
  atomic_int busy[FB_CNT];
  uint16_t next;
};

static int tx_next_frame(void* priv, uint16_t* idx, struct st20_tx_frame_meta* meta) {
  struct tx_ctx* c = priv;
  (void)meta;
  for (int i = 0; i < FB_CNT; i++) {
    uint16_t f = (c->next + i) % FB_CNT;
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
  atomic_fetch_add(&c->frames, 1);
  return 0;
}

static const char* errname(int ret) {
  static char b[32];
  if (ret == -EBUSY) return "-EBUSY";
  if (ret == 0) return "0 (success)";
  snprintf(b, sizeof(b), "%d", ret);
  return b;
}

int main(int argc, char** argv) {
  const char *tx_port = "0000:4b:01.0", *rx_port = "0000:4b:01.1";
  const char *label = "?", *csv_path = "run.csv", *lcores = NULL;
  double trigger_s = 5.0, duration_s = 15.0;

  static struct option lo[] = {
      {"tx", 1, 0, 't'},       {"rx", 1, 0, 'r'},     {"call", 1, 0, 'c'},
      {"label", 1, 0, 'l'},    {"csv", 1, 0, 'o'},    {"trigger", 1, 0, 'g'},
      {"duration", 1, 0, 'd'}, {"lcores", 1, 0, 'L'}, {0, 0, 0, 0}};
  int o;
  while ((o = getopt_long(argc, argv, "", lo, NULL)) != -1) {
    switch (o) {
      case 't':
        tx_port = optarg;
        break;
      case 'r':
        rx_port = optarg;
        break;
      case 'l':
        label = optarg;
        break;
      case 'o':
        csv_path = optarg;
        break;
      case 'g':
        trigger_s = atof(optarg);
        break;
      case 'd':
        duration_s = atof(optarg);
        break;
      case 'L':
        lcores = optarg;
        break;
      case 'c':
        for (int i = 0; i < 3; i++)
          if (!strcmp(optarg, call_arg[i])) g_kind = i;
        break;
      default:
        return 1;
    }
  }

  /* proof: which libmtl.so did we load, and from which commit */
  setvbuf(stdout, NULL, _IOLBF, 0);
  Dl_info dli;
  dladdr((void*)mtl_version(), &dli); /* a static buffer inside libmtl.so */
  printf("[%s] libmtl : %s\n", label, dli.dli_fname);
  printf("[%s] version: %s\n", label, mtl_version());
  printf("[%s] test   : RX A's own frame callback calls %s(RX A) at t=%.1f s\n", label,
         call_name[g_kind], trigger_s);

  struct mtl_init_params p;
  memset(&p, 0, sizeof(p));
  p.num_ports = 2;
  snprintf(p.port[0], MTL_PORT_MAX_LEN, "%s", tx_port);
  snprintf(p.port[1], MTL_PORT_MAX_LEN, "%s", rx_port);
  uint8_t ip_tx[4] = {192, 168, 46, 1}, ip_rx[4] = {192, 168, 46, 2};
  memcpy(p.sip_addr[0], ip_tx, 4);
  memcpy(p.sip_addr[1], ip_rx, 4);
  for (int i = 0; i < 2; i++) {
    p.pmd[i] = MTL_PMD_DPDK_USER;
    p.tx_queues_cnt[i] = 2;
    p.rx_queues_cnt[i] = 2;
  }
  p.flags = MTL_FLAG_BIND_NUMA | MTL_FLAG_RX_SEPARATE_VIDEO_LCORE;
  p.log_level = MTL_LOG_LEVEL_WARNING; /* keep the lib quiet; its -EBUSY warn shows */
  p.pacing = ST21_TX_PACING_WAY_TSC;
  p.lcores = (char*)lcores;

  mtl_handle mt = mtl_init(&p);
  if (!mt) {
    fprintf(stderr, "mtl_init fail\n");
    return 1;
  }

  /* RX A (the caller) and RX B (an innocent peer) */
  static struct rx_ctx rx[2] = {{.name = "RX A", .caller = true},
                                {.name = "RX B", .caller = false}};
  uint16_t rx_udp[2] = {UDP_A, UDP_B};
  for (int i = 0; i < 2; i++) {
    struct st20_rx_ops ops;
    memset(&ops, 0, sizeof(ops));
    ops.name = rx[i].name;
    ops.priv = &rx[i];
    ops.num_port = 1;
    memcpy(ops.ip_addr[0], ip_tx, 4);
    snprintf(ops.port[0], MTL_PORT_MAX_LEN, "%s", rx_port);
    ops.udp_port[0] = rx_udp[i];
    ops.type = ST20_TYPE_FRAME_LEVEL;
    ops.width = W;
    ops.height = H;
    ops.fps = ST_FPS_P59_94;
    ops.fmt = ST20_FMT_YUV_422_10BIT;
    ops.payload_type = 112;
    ops.framebuff_cnt = FB_CNT;
    ops.notify_frame_ready = rx_frame_ready;
    rx[i].h = st20_rx_create(mt, &ops);
    if (!rx[i].h) {
      fprintf(stderr, "st20_rx_create %d fail\n", i);
      return 1;
    }
  }
  memcpy(g_src_a.ip_addr[0], ip_tx, 4); /* "re-source" RX A to the same source */
  g_src_a.udp_port[0] = UDP_A;

  static struct tx_ctx tx[2];
  for (int i = 0; i < 2; i++) {
    struct st20_tx_ops ops;
    memset(&ops, 0, sizeof(ops));
    ops.name = i ? "TX B" : "TX A";
    ops.priv = &tx[i];
    ops.num_port = 1;
    memcpy(ops.dip_addr[0], ip_rx, 4);
    snprintf(ops.port[0], MTL_PORT_MAX_LEN, "%s", tx_port);
    ops.udp_port[0] = rx_udp[i];
    ops.pacing = ST21_PACING_NARROW;
    ops.type = ST20_TYPE_FRAME_LEVEL;
    ops.width = W;
    ops.height = H;
    ops.fps = ST_FPS_P59_94;
    ops.fmt = ST20_FMT_YUV_422_10BIT;
    ops.payload_type = 112;
    ops.framebuff_cnt = FB_CNT;
    ops.get_next_frame = tx_next_frame;
    ops.notify_frame_done = tx_frame_done;
    tx[i].h = st20_tx_create(mt, &ops);
    if (!tx[i].h) {
      fprintf(stderr, "st20_tx_create %d fail\n", i);
      return 1;
    }
  }

  int sch_a = st20_rx_get_sch_idx(rx[0].h), sch_b = st20_rx_get_sch_idx(rx[1].h);
  int sch_tx = st20_tx_get_sch_idx(tx[0].h);
  printf("[%s] sched  : RX A on sch %d, RX B on sch %d (same: %s), TX on sch %d\n", label,
         sch_a, sch_b, sch_a == sch_b ? "yes" : "NO", sch_tx);

  FILE* csv = fopen(csv_path, "w");
  fprintf(csv, "# label: %s\n# call: %s\n# libmtl: %s\n# version: %s\n", label,
          call_name[g_kind], dli.dli_fname, mtl_version());
  fprintf(csv, "# sch_rx_a: %d\n# sch_rx_b: %d\n# sch_tx: %d\n# trigger_s: %.3f\n", sch_a,
          sch_b, sch_tx, trigger_s);

  mtl_start(mt);
  g_t0 = now_ns();
  printf("[%s] t=0.0 s: started, 2 x 1080p59.94 TX -> RX\n", label);

  /* sample every 100 ms */
  fprintf(csv, "t_s,rx_a,rx_b,tx,call_state\n");
  bool printed_ret = false;
  uint64_t last_a = 0, last_b = 0, last_tx = 0;
  double last_print = 0;
  for (int step = 0;; step++) {
    uint64_t target = g_t0 + (uint64_t)(step * 100000000ull);
    while (now_ns() < target) usleep(1000);
    double t = tsec(now_ns());
    if (t > duration_s) break;

    if (t >= trigger_s && atomic_load(&g_armed) == 0) {
      atomic_store(&g_armed, 1);
      printf("[%s] t=%.2f s: ARM -> the next frame callback of RX A calls %s(RX A)\n",
             label, t, call_name[g_kind]);
    }
    int cs = atomic_load(&g_call_state);
    if (cs == 2 && !printed_ret) {
      printed_ret = true;
      printf("[%s] t=%.2f s: %s() in the callback RETURNED %s after %.1f us\n", label,
             tsec(g_call_t0), call_name[g_kind], errname(atomic_load(&g_call_ret)),
             (double)(g_call_t1 - g_call_t0) / 1000.0);
    }

    uint64_t a = atomic_load(&rx[0].frames), b = atomic_load(&rx[1].frames);
    uint64_t txf = atomic_load(&tx[0].frames) + atomic_load(&tx[1].frames);
    fprintf(csv, "%.3f,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%d\n", t, a, b, txf, cs);

    if (t - last_print >= 0.999) {
      double dt = t - last_print;
      char call[96] = "";
      if (cs == 1)
        snprintf(call, sizeof(call), " | %s() STILL BLOCKED for %.1f s",
                 call_name[g_kind], tsec(now_ns()) - tsec(g_call_t0));
      else if (cs == 2)
        snprintf(call, sizeof(call), " | call returned %s",
                 errname(atomic_load(&g_call_ret)));
      printf(
          "[%s] t=%5.1f s | RX A (caller) %5.1f fps | RX B (peer) %5.1f fps | TX %5.1f "
          "fps%s\n",
          label, t, (a - last_a) / dt, (b - last_b) / dt, (txf - last_tx) / dt / 2, call);
      last_a = a;
      last_b = b;
      last_tx = txf;
      last_print = t;
    }
  }

  int cs = atomic_load(&g_call_state);
  uint64_t fa = atomic_load(&rx[0].frames), fb = atomic_load(&rx[1].frames);
  if (cs == 1) {
    double blocked = tsec(now_ns()) - tsec(g_call_t0);
    fprintf(csv, "# result: DEADLOCK\n# blocked_s: %.3f\n# call_t_s: %.3f\n", blocked,
            tsec(g_call_t0));
    fclose(csv);
    printf("[%s] RESULT: DEADLOCK. %s() never returned (blocked %.1f s).\n", label,
           call_name[g_kind], blocked);
    printf(
        "[%s]         The RX scheduler spins in the callback: RX A and RX B are dead.\n",
        label);
    printf("[%s]         mtl_stop() would hang too, so the demo calls _exit().\n", label);
    fflush(stdout);
    _exit(3);
  }

  fprintf(csv, "# result: %s\n# call_us: %.1f\n# call_t_s: %.3f\n",
          errname(atomic_load(&g_call_ret)), (double)(g_call_t1 - g_call_t0) / 1000.0,
          tsec(g_call_t0));
  printf("[%s] RESULT: the call returned %s, RX A got %" PRIu64 " and RX B %" PRIu64
         " frames.\n",
         label, errname(atomic_load(&g_call_ret)), fa, fb);

  /* the right way: the same calls from a thread that is not the scheduler */
  struct st20_rx_user_stats st;
  int r1 = st20_rx_get_session_stats(rx[0].h, &st);
  int r2 = st20_rx_update_source(rx[0].h, &g_src_a);
  printf("[%s] from the main thread: get_session_stats=%s, update_source=%s\n", label,
         errname(r1), errname(r2));
  fprintf(csv, "# main_stats: %d\n# main_update: %d\n", r1, r2);

  mtl_stop(mt);
  for (int i = 0; i < 2; i++) st20_tx_free(tx[i].h);
  for (int i = 0; i < 2; i++) {
    if (!rx[i].h) continue;
    int r = st20_rx_free(rx[i].h);
    printf("[%s] from the main thread: st20_rx_free(%s)=%s\n", label, rx[i].name,
           errname(r));
  }
  mtl_uninit(mt);
  fclose(csv);
  return 0;
}
