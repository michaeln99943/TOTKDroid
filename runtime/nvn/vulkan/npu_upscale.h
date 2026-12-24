// Video > Upscaler "NPU 2x (Odin)" (UPSCALE_NPU2X, Android, built with TOTK_NPU): the 3D scene upscaled 2x by
// QuickSRNet Small on the Hexagon NPU (QNN HTP, vulkan/npu/), a frame or two behind the rest of the image; Snapdragon
// GSR 1 whenever the NPU has no result (not switched on, QNN files missing, size change, first frames).
#pragma once
#include <stdbool.h>

// From Java (NeuralScaleNpu, via platform/android.c nativeNpuPaths) once the NPU is switched on and the QNN files and
// the model are in app storage; "" / NULL: none (the game ended, or switching on failed).
void npu_upscale_set_paths(const char *qnn_dir, const char *wpack);
// platform/android.c: asks Java to switch the NPU on (NeuralScaleNpu.request; once per run, returns at once).
void android_npu_request(void);

#ifdef VK_VERSION_1_0
// exec.c scene_upscale_npu, once a frame on the render thread with the scene's size and this frame's submission
// (vk_pending_seq). *in_buf: copy the scene (RGBA8, w x h, tightly packed) into it this frame (VK_NULL_HANDLE: skip).
// True: *out_buf holds the newest result (*out_w x *out_h, *out_c = 4: RGBA8, 3: tightly packed RGB8) to upload and
// draw, and, when *game_off is not 0, at that offset the scene copy it was made from (RGBA8, w x h: the glitter
// guard's); false: draw GSR 1.
bool npu_upscale_frame(uint32_t w, uint32_t h, uint64_t seq, VkBuffer *in_buf, VkBuffer *out_buf, uint32_t *out_w,
                       uint32_t *out_h, uint32_t *out_c, uint64_t *game_off);
#endif
