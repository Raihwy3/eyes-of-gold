/* Standalone ARM11 optimization benchmark for Nintendo 3DS.
 *
 * Build with tools/build_arm11_bench.py. Copy the .3dsx to sdmc:/3ds/ and run
 * from Homebrew Launcher. Results print on screen and are written to
 * sdmc:/3ds/arm11-bench/results.txt.
 *
 * Every implementation is checked against the C reference first; only passing
 * implementations are timed. Warm and cold cache measurements report median
 * and minimum times plus speedup ratios. Works on Old and New 3DS and reports
 * the detected model and CPU clock configuration. */
#include <3ds.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "arm11/arm11_common.h"
#include "arm11/arm11_audio.h"
#include "arm11/arm11_math.h"
#include "arm11/arm11_texture.h"
#include "arm11/arm11_collision.h"
#include "arm11/arm11_memory.h"

#define MAXN 1024
#define TEX_W 128u
#define TEX_H 128u
#define VTX_N 256u
#define COL_N 256u
#define COPY_N 4096u
#define WARM_TRIALS 7
#define COLD_TRIALS 9
#define TARGET_WARM_TICKS 200000.0

/* Actual N64 64-phase resample table from upstream port/src/mixer.c. */
static const int16_t res_table[64][4] = {
    {0x0c39, 0x66ad, 0x0d46, 0xffdf}, {0x0b39, 0x6696, 0x0e5f, 0xffd8},
    {0x0a44, 0x6669, 0x0f83, 0xffd0}, {0x095a, 0x6626, 0x10b4, 0xffc8},
    {0x087d, 0x65cd, 0x11f0, 0xffbf}, {0x07ab, 0x655e, 0x1338, 0xffb6},
    {0x06e4, 0x64d9, 0x148c, 0xffac}, {0x0628, 0x643f, 0x15eb, 0xffa1},
    {0x0577, 0x638f, 0x1756, 0xff96}, {0x04d1, 0x62cb, 0x18cb, 0xff8a},
    {0x0435, 0x61f3, 0x1a4c, 0xff7e}, {0x03a4, 0x6106, 0x1bd7, 0xff71},
    {0x031c, 0x6007, 0x1d6c, 0xff64}, {0x029f, 0x5ef5, 0x1f0b, 0xff56},
    {0x022a, 0x5dd0, 0x20b3, 0xff48}, {0x01be, 0x5c9a, 0x2264, 0xff3a},
    {0x015b, 0x5b53, 0x241e, 0xff2c}, {0x0101, 0x59fc, 0x25e0, 0xff1e},
    {0x00ae, 0x5896, 0x27a9, 0xff10}, {0x0063, 0x5720, 0x297a, 0xff02},
    {0x001f, 0x559d, 0x2b50, 0xfef4}, {0xffe2, 0x540d, 0x2d2c, 0xfee8},
    {0xffac, 0x5270, 0x2f0d, 0xfedb}, {0xff7c, 0x50c7, 0x30f3, 0xfed0},
    {0xff53, 0x4f14, 0x32dc, 0xfec6}, {0xff2e, 0x4d57, 0x34c8, 0xfebd},
    {0xff0f, 0x4b91, 0x36b6, 0xfeb6}, {0xfef5, 0x49c2, 0x38a5, 0xfeb0},
    {0xfedf, 0x47ed, 0x3a95, 0xfeac}, {0xfece, 0x4611, 0x3c85, 0xfeab},
    {0xfec0, 0x4430, 0x3e74, 0xfeac}, {0xfeb6, 0x424a, 0x4060, 0xfeaf},
    {0xfeaf, 0x4060, 0x424a, 0xfeb6}, {0xfeac, 0x3e74, 0x4430, 0xfec0},
    {0xfeab, 0x3c85, 0x4611, 0xfece}, {0xfeac, 0x3a95, 0x47ed, 0xfedf},
    {0xfeb0, 0x38a5, 0x49c2, 0xfef5}, {0xfeb6, 0x36b6, 0x4b91, 0xff0f},
    {0xfebd, 0x34c8, 0x4d57, 0xff2e}, {0xfec6, 0x32dc, 0x4f14, 0xff53},
    {0xfed0, 0x30f3, 0x50c7, 0xff7c}, {0xfedb, 0x2f0d, 0x5270, 0xffac},
    {0xfee8, 0x2d2c, 0x540d, 0xffe2}, {0xfef4, 0x2b50, 0x559d, 0x001f},
    {0xff02, 0x297a, 0x5720, 0x0063}, {0xff10, 0x27a9, 0x5896, 0x00ae},
    {0xff1e, 0x25e0, 0x59fc, 0x0101}, {0xff2c, 0x241e, 0x5b53, 0x015b},
    {0xff3a, 0x2264, 0x5c9a, 0x01be}, {0xff48, 0x20b3, 0x5dd0, 0x022a},
    {0xff56, 0x1f0b, 0x5ef5, 0x029f}, {0xff64, 0x1d6c, 0x6007, 0x031c},
    {0xff71, 0x1bd7, 0x6106, 0x03a4}, {0xff7e, 0x1a4c, 0x61f3, 0x0435},
    {0xff8a, 0x18cb, 0x62cb, 0x04d1}, {0xff96, 0x1756, 0x638f, 0x0577},
    {0xffa1, 0x15eb, 0x643f, 0x0628}, {0xffac, 0x148c, 0x64d9, 0x06e4},
    {0xffb6, 0x1338, 0x655e, 0x07ab}, {0xffbf, 0x11f0, 0x65cd, 0x087d},
    {0xffc8, 0x10b4, 0x6626, 0x095a}, {0xffd0, 0x0f83, 0x6669, 0x0a44},
    {0xffd8, 0x0e5f, 0x6696, 0x0b39}, {0xffdf, 0x0d46, 0x66ad, 0x0c39}
};

/* ------------------------------------------------------------------------- */
/* Report / console output                                                   */
/* ------------------------------------------------------------------------- */
static FILE *report_file;
static Handle report_handle;
static u64 report_offset;
static char report_path_used[96];
static char report_status[224];
static int report_ready;
static int report_failed;
static volatile int g_cancelled;

