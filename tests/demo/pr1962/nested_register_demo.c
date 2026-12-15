/* PR #1962 deadlock demo: the app registers the wrapper plugin of nested_plugin.c. */
#include <stdio.h>
#include <string.h>

#include "st_pipeline_api.h"

int main(int argc, char** argv) {
  struct mtl_init_params p;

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
  if (!mt) return 1;

  printf("[DEMO] st_plugin_register(%s) ...\n", argv[1]);
  fflush(stdout);
  int ret = st_plugin_register(mt, argv[1]);
  printf("[DEMO] st_plugin_register = %d, plugins loaded %d\n", ret, st_get_plugins_nb(mt));
  fflush(stdout);
  mtl_uninit(mt);
  printf("[DEMO] clean exit\n");
  return 0;
}
