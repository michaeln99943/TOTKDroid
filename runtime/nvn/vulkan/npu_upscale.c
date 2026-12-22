// Video > Upscaler "NPU 2x (Odin)": see npu_upscale.h. The render thread copies the scene (RGBA8, w x h) into a host
// buffer each frame (exec.c scene_upscale_npu); a worker thread waits for that submission, runs QuickSRNet Small 2x on the
// Hexagon NPU (npu/npu_sr.c: QNN HTP, the graph compiled once per size and cached) and leaves the 2w x 2h result in
// another host buffer, which a later frame uploads and draws: the 3D scene runs a frame or two behind the HUD.
// Nothing waits on the NPU: a frame with no result recent enough draws Snapdragon GSR 1 instead.
#if defined(__ANDROID__) && TOTK_NPU
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../rt.h"
#include "vk.h"
#include "npu/npu_sr.h"
#include "npu_upscale.h"

#define NIN 3   // (scene copies in flight: the GPU writing one, the worker reading one, one spare)
#define NOUT 3  // (results: the GPU reading one, the worker writing one, the newest)
#define MAX_LAG 3  // (frames a result may be behind the frame drawing it; older: GSR rather than a stale world. In
                   // frames, not submissions: a frame is several submissions, and a submission count made last
                   // frame's result "too old" on many frames - NPU and GSR frames alternating, the world stepping back)

typedef struct { VkBuffer buf; VmaAllocation mem; void *ptr; } HostBuf;

static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static pthread_t worker;
static bool worker_up;
static char qnn_dir[512], wpack[512];
static int paths_gen;                 // (bumped by each npu_upscale_set_paths: the worker drops its session)
static uint32_t buf_w, buf_h;         // the buffers' size
static HostBuf in[NIN], out[NOUT];
static uint64_t in_seq[NIN];          // 0: free; else the submission copying the scene into it
static uint64_t in_frame[NIN];        // (the frame that copy is of)
static bool in_busy[NIN];             // (the worker is reading it)
static uint64_t out_gpu_seq[NOUT];    // the last submission reading it
static uint64_t out_src_seq[NOUT];    // the submission its scene came from (0: nothing in it)
static uint64_t out_src_frame[NOUT];  // (the frame its scene came from)
static int out_newest = -1, out_writing = -1;
static bool session_ok;               // (the worker has a session at buf_w x buf_h)
static bool session_alive;            // (the worker holds a session at all: the NPU may not go off before it's gone)
static bool failed;                   // (creating it failed at this size and these paths: GSR until either changes)
static bool requested;
static double npu_ms_sum, copy_ms_sum;
static int stat_n;
static uint64_t frame_no, shown_frame;  // (frames through npu_upscale_frame; the source frame of the last result drawn)
static int fr_new, fr_repeat, fr_gsr, fr_noslot, fr_lag_sum;  // (the per-600-frames picture stats)

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static bool host_buf(HostBuf *b, uint64_t size, bool readback) {
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
                             .usage = readback ? VK_BUFFER_USAGE_TRANSFER_DST_BIT : VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
                                  .flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
                                           (readback ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                                                     : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT)};
    VmaAllocationInfo info;
    if (vmaCreateBuffer(g_vk.vma, &bi, &ai, &b->buf, &b->mem, &info) != VK_SUCCESS) { memset(b, 0, sizeof *b); return false; }
    b->ptr = info.pMappedData;
    return true;
}

static void host_free(HostBuf *b) {
    if (b->buf) vmaDestroyBuffer(g_vk.vma, b->buf, b->mem);
    memset(b, 0, sizeof *b);
}