static FS_Path utf16_path(const char *ascii, uint16_t *buf, size_t cap) {
    size_t n = 0;
    while (ascii[n] != '\0' && n + 1 < cap) {
        buf[n] = (uint16_t)(unsigned char)ascii[n];
        n++;
    }
    buf[n] = 0;
    FS_Path p;
    p.type = PATH_UTF16;
    p.size = (u32)((n + 1) * sizeof(uint16_t));
    p.data = buf;
    return p;
}

static int fs_dir_exists_result(Result rc) {
    return R_SUCCEEDED(rc) || rc == (Result)0xC82044BE || rc == (Result)0x082044BE;
}

static int direct_create_dirs(char *err, size_t errlen) {
    FS_Archive ar;
    Result rc = FSUSER_OpenArchive(&ar, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""));
    if (R_FAILED(rc)) {
        snprintf(err, errlen, "OpenArchive 0x%08lX", (unsigned long)rc);
        return 0;
    }
    uint16_t b1[16], b2[48];
    FS_Path p1 = utf16_path("/3ds", b1, 16);
    FS_Path p2 = utf16_path("/3ds/arm11-bench", b2, 48);
    Result r1 = FSUSER_CreateDirectory(ar, p1, 0);
    Result r2 = FSUSER_CreateDirectory(ar, p2, 0);
    FSUSER_CloseArchive(ar);
    if (!fs_dir_exists_result(r2)) {
        snprintf(err, errlen, "CreateDirectory 0x%08lX/0x%08lX",
                 (unsigned long)r1, (unsigned long)r2);
        return 0;
    }
    return 1;
}

static int direct_open_report(char *err, size_t errlen) {
    uint16_t path[96];
    FS_Path filep = utf16_path("/3ds/arm11-bench/results.txt", path, 96);
    Handle h = 0;
    Result rc = FSUSER_OpenFileDirectly(&h, ARCHIVE_SDMC,
                                        fsMakePath(PATH_EMPTY, ""), filep,
                                        FS_OPEN_WRITE | FS_OPEN_CREATE, 0);
    if (R_FAILED(rc)) {
        snprintf(err, errlen, "OpenFileDirectly 0x%08lX", (unsigned long)rc);
        return 0;
    }
    rc = FSFILE_SetSize(h, 0);
    if (R_FAILED(rc)) {
        FSFILE_Close(h);
        snprintf(err, errlen, "SetSize 0x%08lX", (unsigned long)rc);
        return 0;
    }
    report_handle = h;
    report_offset = 0;
    return 1;
}

static void close_report(void) {
    if (report_file) {
        fflush(report_file);
        fclose(report_file);
        report_file = NULL;
    }
    if (report_handle) {
        FSFILE_Flush(report_handle);
        FSFILE_Close(report_handle);
        report_handle = 0;
    }
}

static int open_report(const char *mode) {
    close_report();
    report_ready = 0;
    report_failed = 0;
    report_path_used[0] = '\0';
    report_status[0] = '\0';
    errno = 0;
    int m1 = mkdir("sdmc:/3ds", 0777);
    int e1 = errno;
    errno = 0;
    int m2 = mkdir("sdmc:/3ds/arm11-bench", 0777);
    int e2 = errno;
    errno = 0;
    report_file = fopen("sdmc:/3ds/arm11-bench/results.txt", mode);
    int e3 = errno;
    if (report_file) {
        strcpy(report_path_used, "sdmc:/3ds/arm11-bench/results.txt");
        report_ready = 1;
        return 1;
    }
    char derr[80] = "none";
    if (direct_create_dirs(derr, sizeof derr) && direct_open_report(derr, sizeof derr)) {
        strcpy(report_path_used, "sdmc:/3ds/arm11-bench/results.txt");
        report_ready = 1;
        return 1;
    }
    char first[96];
    snprintf(first, sizeof first, "mkdir=%d(e%d)/%d(e%d) fopen errno=%d (%s)",
             m1, e1, m2, e2, e3, strerror(e3));
    static const char *fallbacks[] = {
        "sdmc:/3ds/arm11-bench-results.txt",
        "sdmc:/arm11-bench-results.txt"
    };
    for (unsigned i = 0; i < sizeof fallbacks / sizeof fallbacks[0]; i++) {
        report_file = fopen(fallbacks[i], mode);
        if (report_file) {
            strcpy(report_path_used, fallbacks[i]);
            report_ready = 1;
            return 1;
        }
    }
    snprintf(report_status, sizeof report_status, "not saved: %s; direct: %s",
             first, derr);
    return 0;
}

static void report_write(const char *s) {
    if (report_file) {
        size_t len = strlen(s);
        if (fwrite(s, 1, len, report_file) != len || fflush(report_file) != 0) {
            report_failed = 1;
            if (report_status[0] == '\0')
                snprintf(report_status, sizeof report_status, "write failed (errno %d)", errno);
        }
    } else if (report_handle) {
        u32 written = 0;
        Result rc = FSFILE_Write(report_handle, &written, report_offset, s,
                                 (u32)strlen(s), FS_WRITE_FLUSH);
        if (R_FAILED(rc) || written != (u32)strlen(s)) {
            report_failed = 1;
            snprintf(report_status, sizeof report_status,
                     "write failed 0x%08lX", (unsigned long)rc);
        } else {
            report_offset += written;
        }
    }
}

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    printf("%s\n", line);
    report_write(line);
    report_write("\n");
}

/* ------------------------------------------------------------------------- */
/* Deterministic test data                                                   */
/* ------------------------------------------------------------------------- */
static uint32_t rng_state = 0xC0FFEE11u;
static uint32_t rnd(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}
static float rndf(float lo, float hi) {
    return lo + (hi - lo) * ((float)(rnd() & 0xffffu) / 65536.0f);
}
static int16_t rnds16(void) {
    uint32_t r = rnd();
    if ((r & 7u) < 2u) return (int16_t)(rnd() & 0xffffu);
    return (int16_t)(uint16_t)rnd();
}

static int16_t mix_in[160], mix_initial_out[160], mix_out[160], mix_golden[160];
static int16_t il_l[160], il_r[160], il_out[320], il_golden[320];

static const int16_t *res_ptr, *res_ret;
static uint32_t res_acc;
static int16_t res_in[MAXN], res_out[160], res_golden[160];
static uint32_t res_acc0, res_pitch = 0x8000u;
static uint32_t res_acc_golden;
static uintptr_t res_ptr_golden;

