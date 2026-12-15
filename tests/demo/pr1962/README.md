# PR #1962 local demo: st_plugin_unregister with a session open

A local proof only, not for upstream, no code quality.

## What it does

`plugin_unregister_demo.c` uses only the public API, on `kernel:lo` (no NIC):

1. `mtl_init()`, then `st_plugin_register()` of the sample ST22 plugin
   (`plugins/sample/st22_plugin_sample.c`). The demo prints where the plugin code is mapped.
2. `st22p_tx_create()`: a 640x360 p25 JPEG XS session. Its encoder comes from that plugin,
   and the plugin runs one encode thread for the session.
3. A feeder thread puts frames for 2 s.
4. `st_plugin_unregister()` while the session is open.
5. 2 s more of frames, then `st22p_tx_free()`, `st_plugin_unregister()` again, `mtl_uninit()`.

The control run (`control` argument) skips step 4.

`run_demo.sh` builds the PR parent (base, `8a741e0b`) and the PR (`06848aeb`), each in a
worktree with `-Dbuildtype=debug -Denable_asan=true`, builds the plugin and the app with
ASan against each, and runs all four cases from the build directory.
`mtl_init()` loads each plugin of `./kahawai.json`, and the tree root has one that loads
`/usr/local/lib64/libst_plugin_st22_sample.so`. The session then takes the encoder of that
copy, and the demo shows nothing.

```bash
./tests/demo/pr1962/run_demo.sh      # needs sudo; about 30 s with the builds made
```

## Result (4 runs of 4, same result)

| Case | base `8a741e0b` | PR `06848aeb` |
| --- | --- | --- |
| Unregister while the session is open | returns 0, then the process dies: `AddressSanitizer: SEGV`, pc inside the old plugin code mapping | returns `-16` (`-EBUSY`), error `has 1 devs in use`; the session sends 50 more frames in 2 s |
| Unregister after `st22p_tx_free()` | not reached | returns 0, clean `mtl_uninit()`, exit 0 |
| Control: no unregister while open | 0, exit 0 | 0, exit 0 |

From `logs/base.log`:

```text
[DEMO] 1. plugin code mapped at 7fb34a80c000-7fb34a80f000
[DEMO] 3. session runs: 50 frames sent in 2 s
[DEMO] 4. st_plugin_unregister() while the session is OPEN ...
MTL: ..., st_plugin_unregister, unregister .../base-build/libst_plugin_st22_sample.so at 0
MTL: ..., st22_encoder_unregister(0), unregister st22_encoder_sample
MTL: ..., Error: st22_encoder_unregister(0), st22_encoder_sample are busy with ref_cnt 1
st_plugin_free, succ with st22 sample plugin
[DEMO] 4. st_plugin_unregister = 0 (ok)
==3316418==ERROR: AddressSanitizer: SEGV on unknown address 0x7fb34a80c30e (pc 0x7fb34a80c30e ... T118)
==3316418==The signal is caused by a READ memory access.
### exit code 1
```

The pc `0x7fb34a80c30e` is in `7fb34a80c000-7fb34a80f000`, the code of the plugin. Main
freed the plugin, gave the `-EBUSY` of `st22_encoder_unregister()` no attention, and did
`dlclose()`. The encode thread of the plugin still ran and jumped into unmapped code.

From `logs/pr.log`:

```text
[DEMO] 3. session runs: 50 frames sent in 2 s
[DEMO] 4. st_plugin_unregister() while the session is OPEN ...
MTL: ..., Error: st_plugin_free, .../pr-build/libst_plugin_st22_sample.so has 1 devs in use
[DEMO] 4. st_plugin_unregister = -16 (Device or resource busy)
[DEMO] 5. 2 s later: 100 frames sent (+50) -> session STILL WORKS
[DEMO] 6. st22p_tx_free = 0
MTL: ..., st22_encoder_unregister(0), unregister st22_encoder_sample
st_plugin_free, succ with st22 sample plugin
[DEMO] 7. st_plugin_unregister() with no session = 0 (ok)
[DEMO] 8. mtl_uninit done, clean exit
### exit code 0
```

## Not from the PR

At teardown the sample plugin logs `encode_thread(0), no frame ready` 2 to 3 million times
in about 1 s, on base and on the PR, also in the control run. Its encode thread polls with
no wait while `st22p_tx_free()` stops the session. The logs drop these lines and give the
count.