// The worker: (re)creates the NPU session when the size or the paths change, then upscales the newest finished copy.
static void *worker_main(void *arg) {
    (void)arg;
    wl_npu_sr *s = NULL;
    uint32_t sw = 0, sh = 0;
    int sgen = -1;
    pthread_mutex_lock(&m);
    for (;;) {
        // the newest scene copy queued (older ones are dropped: lower latency over every frame)
        int pick = -1;
        for (int i = 0; i < NIN; i++)
            if (in_seq[i] && !in_busy[i] && (pick < 0 || in_seq[i] > in_seq[pick])) pick = i;
        if (!qnn_dir[0] && s) {  // (the paths cleared: Java is switching the NPU off)
            session_ok = false;
            pthread_mutex_unlock(&m);
            wl_npu_sr_destroy(s);
            s = NULL;
            pthread_mutex_lock(&m);
            session_alive = false;
            pthread_cond_broadcast(&cv);  // (npu_upscale_set_paths waits for this)
            continue;
        }
        bool want_session = qnn_dir[0] && buf_w && !failed && (!s || sw != buf_w || sh != buf_h || sgen != paths_gen);
        if (!want_session && (pick < 0 || !s)) {
            if (pick >= 0 && !s) in_seq[pick] = 0;  // (no session: nothing to do with it)
            pthread_cond_wait(&cv, &m);
            continue;
        }
        if (want_session) {
            uint32_t w = buf_w, h = buf_h;
            int gen = paths_gen;
            char q[512], wp[512];
            strcpy(q, qnn_dir);
            strcpy(wp, wpack);
            session_ok = false;
            pthread_mutex_unlock(&m);
            if (s) wl_npu_sr_destroy(s);
            double t0 = now_ms();
            s = wl_npu_sr_create(q, wp, (int)w, (int)h);  // (seconds the first time: the graph is compiled and cached)
            if (s) LOG("[npu] QuickSRNet 2x %ux%u -> %ux%u ready in %.0f ms\n", w, h, w * 2, h * 2, now_ms() - t0);
            else LOG("[npu] could not start the NPU at %ux%u (%s): Snapdragon GSR 1 instead\n", w, h, wl_npu_sr_last_error());
            pthread_mutex_lock(&m);
            sw = w; sh = h; sgen = gen;
            session_alive = s != NULL;
            pthread_cond_broadcast(&cv);
            if (!s) failed = true;
            session_ok = s && sw == buf_w && sh == buf_h && sgen == paths_gen;
            continue;
        }
        if (sw != buf_w || sh != buf_h || sgen != paths_gen) { in_seq[pick] = 0; continue; }
        uint64_t seq = in_seq[pick], fr = in_frame[pick];
        in_busy[pick] = true;
        // a result slot the GPU is done reading, not the newest
        int o = -1;
        uint64_t done = vk_completed_seq();
        for (int i = 0; i < NOUT; i++)
            if (i != out_newest && out_gpu_seq[i] <= done) { o = i; break; }
        out_writing = o;
        HostBuf ib = in[pick], ob = o >= 0 ? out[o] : (HostBuf){0};
        uint32_t w = sw, h = sh;
        pthread_mutex_unlock(&m);

        // the GPU's copy of the scene: its submission done (the render thread never waits for this thread)
        double t0 = now_ms();
        while (vk_completed_seq() < seq && now_ms() - t0 < 500) {
            struct timespec ts = {0, 250000};
            nanosleep(&ts, NULL);
        }
        bool ok = vk_completed_seq() >= seq && o >= 0;
        double npu = 0, t1 = 0, t2 = 0;
        if (ok) {
            size_t ibytes = (size_t)w * h * 4;
            t1 = now_ms();
            vmaInvalidateAllocation(g_vk.vma, ib.mem, 0, ibytes);
            memcpy(wl_npu_sr_input(s), ib.ptr, ibytes);
            ok = wl_npu_sr_run(s, &npu) == 1;  // (npu_sr.c: 1 = done)
            t2 = now_ms();
            if (ok) {
                memcpy(ob.ptr, wl_npu_sr_output(s), ibytes * 4);
                vmaFlushAllocation(g_vk.vma, ob.mem, 0, ibytes * 4);
            }
        }
        pthread_mutex_lock(&m);
        in_busy[pick] = false;
        in_seq[pick] = 0;
        out_writing = -1;
        if (ok) {
            out_src_seq[o] = seq;
            out_src_frame[o] = fr;
            out_newest = o;
            npu_ms_sum += npu;
            copy_ms_sum += (now_ms() - t1) - (t2 - t1);
            if (++stat_n == 600) {
                LOG("[npu] %ux%u -> %ux%u: NPU %.2f ms, copies %.2f ms a frame (600 frames)\n", w, h, w * 2, h * 2,
                    npu_ms_sum / stat_n, copy_ms_sum / stat_n);
                npu_ms_sum = copy_ms_sum = 0;
                stat_n = 0;
            }
        } else if (vk_completed_seq() >= seq && o >= 0) {
            LOG("[npu] an NPU run failed (%s): Snapdragon GSR 1 instead\n", wl_npu_sr_last_error());
            failed = true;
            wl_npu_sr_destroy(s);
            s = NULL;
            session_ok = false;
            session_alive = false;
            pthread_cond_broadcast(&cv);
        }
    }
    return NULL;
}

