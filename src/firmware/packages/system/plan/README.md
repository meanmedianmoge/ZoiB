# PLAN

Reduce cable mixing work on patches with many connections.

**Experimental, optional, firmware 5.41 only.** Use the matching ZBASE
with ZCLEAR v1. An older ZBASE cannot supply the graph clear signal and
the loader will refuse PLAN. No saved patch or function ID changes are needed.

After booting the matching ZBASE, try `zoib install extras/plan.zpk` in RAM.
Reboot to remove it. Leave UNITY out when comparing the two optimizations.
For automatic loading, copy `plan.zpk` into `/ZOIB/` with the device off.
Remove it and restart to return to the stock cable pass.

PLAN compiles one step per destination plus one per cable in native order.
The table uses 8 KiB of package memory. The internal `steps` counter
is unavailable through `zoib metrics` in 2.6.2. Stock handles edits and gain
ramps, empty graphs and graphs over 1,024 steps. Rebuild attempts are
spaced about 41 ms apart. The optimization targets loaded patches.
Measure blank-patch overhead separately.

Adapted from [zevv’s PLAN](https://github.com/zevv/ZoiB/commit/8991474aa9).
ZoiB shares the existing ZBASE clear hook to preserve recent patch recall.

## Euroburo measurements

Median / peak grid DSP in percent, 128 samples per configuration on one
Euroburo with SRAM and POWF active. The grid meter holds recent peaks.
Fragments varied considerably. Its mean grid readings with UNITY and
PLAN were within 0.1 percentage points.

| Patch | SRAM + POWF | Add UNITY | Add PLAN |
| --- | ---: | ---: | ---: |
| Blank with panel modules | 7.8 / 8.0 | 7.8 / 8.0 | 8.1 / 8.2 |
| 1978 Plate V2 | 42.0 / 42.7 | 39.7 / 40.6 | 37.9 / 38.3 |
| Fragments | 67.7 / 73.0 | 66.3 / 69.0 | 65.0 / 68.6 |
