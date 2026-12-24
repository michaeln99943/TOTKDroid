// In-app NPU super resolution, see npu_sr.h.
#include "npu_sr.h"
#include "fsr4_qnn.h"

#include <android/log.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NSR_TAG "WinlatorNpuSr"
#define NSR_LOGI(...) __android_log_print(ANDROID_LOG_INFO, NSR_TAG, __VA_ARGS__)
#define NSR_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, NSR_TAG, __VA_ARGS__)

#define NSR_MAX_WPACK_BYTES (1024u * 1024u)
#define NSR_MAX_WIDTH 1920
#define NSR_MAX_HEIGHT 1080
#define NSR_MIN_SIZE 16
#define NSR_PASS0_BYTES 1056u
#define NSR_MAGIC 0x314B505734525346ULL /* "FSR4WPK1" */

typedef struct __attribute__((packed)) {
    uint64_t magic;
    uint32_t version;
    uint32_t in_h, in_w, in_c;
    uint32_t out_h, out_w, out_c;
    uint32_t num_tensors, num_ops;
    uint32_t in_tid;
    float    s_in, s_out;
    uint32_t out_tid, payload_bytes;
} NsrHeader;

typedef struct __attribute__((packed)) {
    uint32_t id, kind;
    uint32_t dims[4];
    uint32_t rank;
    float    scale;
    int32_t  offset;
    uint32_t data_offset, data_size;
} NsrTensor;

typedef struct __attribute__((packed)) {
    uint32_t op_type;
    uint32_t in_ids[3];
    uint32_t num_ins, out_id;
    uint32_t p0, p1, p2, p3;
} NsrOp;

struct wl_npu_sr {
    wl_fsr4_qnn *q;
    int width, height, out_width, out_height, out_channels;
    uint64_t in_off, out_off;
    uint32_t in_bytes, out_bytes;
};

static char g_err[160] = "none";

static void nsr_err(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void nsr_err(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_err, sizeof g_err, fmt, ap);
    va_end(ap);
}

static double nsr_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static uint32_t nsr_fnv1a32(const uint8_t *p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static uint8_t *nsr_read_file(const char *path, size_t *out_sz) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *buf = (uint8_t *)malloc(NSR_MAX_WPACK_BYTES + 1u);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, NSR_MAX_WPACK_BYTES + 1u, f);
    fclose(f);
    if (got == 0 || got > NSR_MAX_WPACK_BYTES) { free(buf); return NULL; }
    *out_sz = got;
    return buf;
}

static uint64_t nsr_align4k(uint64_t v) {
    return (v + 4095u) & ~(uint64_t)4095u;
}

