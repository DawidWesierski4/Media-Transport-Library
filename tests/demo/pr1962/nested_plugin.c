/* PR #1962 deadlock demo: a wrapper plugin whose create_fn loads a helper plugin. */
#include <stdio.h>
#include <stdlib.h>

#include "st_pipeline_api.h"

static int token;

st_plugin_priv st_plugin_create(mtl_handle mt) {
  const char* inner = getenv("DEMO_INNER_PLUGIN");
  printf("[NESTED] create_fn: st_plugin_register(%s) from inside create_fn ...\n", inner);
  fflush(stdout);
  int ret = st_plugin_register(mt, inner);
  printf("[NESTED] create_fn: inner st_plugin_register = %d\n", ret);
  fflush(stdout);
  return &token;
}

int st_plugin_free(st_plugin_priv handle) {
  (void)handle;
  return 0;
}

int st_plugin_get_meta(struct st_plugin_meta* meta) {
  meta->version = ST_PLUGIN_VERSION_V1;
  meta->magic = ST_PLUGIN_VERSION_V1_MAGIC;
  return 0;
}