static int16_t env_in[160], env_d0[160], env_d1[160], env_w0[160], env_w1[160];
static int16_t env_d0_init[160], env_d1_init[160], env_w0_init[160], env_w1_init[160];
static int16_t env_g_d0[160], env_g_d1[160], env_g_w0[160], env_g_w1[160];
static struct arm11_envmix_args env_args;
static int32_t env_t0 = 0, env_t1 = 0, env_r0 = 6000, env_r1 = -4000;
static int32_t env_tgt0 = 100 << 16, env_tgt1 = -(100 << 16);
static int32_t env_t_g[2], env_r_g[2];

static float mat_a[4][4], mat_b[4][4], mat_out[4][4], mat_golden[4][4];
static float vec_m[4][4], vec_out[3], vec_golden[3];
static float vtx_m[4][4], vtx_xyz[VTX_N][3], vtx_out[VTX_N][4], vtx_golden[VTX_N][4];

static uint8_t tex_rgba[TEX_W * TEX_H * 4];
static uint8_t tex_choose_rgba[TEX_W * TEX_H * 4];
static uint8_t tex_out[TEX_W * TEX_H * 4];
static uint8_t tex_golden[TEX_W * TEX_H * 4];
static unsigned tex_choose_result;

static float col_tri[3][2] = {{0.f, 0.f}, {100.f, 0.f}, {0.f, 100.f}};
static float col_pts[COL_N][2];
static uint8_t col_out[COL_N], col_golden[COL_N];

static uint8_t copy_src[COPY_N], copy_dst[COPY_N], copy_golden[COPY_N];

static void setup_data(void) {
    for (int i = 0; i < 160; i++) {
        mix_in[i] = rnds16();
        mix_initial_out[i] = rnds16();
        il_l[i] = rnds16();
        il_r[i] = rnds16();
        env_in[i] = rnds16();
        env_d0_init[i] = rnds16();
        env_d1_init[i] = rnds16();
        env_w0_init[i] = rnds16();
        env_w1_init[i] = rnds16();
    }
    for (int i = 0; i < MAXN; i++) res_in[i] = rnds16();
    res_acc0 = 0x1234u;
    for (int i = 0; i < 16; i++) {
        mat_a[i / 4][i % 4] = rndf(-5.f, 5.f);
        mat_b[i / 4][i % 4] = rndf(-5.f, 5.f);
        vec_m[i / 4][i % 4] = rndf(-2.f, 2.f);
    }
    for (int i = 0; i < 3; i++) vtx_m[i][i] = 1.0f;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) vtx_m[i][j] = rndf(-2.f, 2.f);
    for (unsigned i = 0; i < VTX_N; i++) {
        vtx_xyz[i][0] = rndf(-500.f, 500.f);
        vtx_xyz[i][1] = rndf(-500.f, 500.f);
        vtx_xyz[i][2] = rndf(-500.f, 500.f);
    }
    vec_out[0] = vec_out[1] = vec_out[2] = 0.f;
    for (unsigned i = 0; i < TEX_W * TEX_H * 4; i++) tex_rgba[i] = (uint8_t)rnd();
    for (unsigned p = 0; p < TEX_W * TEX_H; p++) {
        /* Opaque RGB565-exact texels: the scan runs to completion and picks RGB565. */
        uint8_t r5 = (uint8_t)(rnd() & 31u), g6 = (uint8_t)(rnd() & 63u), b5 = (uint8_t)(rnd() & 31u);
        tex_choose_rgba[p * 4 + 0] = (uint8_t)((r5 << 3) | (r5 >> 2));
        tex_choose_rgba[p * 4 + 1] = (uint8_t)((g6 << 2) | (g6 >> 4));
        tex_choose_rgba[p * 4 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
        tex_choose_rgba[p * 4 + 3] = 255;
    }
    for (unsigned i = 0; i < COL_N; i++) {
        col_pts[i][0] = rndf(-50.f, 150.f);
        col_pts[i][1] = rndf(-50.f, 150.f);
    }
    for (unsigned i = 0; i < COPY_N; i++) copy_src[i] = (uint8_t)rnd();
    env_args.in = env_in;
    env_args.dry[0] = env_d0; env_args.dry[1] = env_d1;
    env_args.wet[0] = env_w0; env_args.wet[1] = env_w1;
    env_args.count = 160;
    env_args.tgt[0] = env_tgt0; env_args.tgt[1] = env_tgt1;
    env_args.voldry = 20000; env_args.volwet = 12000;
}

