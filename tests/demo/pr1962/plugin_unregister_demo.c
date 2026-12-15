/* PR #1962 local demo (no code quality, not for upstream).
 * Load the sample ST22 plugin, open an st22p TX session that uses its encoder on
 * kernel:lo, then call st_plugin_unregister() while the session is still sending. */
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "st_pipeline_api.h"

#define DEMO(...)                  \
  do {                             \
    printf("[DEMO] " __VA_ARGS__); \
    printf("\n");                  \
    fflush(stdout);                \
  } while (0)

static atomic_int frames_done;
static atomic_bool stop;

static int on_frame_done(void* priv, struct st_frame* frame) {
  (void)priv;
  (void)frame;
  atomic_fetch_add(&frames_done, 1);
  return 0;
}

static void* feeder(void* arg) {
  st22p_tx_handle tx = arg;
  while (!atomic_load(&stop)) {
    struct st_frame* f = st22p_tx_get_frame(tx);
    if (!f) continue;
    st22p_tx_put_frame(tx, f);
  }
  return NULL;
}

int main(int argc, char** argv) {
  const char* plugin = argc > 1 ? argv[1] : "./libst_plugin_st22_sample.so";
  struct mtl_init_params p;
  int ret;

  memset(&p, 0, sizeof(p));
  p.num_ports = 1;
  p.pmd[MTL_PORT_P] = MTL_PMD_KERNEL_SOCKET;
  snprintf(p.port[MTL_PORT_P], MTL_PORT_MAX_LEN, "kernel:lo");
  p.sip_addr[MTL_PORT_P][0] = 127;
  p.sip_addr[MTL_PORT_P][3] = 1;
  p.tx_queues_cnt[MTL_PORT_P] = 1;
  p.rx_queues_cnt[MTL_PORT_P] = 1;
  p.flags = MTL_FLAG_DEV_AUTO_START_STOP;
  p.log_level = MTL_LOG_LEVEL_INFO;

  mtl_handle mt = mtl_init(&p);
  if (!mt) {
    DEMO("mtl_init failed");
    return 1;
  }

  ret = st_plugin_register(mt, plugin);
  DEMO("1. st_plugin_register(%s) = %d", plugin, ret);
  if (ret < 0) return 1;
  /* where the plugin code is mapped, to match the crash address on main */
  FILE* maps = fopen("/proc/self/maps", "r");
  char line[512];
  while (maps && fgets(line, sizeof(line), maps))
    if (strstr(line, "libst_plugin_st22_sample") && strstr(line, "r-xp"))
      DEMO("1. plugin code mapped at %.*s", (int)strcspn(line, " "), line);
  if (maps) fclose(maps);

  struct st22p_tx_ops ops;
  memset(&ops, 0, sizeof(ops));
  ops.name = "demo_st22p_tx";
  ops.port.num_port = 1;
  snprintf(ops.port.port[MTL_SESSION_PORT_P], MTL_PORT_MAX_LEN, "kernel:lo");
  ops.port.dip_addr[MTL_SESSION_PORT_P][0] = 127;
  ops.port.dip_addr[MTL_SESSION_PORT_P][3] = 1;
  ops.port.udp_port[MTL_SESSION_PORT_P] = 20000;
  ops.port.payload_type = 114;
  ops.width = 640;
  ops.height = 360;
  ops.fps = ST_FPS_P25;
  ops.input_fmt = ST_FRAME_FMT_YUV422PLANAR10LE;
  ops.pack_type = ST22_PACK_CODESTREAM;
  ops.codec = ST22_CODEC_JPEGXS;
  ops.device = ST_PLUGIN_DEVICE_AUTO;
  ops.quality = ST22_QUALITY_MODE_SPEED;
  ops.codec_thread_cnt = 1;
  ops.codestream_size = (size_t)ops.width * ops.height * 3 / 8;
  ops.framebuff_cnt = 3;
  ops.flags = ST22P_TX_FLAG_BLOCK_GET;
  ops.notify_frame_done = on_frame_done;

  st22p_tx_handle tx = st22p_tx_create(mt, &ops);
  DEMO("2. st22p_tx_create (encoder from the plugin) = %s", tx ? "ok" : "FAILED");
  if (!tx) return 1;

  pthread_t th;
  pthread_create(&th, NULL, feeder, tx);
  sleep(2);
  int before = atomic_load(&frames_done);
  DEMO("3. session runs: %d frames sent in 2 s", before);

  if (argc > 2 && !strcmp(argv[2], "control")) {
    DEMO("4. control run: no st_plugin_unregister() while the session is open");
  } else {
    DEMO("4. st_plugin_unregister() while the session is OPEN ...");
    ret = st_plugin_unregister(mt, plugin);
    DEMO("4. st_plugin_unregister = %d (%s)", ret, ret ? strerror(-ret) : "ok");
  }

  sleep(2);
  int after = atomic_load(&frames_done);
  DEMO("5. 2 s later: %d frames sent (+%d) -> session %s", after, after - before,
       after > before ? "STILL WORKS" : "STOPPED");

  atomic_store(&stop, true);
  pthread_join(th, NULL);
  ret = st22p_tx_free(tx);
  DEMO("6. st22p_tx_free = %d", ret);

  ret = st_plugin_unregister(mt, plugin);
  DEMO("7. st_plugin_unregister() with no session = %d (%s)", ret,
       ret ? strerror(-ret) : "ok");

  mtl_uninit(mt);
  DEMO("8. mtl_uninit done, clean exit");
  return 0;
}
