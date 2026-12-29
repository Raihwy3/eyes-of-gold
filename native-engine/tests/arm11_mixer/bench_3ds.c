/* Standalone 3DS benchmark: ARM11 mixer kernels against the C reference.
 * Build with tools/build_arm11_mixer_bench.py, copy the 3DSX to the SD card
 * and run it in Homebrew Launcher. Results print on screen and are also
 * written to sdmc:/3ds/eog-arm11-bench/arm11-mixer.txt when the SD is writable. */
#include <3ds.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "native_arm11_mixer.h"

extern void ref_mix(const int16_t *in, int16_t *out, uint32_t count, int32_t gain);
extern void ref_interleave(const int16_t *l, const int16_t *r, int16_t *out, uint32_t count);

__attribute__((noinline)) static void asm_mix(const int16_t *in, int16_t *out,
                                              uint32_t count, int32_t gain) {
    native_mix_loop(in, out, count, gain);
}
__attribute__((noinline)) static void asm_interleave(const int16_t *l, const int16_t *r,
                                                     int16_t *out, uint32_t count) {
    native_interleave_loop(l, r, out, count);
}

#define MAXN 2048
static int16_t in_buf[MAXN], out_a[MAXN], out_b[MAXN], l_buf[MAXN], r_buf[MAXN];
static int16_t il_a[2 * MAXN], il_b[2 * MAXN];
static FILE *logf;

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    printf("%s\n", line);
    if (logf) { fputs(line, logf); fputc('\n', logf); fflush(logf); }
}

static uint32_t rng_state = 0xC0FFEEu;
static uint32_t rnd(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}

static int same(const int16_t *a, const int16_t *b, int n) {
    return memcmp(a, b, (size_t)n * sizeof(int16_t)) == 0;
}

static int run_checks(void) {
    for (uint32_t n = 0; n <= 300; n++) {
        int32_t gain = (int16_t)(uint16_t)rnd();
        /* Odd n uses pointers that are 2 mod 4, so both paths are tested. */
        unsigned off = n & 1u;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t v = rnd();
            in_buf[i] = (int16_t)(v & 0xffff);
            out_a[i] = out_b[i] = (int16_t)((v >> 16) & 0xffff);
            l_buf[i] = (int16_t)(rnd() & 0xffff);
            r_buf[i] = (int16_t)(rnd() & 0xffff);
        }
        memset(il_a, 0x5a, 4 * (n + 1));
        memset(il_b, 0x5a, 4 * (n + 1));
        asm_mix(in_buf + off, out_a + off, n, gain);
        ref_mix(in_buf + off, out_b + off, n, gain);
        if (!same(out_a + off, out_b + off, (int)n)) {
            say("FAIL mix n=%u", (unsigned)n);
            return 1;
        }
        asm_interleave(l_buf + off, r_buf + off, il_a + 2 * off, n);
        ref_interleave(l_buf + off, r_buf + off, il_b + 2 * off, n);
        if (!same(il_a + 2 * off, il_b + 2 * off, (int)(2 * n))) {
            say("FAIL interleave n=%u", (unsigned)n);
            return 1;
        }
    }
    say("Self-check vs C reference (n=0..300, aligned and 2-byte-only): PASS");
    return 0;
}

typedef void (*mix_fn)(const int16_t *, int16_t *, uint32_t, int32_t);
typedef void (*il_fn)(const int16_t *, const int16_t *, int16_t *, uint32_t);

static uint64_t time_mix(mix_fn fn, uint32_t n, uint32_t iters, int32_t gain) {
    uint64_t best = ~(uint64_t)0;
    for (int trial = 0; trial < 5; trial++) {
        uint64_t t0 = svcGetSystemTick();
        for (uint32_t i = 0; i < iters; i++) fn(in_buf, out_a, n, gain);
        uint64_t dt = svcGetSystemTick() - t0;
        if (dt < best) best = dt;
    }
    return best;
}

static uint64_t time_il(il_fn fn, uint32_t n, uint32_t iters) {
    uint64_t best = ~(uint64_t)0;
    for (int trial = 0; trial < 5; trial++) {
        uint64_t t0 = svcGetSystemTick();
        for (uint32_t i = 0; i < iters; i++) fn(l_buf, r_buf, il_a, n);
        uint64_t dt = svcGetSystemTick() - t0;
        if (dt < best) best = dt;
    }
    return best;
}

int main(void) {
    gfxInitDefault();
    consoleInit(GFX_TOP, NULL);
    fsInit();
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/eog-arm11-bench", 0777);
    logf = fopen("sdmc:/3ds/eog-arm11-bench/arm11-mixer.txt", "w");

    for (uint32_t i = 0; i < MAXN; i++) {
        in_buf[i] = (int16_t)(rnd() & 0xffff);
        out_a[i] = out_b[i] = (int16_t)(rnd() & 0xffff);
        l_buf[i] = (int16_t)(rnd() & 0xffff);
        r_buf[i] = (int16_t)(rnd() & 0xffff);
    }

    say("ARM11 mixer kernel benchmark (min of 5 trials)");
    say("Note the console model (Old or New 3DS) with the results.");
    say("Ticks are svcGetSystemTick; compare the C/asm ratio.");
    if (!run_checks()) {
        static const uint32_t sizes[] = {16, 160, 1024};
        for (unsigned s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
            uint32_t n = sizes[s];
            uint32_t iters = 16000000u / n;
            int32_t gain = 23000;
            uint64_t am = time_mix(asm_mix, n, iters, gain);
            uint64_t cm = time_mix(ref_mix, n, iters, gain);
            uint64_t ai = time_il(asm_interleave, n, iters);
            uint64_t ci = time_il(ref_interleave, n, iters);
            say("n=%4u  aMix: C=%llu asm=%llu ratio=%.2fx  |  aInterleave: C=%llu asm=%llu ratio=%.2fx",
                (unsigned)n, (unsigned long long)cm, (unsigned long long)am,
                (double)cm / (double)am,
                (unsigned long long)ci, (unsigned long long)ai,
                (double)ci / (double)ai);
        }
        say("Keep asm only where ratio > 1.00 on the target console.");
    }
    say("Press START to exit.");
    if (logf) fclose(logf);
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gspWaitForVBlank();
    }
    fsExit();
    gfxExit();
    return 0;
}