// Rewrites the spatial dims of the wpack for a W x H input. The model's own sizes say how much it enlarges: 2x, or 1.5x
// (720p to 1080p, Mark 4; those work at half the input size inside). Output RGBA8 or packed RGB8. Returns 0 on failure.
static int nsr_patch(uint8_t *wpk, size_t sz, int w, int h, int *out_w, int *out_h, int *out_c) {
    NsrHeader hdr;
    memcpy(&hdr, wpk, sizeof hdr);
    if (hdr.magic != NSR_MAGIC || hdr.version != 1u) { nsr_err("wpack_hdr"); return 0; }
    // The callers' buffers are RGBA8 in, RGBA8 or RGB8 out (npu_upscale.c, exec.c): a model with other channels or
    // signed input / output would read garbled colours or have the NPU write past its output slot
    if (hdr.in_c != 4u || (hdr.out_c != 4u && hdr.out_c != 3u)) { nsr_err("wpack_channels_%u_%u", hdr.in_c, hdr.out_c); return 0; }
    size_t tensors_off = sizeof(NsrHeader) + NSR_PASS0_BYTES;
    size_t ops_off = tensors_off + (size_t)hdr.num_tensors * sizeof(NsrTensor);
    size_t payload_off = ops_off + (size_t)hdr.num_ops * sizeof(NsrOp);
    if (hdr.num_tensors > 4096u || hdr.num_ops > 4096u || payload_off > sz ||
        (size_t)hdr.payload_bytes > sz - payload_off) {
        nsr_err("wpack_trunc");
        return 0;
    }
    uint32_t old_ih = hdr.in_h, old_iw = hdr.in_w, old_oh = hdr.out_h, old_ow = hdr.out_w;
    uint32_t halves = 0;  // (the output size in halves of the input size)
    if (old_ow == 2u * old_iw && old_oh == 2u * old_ih) halves = 4;
    else if (2u * old_ow == 3u * old_iw && 2u * old_oh == 3u * old_ih) halves = 3;
    if (!halves) { nsr_err("wpack_scale"); return 0; }
    if (halves == 3 && ((w | h) & 1)) { nsr_err("odd_%dx%d", w, h); return 0; }
    uint32_t new_ow = (uint32_t)w * halves / 2u, new_oh = (uint32_t)h * halves / 2u;
    int n_in = 0, n_out = 0;
    for (uint32_t i = 0; i < hdr.num_tensors; i++) {
        NsrTensor t;
        uint8_t *rec = wpk + tensors_off + (size_t)i * sizeof(NsrTensor);
        memcpy(&t, rec, sizeof t);
        if (t.rank > 4u) { nsr_err("wpack_rank%u", i); return 0; }
        // the app's tensors (fsr4_qnn.c WPK_TK_*): one unsigned 8-bit input and output, 4 channels; no signed ones
        if (t.kind == 5u || t.kind == 6u) { nsr_err("wpack_signed_io%u", i); return 0; }
        if (t.kind == 0u || t.kind == 1u) {
            if (t.rank != 4u || t.dims[3] != (t.kind == 0u ? 4u : hdr.out_c)) { nsr_err("wpack_io%u_channels", i); return 0; }
            if (t.kind == 0u) n_in++;
            else n_out++;
        }
        int is_static = t.kind == 3u || t.kind == 4u || t.kind == 8u || t.kind == 9u || t.kind == 10u;
        if (is_static) {
            if (t.data_offset > hdr.payload_bytes || t.data_size > hdr.payload_bytes - t.data_offset) {
                nsr_err("wpack_t%u_oob", i);
                return 0;
            }
            continue;
        }
        if (t.rank != 4u) continue;
        if (t.dims[1] == old_ih && t.dims[2] == old_iw) {
            t.dims[1] = (uint32_t)h;
            t.dims[2] = (uint32_t)w;
        } else if (t.dims[1] == old_oh && t.dims[2] == old_ow) {
            t.dims[1] = new_oh;
            t.dims[2] = new_ow;
        } else if (halves == 3 && t.dims[1] * 2u == old_ih && t.dims[2] * 2u == old_iw) {
            t.dims[1] = (uint32_t)h / 2u;
            t.dims[2] = (uint32_t)w / 2u;
        } else {
            nsr_err("wpack_shape%u", i);
            return 0;
        }
        memcpy(rec, &t, sizeof t);
    }
    if (n_in != 1 || n_out != 1) { nsr_err("wpack_io_%d_%d", n_in, n_out); return 0; }
    hdr.in_h = (uint32_t)h;
    hdr.in_w = (uint32_t)w;
    hdr.out_h = new_oh;
    hdr.out_w = new_ow;
    memcpy(wpk, &hdr, sizeof hdr);
    *out_w = (int)new_ow;
    *out_h = (int)new_oh;
    *out_c = (int)hdr.out_c;
    return 1;
}