/* ------------------------------------------------------------------------- */
/* Variant wrappers (noinline so timing measures a real call)                */
/* ------------------------------------------------------------------------- */
static void __attribute__((noinline)) mix_ref(void) {
    arm11_mix_ref(mix_in, mix_out, 160, 23000);
}
static void __attribute__((noinline)) mix_c(void) {
    arm11_mix_c(mix_in, mix_out, 160, 23000);
}
static void __attribute__((noinline)) mix_asm(void) {
    arm11_mix_asm(mix_in, mix_out, 160, 23000);
}
static void __attribute__((noinline)) il_ref(void) {
    arm11_interleave_ref(il_l, il_r, il_out, 160);
}
static void __attribute__((noinline)) il_c(void) {
    arm11_interleave_c(il_l, il_r, il_out, 160);
}
static void __attribute__((noinline)) il_asm(void) {
    arm11_interleave_asm(il_l, il_r, il_out, 160);
}
static void __attribute__((noinline)) res_ref(void) {
    res_acc = res_acc0; res_ptr = res_in;
    res_ret = arm11_resample_ref(res_ptr, res_out, 160, res_pitch, &res_acc, res_table);
}
static void __attribute__((noinline)) res_c(void) {
    res_acc = res_acc0; res_ptr = res_in;
    res_ret = arm11_resample_c(res_ptr, res_out, 160, res_pitch, &res_acc, res_table);
}
static void __attribute__((noinline)) res_asm(void) {
    res_acc = res_acc0; res_ptr = res_in;
    res_ret = arm11_resample_asm(res_ptr, res_out, 160, res_pitch, &res_acc, res_table);
}
static void reset_env_state(void) {
    env_args.t[0] = env_t0; env_args.t[1] = env_t1;
    env_args.rate[0] = env_r0; env_args.rate[1] = env_r1;
}
static void reset_env_buffers(void) {
    memcpy(env_d0, env_d0_init, sizeof env_d0);
    memcpy(env_d1, env_d1_init, sizeof env_d1);
    memcpy(env_w0, env_w0_init, sizeof env_w0);
    memcpy(env_w1, env_w1_init, sizeof env_w1);
    reset_env_state();
}
static void __attribute__((noinline)) env_ref(void) {
    reset_env_state(); arm11_envmix_ref(&env_args);
}
static void __attribute__((noinline)) env_c(void) {
    reset_env_state(); arm11_envmix_c(&env_args);
}
static void __attribute__((noinline)) env_asm(void) {
    reset_env_state(); arm11_envmix_asm(&env_args);
}
static void __attribute__((noinline)) mtx_ref(void) { arm11_mtx4_mul_ref(mat_out, mat_a, mat_b); }
static void __attribute__((noinline)) mtx_c(void) { arm11_mtx4_mul_c(mat_out, mat_a, mat_b); }
static void __attribute__((noinline)) mtx_svfp(void) { arm11_mtx4_mul_vfp_scalar(mat_out, mat_a, mat_b); }
static void __attribute__((noinline)) mtx_vvfp(void) { arm11_mtx4_mul_vfp_vector(mat_out, mat_a, mat_b); }
static void __attribute__((noinline)) vec_ref(void) { arm11_mtx4_transform_vec_ref(vec_m, (const float *)vec_m[3], vec_out); }
static void __attribute__((noinline)) vec_c(void) { arm11_mtx4_transform_vec_c(vec_m, (const float *)vec_m[3], vec_out); }
static void __attribute__((noinline)) vec_svfp(void) { arm11_mtx4_transform_vec_vfp_scalar(vec_m, (const float *)vec_m[3], vec_out); }
static void __attribute__((noinline)) vtx_ref(void) { arm11_vtx_transform_ref(vtx_m, vtx_xyz, vtx_out, VTX_N); }
static void __attribute__((noinline)) vtx_c(void) { arm11_vtx_transform_c(vtx_m, vtx_xyz, vtx_out, VTX_N); }
static void __attribute__((noinline)) vtx_svfp(void) { arm11_vtx_transform_vfp_scalar(vtx_m, vtx_xyz, vtx_out, VTX_N); }
static void __attribute__((noinline)) vtx_vvfp(void) { arm11_vtx_transform_vfp_vector(vtx_m, vtx_xyz, vtx_out, VTX_N); }
static void __attribute__((noinline)) tex_sw_ref(void) {
    arm11_tex_swizzle_ref(tex_rgba, TEX_W, TEX_H, tex_out, TEX_W, TEX_H, ARM11_TEX_RGBA8);
}
static void __attribute__((noinline)) tex_sw_c(void) {
    arm11_tex_swizzle_c(tex_rgba, TEX_W, TEX_H, tex_out, TEX_W, TEX_H, ARM11_TEX_RGBA8);
}
static void __attribute__((noinline)) tex_sw_asm(void) {
    arm11_tex_swizzle_asm(tex_rgba, TEX_W, TEX_H, tex_out, TEX_W, TEX_H, ARM11_TEX_RGBA8);
}
static void __attribute__((noinline)) tex_rgb565_ref(void) {
    arm11_tex_swizzle_ref(tex_rgba, TEX_W, TEX_H, tex_out, TEX_W, TEX_H, ARM11_TEX_RGB565);
}
static void __attribute__((noinline)) tex_rgb565_c(void) {
    arm11_tex_swizzle_c(tex_rgba, TEX_W, TEX_H, tex_out, TEX_W, TEX_H, ARM11_TEX_RGB565);
}
static void __attribute__((noinline)) choose_ref(void) {
    tex_choose_result = arm11_tex_choose_format_ref(tex_choose_rgba, TEX_W, TEX_H);
}
static void __attribute__((noinline)) choose_c(void) {
    tex_choose_result = arm11_tex_choose_format_c(tex_choose_rgba, TEX_W, TEX_H);
}
static void __attribute__((noinline)) col_ref(void) {
    arm11_point_in_tri2d_batch_ref(col_tri, (const float (*)[2])col_pts, COL_N, col_out);
}
static void __attribute__((noinline)) col_c(void) {
    arm11_point_in_tri2d_batch_c(col_tri, (const float (*)[2])col_pts, COL_N, col_out);
}
static void __attribute__((noinline)) col_svfp(void) {
    arm11_point_in_tri2d_batch_vfp_scalar(col_tri, (const float (*)[2])col_pts, COL_N, col_out);
}
static void __attribute__((noinline)) copy_ref(void) { arm11_mem_copy_ref(copy_dst, copy_src, COPY_N); }
static void __attribute__((noinline)) copy_c(void) { arm11_mem_copy_c(copy_dst, copy_src, COPY_N); }
static void __attribute__((noinline)) copy_asm(void) { arm11_mem_copy_asm(copy_dst, copy_src, COPY_N); }

typedef struct {
    const char *name;
    void (*fn)(void);
} Variant;

static Variant mix_variants[] = {
    {"C reference", mix_ref}, {"optimized C", mix_c}, {"ARMv6K DSP asm", mix_asm}
};
static Variant il_variants[] = {
    {"C reference", il_ref}, {"optimized C", il_c}, {"ARMv6K DSP asm", il_asm}
};
static Variant res_variants[] = {
    {"C reference", res_ref}, {"optimized C", res_c}, {"ARMv6K DSP asm", res_asm}
};
static Variant env_variants[] = {
    {"C reference", env_ref}, {"optimized C", env_c}, {"ARMv6K DSP asm", env_asm}
};
static Variant mtx_variants[] = {
    {"C reference", mtx_ref}, {"optimized C", mtx_c},
    {"VFP scalar asm", mtx_svfp}, {"VFP vector asm", mtx_vvfp}
};
static Variant vec_variants[] = {
    {"C reference", vec_ref}, {"optimized C", vec_c}, {"VFP scalar asm", vec_svfp}
};
static Variant vtx_variants[] = {
    {"C reference", vtx_ref}, {"optimized C", vtx_c},
    {"VFP scalar asm", vtx_svfp}, {"VFP vector asm", vtx_vvfp}
};
static Variant tex_sw_variants[] = {
    {"C reference", tex_sw_ref}, {"optimized C", tex_sw_c}, {"ARMv6K REV asm", tex_sw_asm}
};
static Variant tex_565_variants[] = {
    {"C reference", tex_rgb565_ref}, {"optimized C", tex_rgb565_c}
};
static Variant choose_variants[] = {
    {"C reference", choose_ref}, {"optimized C", choose_c}
};
static Variant col_variants[] = {
    {"C reference", col_ref}, {"optimized C", col_c}, {"VFP scalar asm", col_svfp}
};
static Variant copy_variants[] = {
    {"C reference", copy_ref}, {"optimized C", copy_c}, {"ARMv6K LDM/STM asm", copy_asm}
};

