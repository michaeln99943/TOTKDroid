// "NPU double check": the Odin 3's NPU gives a few small wrong spots in every picture, in new places each run, even for
// the same input. The same frame is run twice; where the two results differ, the pixel nearer the plainly enlarged game
// picture is kept, limited to the range of the 3x3 game pixels around it (as the glitter guard). Pixels both runs agree
// on - nearly all - stay as they are.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#define NPU_DOUBLE_TOL 2  // (levels the two may differ by)

static inline int npu_clampi(int v, int hi) { return v < 0 ? 0 : v > hi ? hi : v; }

// One pixel. game: RGBA8, w x h, tightly packed. The picture is ow x oh with c channels.
static inline void npu_double_px(uint8_t *dst, const uint8_t *a, const uint8_t *b, const uint8_t *game, int w, int h,
                                 int ow, int oh, int c, int x, int y) {
    int d = 0;
    for (int k = 0; k < 3; k++) { int e = a[k] > b[k] ? a[k] - b[k] : b[k] - a[k]; if (e > d) d = e; }
    if (d <= NPU_DOUBLE_TOL) { memcpy(dst, a, (size_t)c); return; }
    float px = (x + 0.5f) * w / ow, py = (y + 0.5f) * h / oh;
    float fx = px - 0.5f, fy = py - 0.5f;
    int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    fx -= x0; fy -= y0;
    const uint8_t *p[4];
    for (int i = 0; i < 4; i++)
        p[i] = game + ((size_t)npu_clampi(y0 + (i >> 1), h - 1) * w + npu_clampi(x0 + (i & 1), w - 1)) * 4;
    float ea = 0, eb = 0;
    for (int k = 0; k < 3; k++) {
        float g = (p[0][k] * (1 - fx) + p[1][k] * fx) * (1 - fy) + (p[2][k] * (1 - fx) + p[3][k] * fx) * fy;
        ea += fabsf(a[k] - g);
        eb += fabsf(b[k] - g);
    }
    const uint8_t *s = eb < ea ? b : a;
    int gx = (int)px, gy = (int)py;
    for (int k = 0; k < 3; k++) {
        int lo = 255, hi = 0;
        for (int j = -1; j <= 1; j++)
            for (int i = -1; i <= 1; i++) {
                int v = game[((size_t)npu_clampi(gy + j, h - 1) * w + npu_clampi(gx + i, w - 1)) * 4 + k];
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
        float m = 4.0f + 0.1f * (hi - lo), v = s[k];
        if (v < lo - m) v = lo - m;
        if (v > hi + m) v = hi + m;
        dst[k] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f);
    }
    if (c == 4) dst[3] = s[3];
}

// Row y of the picture (ow pixels, c = 3 or 4 channels) from the two runs' rows a and b. dst is only written, in order.
static inline void npu_double_row(uint8_t *dst, const uint8_t *a, const uint8_t *b, const uint8_t *game, int w, int h,
                                  int ow, int oh, int c, int y) {
    int x = 0;
#if defined(__ARM_NEON)
    for (; x + 16 <= ow; x += 16) {  // (16 pixels at a time: 48 or 64 bytes)
        const uint8_t *pa = a + x * c, *pb = b + x * c;
        uint8x16_t a0 = vld1q_u8(pa), a1 = vld1q_u8(pa + 16), a2 = vld1q_u8(pa + 32);
        uint8x16_t d = vmaxq_u8(vmaxq_u8(vabdq_u8(a0, vld1q_u8(pb)), vabdq_u8(a1, vld1q_u8(pb + 16))),
                                vabdq_u8(a2, vld1q_u8(pb + 32)));
        uint8x16_t a3 = a2;
        if (c == 4) { a3 = vld1q_u8(pa + 48); d = vmaxq_u8(d, vabdq_u8(a3, vld1q_u8(pb + 48))); }
        if (vmaxvq_u8(d) <= NPU_DOUBLE_TOL) {
            uint8_t *q = dst + x * c;
            vst1q_u8(q, a0); vst1q_u8(q + 16, a1); vst1q_u8(q + 32, a2);
            if (c == 4) vst1q_u8(q + 48, a3);
        } else
            for (int i = x; i < x + 16; i++) npu_double_px(dst + i * c, a + i * c, b + i * c, game, w, h, ow, oh, c, i, y);
    }
#endif
    for (; x < ow; x++) npu_double_px(dst + x * c, a + x * c, b + x * c, game, w, h, ow, oh, c, x, y);
}
