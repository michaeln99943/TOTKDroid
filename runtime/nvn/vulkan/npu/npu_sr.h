// In-app NPU super resolution: runs a small INT8 upscaling network (QuickSRNet 2x wpack)
// on the Hexagon NPU through the QNN HTP runtime in fsr4_qnn.c. The renderer reads the
// root window back as RGBA8, runs it here, and draws the 2x output.
// Input is RGBA8 top-down rows (W x H), output is RGBA8 top-down rows (2W x 2H).
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wl_npu_sr wl_npu_sr;

// Blocking (seconds on the first run: the graph is compiled and cached in <qnn_dir>/v81).
// Returns NULL on failure, see wl_npu_sr_last_error().
wl_npu_sr *wl_npu_sr_create(const char *qnn_dir, const char *wpack_path, int width, int height);
uint8_t *wl_npu_sr_input(wl_npu_sr *s);
const uint8_t *wl_npu_sr_output(wl_npu_sr *s);
int wl_npu_sr_run(wl_npu_sr *s, double *npu_ms);
void wl_npu_sr_destroy(wl_npu_sr *s);
const char *wl_npu_sr_last_error(void);

#ifdef __cplusplus
}
#endif