/* ------------------------------------------------------------------------- */
/* Verification helpers                                                      */
/* ------------------------------------------------------------------------- */
static int same_i16(const int16_t *a, const int16_t *b, int n) {
    return memcmp(a, b, (size_t)n * sizeof(int16_t)) == 0;
}
static int close_f32(const float *a, const float *b, int n) {
    for (int i = 0; i < n; i++) {
        float d = fabsf(a[i] - b[i]);
        if (d > 1e-4f * (1.0f + fabsf(b[i]))) return 0;
    }
    return 1;
}
static void reset_mix_buf(void) { memcpy(mix_out, mix_initial_out, sizeof mix_out); }

static int verify_mix(Variant *v, int count, int *pass) {
    reset_mix_buf();
    v[0].fn();
    memcpy(mix_golden, mix_out, sizeof mix_out);
    for (int i = 0; i < count; i++) {
        reset_mix_buf(); v[i].fn(); pass[i] = same_i16(mix_out, mix_golden, 160);
    }
    return pass[0];
}
static int verify_il(Variant *v, int count, int *pass) {
    memset(il_out, 0xA5, sizeof il_out); v[0].fn();
    memcpy(il_golden, il_out, sizeof il_out);
    for (int i = 0; i < count; i++) {
        memset(il_out, 0xA5, sizeof il_out); v[i].fn();
        pass[i] = same_i16(il_out, il_golden, 320);
    }
    return pass[0];
}
static void reset_res_buf(void) { memset(res_out, 0, sizeof res_out); }
static int verify_res(Variant *v, int count, int *pass) {
    reset_res_buf(); v[0].fn();
    memcpy(res_golden, res_out, sizeof res_out);
    res_acc_golden = res_acc; res_ptr_golden = (uintptr_t)res_ret;
    for (int i = 0; i < count; i++) {
        reset_res_buf(); v[i].fn();
        pass[i] = same_i16(res_out, res_golden, 160) && res_acc == res_acc_golden &&
                  (uintptr_t)res_ret == res_ptr_golden;
    }
    return pass[0];
}
static int verify_env(Variant *v, int count, int *pass) {
    reset_env_buffers(); v[0].fn();
    memcpy(env_g_d0, env_d0, sizeof env_d0); memcpy(env_g_d1, env_d1, sizeof env_d1);
    memcpy(env_g_w0, env_w0, sizeof env_w0); memcpy(env_g_w1, env_w1, sizeof env_w1);
    env_t_g[0] = env_args.t[0]; env_t_g[1] = env_args.t[1];
    env_r_g[0] = env_args.rate[0]; env_r_g[1] = env_args.rate[1];
    for (int i = 0; i < count; i++) {
        reset_env_buffers(); v[i].fn();
        pass[i] = same_i16(env_d0, env_g_d0, 160) && same_i16(env_d1, env_g_d1, 160) &&
                  same_i16(env_w0, env_g_w0, 160) && same_i16(env_w1, env_g_w1, 160) &&
                  env_args.t[0] == env_t_g[0] && env_args.t[1] == env_t_g[1] &&
                  env_args.rate[0] == env_r_g[0] && env_args.rate[1] == env_r_g[1];
    }
    return pass[0];
}
static int verify_mtx(Variant *v, int count, int *pass) {
    v[0].fn(); memcpy(mat_golden, mat_out, sizeof mat_out);
    for (int i = 0; i < count; i++) {
        v[i].fn(); pass[i] = close_f32(&mat_out[0][0], &mat_golden[0][0], 16);
    }
    return pass[0];
}
static int verify_vec(Variant *v, int count, int *pass) {
    /* Use a vector independent of the matrix. */
    static const float tv[3] = {1.5f, -2.25f, 3.0f};
    vec_m[3][0] = tv[0]; vec_m[3][1] = tv[1]; vec_m[3][2] = tv[2];
    v[0].fn(); memcpy(vec_golden, vec_out, sizeof vec_out);
    for (int i = 0; i < count; i++) {
        v[i].fn(); pass[i] = close_f32(vec_out, vec_golden, 3);
    }
    return pass[0];
}
static int verify_vtx(Variant *v, int count, int *pass) {
    v[0].fn(); memcpy(vtx_golden, vtx_out, sizeof vtx_out);
    for (int i = 0; i < count; i++) {
        v[i].fn(); pass[i] = close_f32(&vtx_out[0][0], &vtx_golden[0][0], (int)(VTX_N * 4));
    }
    return pass[0];
}
static int verify_tex_sw(Variant *v, int count, int *pass, unsigned out_bytes) {
    memset(tex_out, 0xA5, out_bytes); v[0].fn(); memcpy(tex_golden, tex_out, out_bytes);
    for (int i = 0; i < count; i++) {
        memset(tex_out, 0xA5, out_bytes); v[i].fn();
        pass[i] = memcmp(tex_out, tex_golden, out_bytes) == 0;
    }
    return pass[0];
}
static int verify_tex_rgba(Variant *v, int count, int *pass) {
    return verify_tex_sw(v, count, pass, TEX_W * TEX_H * 4);
}
static int verify_tex_565(Variant *v, int count, int *pass) {
    return verify_tex_sw(v, count, pass, TEX_W * TEX_H * 2);
}
static int verify_choose(Variant *v, int count, int *pass) {
    v[0].fn(); unsigned golden = tex_choose_result;
    for (int i = 0; i < count; i++) {
        tex_choose_result = 0xffffffffu; v[i].fn(); pass[i] = tex_choose_result == golden;
    }
    return pass[0];
}
static int verify_col(Variant *v, int count, int *pass) {
    memset(col_out, 0xA5, sizeof col_out); v[0].fn(); memcpy(col_golden, col_out, sizeof col_out);
    for (int i = 0; i < count; i++) {
        memset(col_out, 0xA5, sizeof col_out); v[i].fn();
        pass[i] = memcmp(col_out, col_golden, sizeof col_out) == 0;
    }
    return pass[0];
}
static int verify_copy(Variant *v, int count, int *pass) {
    memset(copy_dst, 0xA5, sizeof copy_dst); v[0].fn(); memcpy(copy_golden, copy_dst, sizeof copy_dst);
    for (int i = 0; i < count; i++) {
        memset(copy_dst, 0xA5, sizeof copy_dst); v[i].fn();
        pass[i] = memcmp(copy_dst, copy_golden, sizeof copy_dst) == 0;
    }
    return pass[0];
}