wl_npu_sr *wl_npu_sr_create(const char *qnn_dir, const char *wpack_path, int width, int height) {
    double t0 = nsr_now_ms();
    nsr_err("none");
    if (!qnn_dir || !*qnn_dir || !wpack_path || !*wpack_path) { nsr_err("nodir"); return NULL; }
    if (width < NSR_MIN_SIZE || height < NSR_MIN_SIZE || width > NSR_MAX_WIDTH || height > NSR_MAX_HEIGHT) {
        nsr_err("size_%dx%d", width, height);
        return NULL;
    }
    size_t sz = 0;
    uint8_t *wpk = nsr_read_file(wpack_path, &sz);
    if (!wpk || sz < sizeof(NsrHeader) + NSR_PASS0_BYTES) {
        nsr_err("wpack_open");
        free(wpk);
        return NULL;
    }
    uint32_t hash = nsr_fnv1a32(wpk, sz);
    int out_width = 0, out_height = 0, out_channels = 0;
    if (!nsr_patch(wpk, sz, width, height, &out_width, &out_height, &out_channels)) {
        free(wpk);
        return NULL;
    }

    wl_npu_sr *s = (wl_npu_sr *)calloc(1, sizeof *s);
    if (!s) { free(wpk); nsr_err("oom"); return NULL; }
    s->width = width;
    s->height = height;
    s->out_width = out_width;
    s->out_height = out_height;
    s->out_channels = out_channels;
    s->in_bytes = (uint32_t)width * (uint32_t)height * 4u;
    s->out_bytes = (uint32_t)out_width * (uint32_t)out_height * (uint32_t)out_channels;
    uint64_t in_stride = nsr_align4k(s->in_bytes);
    uint64_t out_stride = nsr_align4k(s->out_bytes);
    uint64_t in_offs[2] = { 0u, in_stride };
    uint64_t out_offs[2] = { 2u * in_stride, 2u * in_stride + out_stride };
    size_t total = (size_t)(2u * in_stride + 2u * out_stride);
    s->in_off = in_offs[0];
    s->out_off = out_offs[0];

    char cache_rel[96];
    snprintf(cache_rel, sizeof cache_rel, "v81/npu_sr_%dx%d_%08x.bin", width, height, hash);
    s->q = wl_fsr4_qnn_init_wpack_mem_layout(qnn_dir, wpk, sz, cache_rel, "quicksrnet_small_2x",
                                             "balanced", total, in_offs, out_offs);
    free(wpk);
    if (!s->q || !wl_fsr4_qnn_mapped(s->q)) {
        nsr_err("%s", wl_fsr4_qnn_last_error());
        NSR_LOGE("create %dx%d failed after %.0f ms: %s", width, height, nsr_now_ms() - t0, g_err);
        if (s->q) wl_fsr4_qnn_free(s->q);
        free(s);
        return NULL;
    }
    NSR_LOGI("create %dx%d ok in %.0f ms (%s)", width, height, nsr_now_ms() - t0, cache_rel);
    return s;
}

uint8_t *wl_npu_sr_input(wl_npu_sr *s) {
    return s ? (uint8_t *)wl_fsr4_qnn_mapped(s->q) + s->in_off : NULL;
}

const uint8_t *wl_npu_sr_output(wl_npu_sr *s) {
    return s ? (const uint8_t *)wl_fsr4_qnn_mapped(s->q) + s->out_off : NULL;
}

void wl_npu_sr_output_size(wl_npu_sr *s, int *width, int *height) {
    *width = s ? s->out_width : 0;
    *height = s ? s->out_height : 0;
}

int wl_npu_sr_output_channels(wl_npu_sr *s) {
    return s ? s->out_channels : 0;
}

int wl_npu_sr_run(wl_npu_sr *s, double *npu_ms) {
    if (!s) return 0;
    if (!wl_fsr4_qnn_exec_offsets(s->q, 0, s->in_off, s->in_bytes, s->out_off, s->out_bytes, npu_ms)) {
        nsr_err("%s", wl_fsr4_qnn_last_error());
        return 0;
    }
    return 1;
}

void wl_npu_sr_destroy(wl_npu_sr *s) {
    if (!s) return;
    if (s->q) wl_fsr4_qnn_free(s->q);
    free(s);
}

const char *wl_npu_sr_last_error(void) {
    return g_err;
}