void npu_upscale_set_paths(const char *q, const char *w) {
    pthread_mutex_lock(&m);
    snprintf(qnn_dir, sizeof qnn_dir, "%s", q && w && *w ? q : "");
    snprintf(wpack, sizeof wpack, "%s", q && w && *q ? w : "");
    paths_gen++;
    failed = false;
    session_ok = false;
    out_newest = -1;
    pthread_cond_broadcast(&cv);
    // Cleared (Java is about to switch the NPU off): wait until the worker has let go of its session - a run in flight
    // or a session still open when the CDSP stops can hang or crash it. (Bounded: a GPU wait of up to 0.5 s, a run.)
    if (!qnn_dir[0]) {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += 3;
        while (session_alive && pthread_cond_timedwait(&cv, &m, &until) == 0) {}
        if (session_alive) LOG("[npu] the NPU session was still open after 3 s\n");
    }
    pthread_mutex_unlock(&m);
    LOG("[npu] paths %s%s%s\n", qnn_dir[0] ? qnn_dir : "cleared", wpack[0] ? ", model " : "", wpack);
}

bool npu_upscale_frame(uint32_t w, uint32_t h, uint64_t seq, VkBuffer *in_buf, VkBuffer *out_buf, uint32_t *out_w,
                       uint32_t *out_h) {
    *in_buf = *out_buf = VK_NULL_HANDLE;
    if (w < 16 || h < 16 || w > 1920 || h > 1080) return false;  // (npu_sr.c's limits)
    pthread_mutex_lock(&m);
    if (!qnn_dir[0]) {
        bool ask = !requested;
        requested = true;
        pthread_mutex_unlock(&m);
        if (ask) android_npu_request();  // (Java switches the NPU on and sends the paths: a few seconds)
        return false;
    }
    if (!worker_up) {
        worker_up = pthread_create(&worker, NULL, worker_main, NULL) == 0;
        if (worker_up) pthread_detach(worker);
    }
    if (w != buf_w || h != buf_h) {  // (a new size: new buffers, once the GPU and the worker are done with the old)
        bool busy = out_writing >= 0;
        for (int i = 0; i < NIN; i++) busy |= in_busy[i];
        if (busy) { pthread_mutex_unlock(&m); return false; }
        uint64_t last = 0;
        for (int i = 0; i < NIN; i++) if (in_seq[i] > last) last = in_seq[i];
        for (int i = 0; i < NOUT; i++) if (out_gpu_seq[i] > last) last = out_gpu_seq[i];
        if (last) vk_wait_seq(last);
        bool ok = true;
        for (int i = 0; i < NIN; i++) { host_free(&in[i]); ok = ok && host_buf(&in[i], (uint64_t)w * h * 4, true); in_seq[i] = 0; }
        for (int i = 0; i < NOUT; i++) { host_free(&out[i]); ok = ok && host_buf(&out[i], (uint64_t)w * h * 16, false);
                                         out_gpu_seq[i] = out_src_seq[i] = out_src_frame[i] = 0; }
        out_newest = -1;
        buf_w = ok ? w : 0;
        buf_h = ok ? h : 0;
        failed = !ok;
        session_ok = false;
        pthread_cond_broadcast(&cv);
        if (!ok) LOG("[npu] no memory for the %ux%u buffers: Snapdragon GSR 1 instead\n", w, h);
    }
    if (failed || !session_ok) { pthread_mutex_unlock(&m); return false; }
    // this frame's scene copy: a free slot (none free - the worker behind: this frame is skipped)
    uint64_t f = ++frame_no;
    for (int i = 0; i < NIN; i++)
        if (!in_seq[i] && !in_busy[i]) { in_seq[i] = seq; in_frame[i] = f; *in_buf = in[i].buf; pthread_cond_broadcast(&cv); break; }
    if (!*in_buf) fr_noslot++;
    bool have = out_newest >= 0 && out_src_frame[out_newest] + MAX_LAG >= f;
    if (!have) fr_gsr++;
    else {
        uint64_t sf = out_src_frame[out_newest];
        if (sf == shown_frame) fr_repeat++;  // (the same picture as last frame: motion looks halved)
        else fr_new++;
        fr_lag_sum += (int)(f - sf);
        shown_frame = sf;
    }
    if (fr_new + fr_repeat + fr_gsr == 600) {
        LOG("[npu] frames: %d new NPU pictures, %d repeated, %d GSR (no recent result), %d not copied (worker behind); "
            "NPU pictures %.2f frames old on average\n", fr_new, fr_repeat, fr_gsr, fr_noslot,
            fr_new + fr_repeat ? (double)fr_lag_sum / (fr_new + fr_repeat) : 0.0);
        fr_new = fr_repeat = fr_gsr = fr_noslot = fr_lag_sum = 0;
    }
    if (have) {
        out_gpu_seq[out_newest] = seq;
        *out_buf = out[out_newest].buf;
        *out_w = w * 2;
        *out_h = h * 2;
    }
    pthread_mutex_unlock(&m);
    return have;
}
#endif