/* ------------------------------------------------------------------------- */
/* Cache flush / timing                                                      */
/* ------------------------------------------------------------------------- */
#define MAX_FLUSH_RANGES 8
static const void *flush_addr[MAX_FLUSH_RANGES];
static size_t flush_len[MAX_FLUSH_RANGES];
static int flush_count;
static uint8_t *evict_buf;
static size_t evict_size;
static double timer_overhead;

static void flush_add(const void *p, size_t n) {
    if (flush_count < MAX_FLUSH_RANGES) {
        flush_addr[flush_count] = p;
        flush_len[flush_count] = n;
        flush_count++;
    }
}
static void flush_data_cache(void) {
    for (int i = 0; i < flush_count; i++) {
        uint32_t a = (uint32_t)(uintptr_t)flush_addr[i] & ~31u;
        uint32_t e = ((uint32_t)(uintptr_t)flush_addr[i] + (uint32_t)flush_len[i] + 31u) & ~31u;
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE, a, e - a);
    }
    if (evict_buf && evict_size) {
        volatile uint8_t *p = evict_buf;
        for (size_t i = 0; i < evict_size; i += 64) p[i] ^= 1;
    }
}
static void __attribute__((noinline)) empty_fn(void) { __asm__ volatile("" ::: "memory"); }
static void sort_doubles(double *a, int n) {
    for (int i = 1; i < n; i++) {
        double v = a[i]; int j = i - 1;
        while (j >= 0 && a[j] > v) { a[j + 1] = a[j]; j--; }
        a[j + 1] = v;
    }
}
static void measure_warm(void (*fn)(void), double *median, double *minimum) {
    fn(); /* warm instruction cache and data */
    uint32_t iters = 1;
    for (;;) {
        uint64_t t0 = svcGetSystemTick();
        for (uint32_t i = 0; i < iters; i++) fn();
        uint64_t dt = svcGetSystemTick() - t0;
        if ((double)dt >= TARGET_WARM_TICKS || iters >= (1u << 20)) break;
        double scale = dt ? (TARGET_WARM_TICKS / (double)dt) : 8.0;
        if (scale > 4.0) scale = 4.0;
        uint32_t next = (uint32_t)((double)iters * scale) + 1u;
        if (next <= iters) next = iters + 1u;
        iters = next;
    }
    double vals[WARM_TRIALS];
    for (int t = 0; t < WARM_TRIALS; t++) {
        uint64_t t0 = svcGetSystemTick();
        for (uint32_t i = 0; i < iters; i++) fn();
        uint64_t dt = svcGetSystemTick() - t0;
        vals[t] = (double)dt / (double)iters;
    }
    sort_doubles(vals, WARM_TRIALS);
    *minimum = vals[0];
    *median = vals[WARM_TRIALS / 2];
}
static void measure_cold(void (*fn)(void), double *median, double *minimum) {
    double vals[COLD_TRIALS];
    fn(); /* run once so the code path is faulted in */
    for (int t = 0; t < COLD_TRIALS; t++) {
        flush_data_cache();
        uint64_t t0 = svcGetSystemTick();
        fn();
        uint64_t dt = svcGetSystemTick() - t0;
        double per = (double)dt - timer_overhead;
        if (per < 0.5) per = 0.5;
        vals[t] = per;
    }
    sort_doubles(vals, COLD_TRIALS);
    *minimum = vals[0];
    *median = vals[COLD_TRIALS / 2];
}
static double ticks_to_us(double ticks) {
    return ticks / (double)SYSCLOCK_ARM11 * 1e6;
}

/* ------------------------------------------------------------------------- */
/* Kernel cases                                                              */
/* ------------------------------------------------------------------------- */
typedef struct {
    const char *name;
    const char *workload;
    void (*setup_flush)(void);
    int (*verify)(Variant *, int, int *);
    Variant *variants;
    int variant_count;
} KernelCase;

static void flush_mix(void) { flush_count = 0; flush_add(mix_in, sizeof mix_in); flush_add(mix_out, sizeof mix_out); }
static void flush_il(void) { flush_count = 0; flush_add(il_l, sizeof il_l); flush_add(il_r, sizeof il_r); flush_add(il_out, sizeof il_out); }
static void flush_res(void) { flush_count = 0; flush_add(res_in, sizeof res_in); flush_add(res_out, sizeof res_out); flush_add(&res_acc, sizeof res_acc); flush_add(res_table, sizeof res_table); }
static void flush_env(void) {
    flush_count = 0; flush_add(env_in, sizeof env_in); flush_add(env_d0, sizeof env_d0);
    flush_add(env_d1, sizeof env_d1); flush_add(env_w0, sizeof env_w0);
    flush_add(env_w1, sizeof env_w1); flush_add(&env_args, sizeof env_args);
}
static void flush_mtx(void) { flush_count = 0; flush_add(mat_a, sizeof mat_a); flush_add(mat_b, sizeof mat_b); flush_add(mat_out, sizeof mat_out); }
static void flush_vec(void) { flush_count = 0; flush_add(vec_m, sizeof vec_m); flush_add(vec_out, sizeof vec_out); }
static void flush_vtx(void) { flush_count = 0; flush_add(vtx_m, sizeof vtx_m); flush_add(vtx_xyz, sizeof vtx_xyz); flush_add(vtx_out, sizeof vtx_out); }
static void flush_tex_rgba(void) { flush_count = 0; flush_add(tex_rgba, sizeof tex_rgba); flush_add(tex_out, TEX_W * TEX_H * 4); }
static void flush_tex_565(void) { flush_count = 0; flush_add(tex_rgba, sizeof tex_rgba); flush_add(tex_out, TEX_W * TEX_H * 2); }
static void flush_choose(void) { flush_count = 0; flush_add(tex_choose_rgba, sizeof tex_choose_rgba); }
static void flush_col(void) { flush_count = 0; flush_add(col_tri, sizeof col_tri); flush_add(col_pts, sizeof col_pts); flush_add(col_out, sizeof col_out); }
static void flush_copy(void) { flush_count = 0; flush_add(copy_src, sizeof copy_src); flush_add(copy_dst, sizeof copy_dst); }

static KernelCase kernel_cases[] = {
    {"mix_gain", "aMixImpl: 160 int16 samples, gain 23000", flush_mix, verify_mix, mix_variants, 3},
    {"interleave", "aInterleaveImpl: 160 mono frames -> 320 int16 stereo", flush_il, verify_il, il_variants, 3},
    {"resample", "aResampleImpl: 160 outputs, 4-tap Q15 FIR, pitch 0x8000", flush_res, verify_res, res_variants, 3},
    {"envmix", "aEnvMixerImpl: 160 samples, 2 envelopes, dry+wet", flush_env, verify_env, env_variants, 3},
    {"mtx4_mul", "4x4 float matrix multiply (one call)", flush_mtx, verify_mtx, mtx_variants, 4},
    {"mtx4_vec", "4x4 float matrix * vec3 transform (one call)", flush_vec, verify_vec, vec_variants, 3},
    {"vtx_batch", "256 vertices, 4x4 matrix -> clip4 batch", flush_vtx, verify_vtx, vtx_variants, 4},
    {"tex_swizzle_rgba8", "128x128 RGBA8 Morton swizzle (64 KiB out)", flush_tex_rgba, verify_tex_rgba, tex_sw_variants, 3},
    {"tex_swizzle_rgb565", "128x128 RGBA8 -> Morton RGB565 (32 KiB out)", flush_tex_565, verify_tex_565, tex_565_variants, 2},
    {"tex_choose_format", "128x128 RGBA8 lossless format scan", flush_choose, verify_choose, choose_variants, 2},
    {"collision_tri2d", "256 points vs one 2D triangle", flush_col, verify_col, col_variants, 3},
    {"memcpy", "4096-byte aligned copy", flush_copy, verify_copy, copy_variants, 3},
};
#define KERNEL_COUNT ((int)(sizeof kernel_cases / sizeof kernel_cases[0]))

static void run_case(int idx) {
    KernelCase *kc = &kernel_cases[idx];
    Variant *variants = kc->variants;
    int count = kc->variant_count;
    int pass[8] = {0};
    kc->setup_flush();
    say("%s", "");
    say("------------------------------------------------------------");
    say("[%d/%d] %s", idx + 1, KERNEL_COUNT, kc->name);
    say("workload: %s", kc->workload);
    int ok = kc->verify(variants, count, pass);
    int passed = 0;
    for (int i = 0; i < count; i++) passed += pass[i] ? 1 : 0;
    say("correctness: %s (%d/%d implementations pass)", passed == count ? "PASS" : "FAIL",
        passed, count);
    for (int i = 0; i < count; i++)
        if (!pass[i]) say("  FAIL: %s", variants[i].name);
    if (!ok) say("  reference failed; skipping timing for this kernel");
    double ref_warm_med = 0, ref_cold_med = 0;
    for (int i = 0; i < count; i++) {
        if (!pass[i]) continue;
        if (g_cancelled) break;
        say("  measuring %s ...", variants[i].name);
        double w_med, w_min, c_med, c_min;
        measure_warm(variants[i].fn, &w_med, &w_min);
        measure_cold(variants[i].fn, &c_med, &c_min);
        if (i == 0) { ref_warm_med = w_med; ref_cold_med = c_med; }
        double wr = (w_med > 0 && ref_warm_med > 0) ? ref_warm_med / w_med : 0;
        double cr = (c_med > 0 && ref_cold_med > 0) ? ref_cold_med / c_med : 0;
        say("    %-20s warm: med %9.1f ticks (%7.2f us) min %9.1f ratio %5.2fx",
            variants[i].name, w_med, ticks_to_us(w_med), w_min, wr);
        say("    %-20s cold: med %9.1f ticks (%7.2f us) min %9.1f ratio %5.2fx",
            "", c_med, ticks_to_us(c_med), c_min, cr);
    }
}

/* ------------------------------------------------------------------------- */
/* Hardware detection and menu                                               */
/* ------------------------------------------------------------------------- */
static const char *model_name(unsigned m) {
    switch (m) {
    case CFG_MODEL_3DS: return "Old 3DS";
    case CFG_MODEL_3DSXL: return "Old 3DS XL";
    case CFG_MODEL_2DS: return "Old 2DS";
    case CFG_MODEL_N3DS: return "New 3DS";
    case CFG_MODEL_N3DSXL: return "New 3DS XL";
    case CFG_MODEL_N2DSXL: return "New 2DS XL";
    default: return "Unknown";
    }
}
static unsigned detect_model(int *is_new) {
    unsigned model = 0xff;
    bool newer = false;
    if (R_SUCCEEDED(cfguInit())) {
        u8 m = 0xff;
        if (R_SUCCEEDED(CFGU_GetSystemModel(&m))) model = m;
        cfguExit();
    }
    if (R_SUCCEEDED(APT_CheckNew3DS(&newer))) *is_new = newer ? 1 : 0;
    else *is_new = (model == CFG_MODEL_N3DS || model == CFG_MODEL_N3DSXL ||
                    model == CFG_MODEL_N2DSXL) ? 1 : 0;
    if (model == 0xff) model = *is_new ? CFG_MODEL_N3DS : CFG_MODEL_3DS;
    return model;
}

static unsigned g_model;
static int g_is_new;
static char g_config_desc[160];


static void write_report_header(void) {
    say("ARM11 Kernel Benchmark Report");
    say("Console model: %s (CFG model %u)", model_name(g_model), g_model);
    say("New 3DS detected: %s", g_is_new ? "yes" : "no");
    say("CPU clock configuration: %s", g_config_desc);
    say("Timer: svcGetSystemTick at %u Hz (SYSCLOCK_ARM11); us = ticks / 268.111456",
        (unsigned)SYSCLOCK_ARM11);
    say("Build gates: integer=%s; VFP=%s", arm11_asm_mode(), arm11_vfp_mode());
    say("Timing: warm = min/median of %d trials after adaptive warmup;", WARM_TRIALS);
    say("         cold = min/median of %d single calls after data-cache flush", COLD_TRIALS);
    say("         and a buffered eviction walk (up to 4 MiB), minus calibrated overhead.");
    say("Ratios = C reference median / implementation median (>1.00 means faster).");
    say("Correctness is verified on this console before timing each implementation.");
    say("VFP short-vector results are hardware-verified here; Unicorn cannot emulate them.");
}

static void run_all(void) {
    g_cancelled = 0;
    consoleClear();
    int opened = open_report("w");
    if (!opened) printf("WARNING: cannot open report file.\n%s\n\n", report_status);
    write_report_header();
    for (int i = 0; i < KERNEL_COUNT; i++) {
        if (g_cancelled) break;
        run_case(i);
        hidScanInput();
        if ((hidKeysDown() | hidKeysHeld()) & KEY_B) {
            g_cancelled = 1;
            say("%s", "");
            say("Cancelled by user between tests.");
        }
        gspWaitForVBlank();
    }
    say("%s", "");
    say(g_cancelled ? "Run cancelled." : "Run complete.");
    if (opened && !report_failed) say("Report saved: %s", report_path_used);
    else say("Report NOT saved: %s", report_status);
    close_report();
    say("Press A or B to return to the menu.");
    while (aptMainLoop()) {
        hidScanInput();
        u32 k = hidKeysDown();
        if (k & (KEY_A | KEY_B)) break;
        gspWaitForVBlank();
    }
}

static void run_single(int idx) {
    g_cancelled = 0;
    consoleClear();
    int opened = open_report("w");
    if (!opened) printf("WARNING: cannot open report file.\n%s\n\n", report_status);
    write_report_header();
    run_case(idx);
    say("%s", "");
    if (opened && !report_failed) say("Report saved: %s", report_path_used);
    else say("Report NOT saved: %s", report_status);
    close_report();
    say("Press A or B to return to the menu.");
    while (aptMainLoop()) {
        hidScanInput();
        u32 k = hidKeysDown();
        if (k & (KEY_A | KEY_B)) break;
        gspWaitForVBlank();
    }
}

static void draw_menu(int sel) {
    consoleClear();
    printf("ARM11 Optimization Benchmark\n");
    printf("%s | %s\n", model_name(g_model), g_config_desc);
    if (report_ready) printf("Report: %s\n\n", report_path_used);
    else printf("Report: NOT AVAILABLE (%s)\n\n", report_status);
    printf("%s Run all benchmarks\n", sel == 0 ? ">" : " ");
    for (int i = 0; i < KERNEL_COUNT; i++) {
        printf("%s %s\n", sel == i + 1 ? ">" : " ", kernel_cases[i].name);
    }
    printf("\nD-pad: select  A: run  START: exit\n");
    printf("During a run, hold B to cancel between tests.\n");
    printf("Each test verifies correctness before timing.\n");
}

int main(void) {
    gfxInitDefault();
    osSetSpeedupEnable(true);
    g_model = detect_model(&g_is_new);
    if (g_is_new) {
        snprintf(g_config_desc, sizeof g_config_desc,
                 "New 3DS speedup requested (804 MHz CPU + L2 cache)");
    } else {
        snprintf(g_config_desc, sizeof g_config_desc,
                 "Old 3DS fixed clock (268 MHz; speedup unavailable)");
    }
    consoleInit(GFX_TOP, NULL);
    /* libctru mounts sdmc automatically; no explicit fsInit/fsExit needed. */
    int report_probe = open_report("w");
    if (report_probe) {
        report_write("ARM11 benchmark report (no run yet)\n");
        close_report();
    }

    setup_data();
    evict_size = 4u * 1024u * 1024u;
    evict_buf = (uint8_t *)malloc(evict_size);
    if (!evict_buf) { evict_size = 2u * 1024u * 1024u; evict_buf = (uint8_t *)malloc(evict_size); }
    if (!evict_buf) { evict_size = 1u * 1024u * 1024u; evict_buf = (uint8_t *)malloc(evict_size); }
    if (evict_buf) memset(evict_buf, 0x11, evict_size);
    else evict_size = 0;

    /* Calibrate the empty function-call + timer overhead for cold trials. */
    {
        double v[21];
        for (int i = 0; i < 21; i++) {
            uint64_t t0 = svcGetSystemTick();
            empty_fn();
            uint64_t dt = svcGetSystemTick() - t0;
            v[i] = (double)dt;
        }
        sort_doubles(v, 21);
        timer_overhead = v[10];
    }

    printf("Detecting console and measuring timer overhead...\n");
    printf("%s\n%s\n", model_name(g_model), g_config_desc);
    if (report_probe) printf("Report path ready: %s\n", report_path_used);
    else printf("Report path FAILED: %s\n", report_status);
    printf("Ready. Press A to continue.");
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_A) break;
        gspWaitForVBlank();
    }

    int sel = 0;
    int running = 1;
    int need_redraw = 1;
    while (running && aptMainLoop()) {
        if (need_redraw) { draw_menu(sel); need_redraw = 0; }
        hidScanInput();
        u32 down = hidKeysDown();
        if (down & KEY_DOWN) { sel = (sel + 1) % (KERNEL_COUNT + 1); need_redraw = 1; }
        if (down & KEY_UP) { sel = (sel + KERNEL_COUNT) % (KERNEL_COUNT + 1); need_redraw = 1; }
        if (down & KEY_A) {
            if (sel == 0) run_all();
            else run_single(sel - 1);
            need_redraw = 1;
            consoleClear();
        }
        if (down & KEY_START) running = 0;
        gspWaitForVBlank();
    }

    close_report();
    free(evict_buf);
    gfxExit();
    return 0;
}
