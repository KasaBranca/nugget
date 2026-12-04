/*

MIT License

Copyright (c) 2021 PCSX-Redux authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

*/

#include "common/hardware/hwregs.h"
#include "common/hardware/pcsxhw.h"
#include "common/syscalls/syscalls.h"
#include "shell/cdrom.h"
#include "shell/dcos.h"
#include "shell/gpu.h"
#include "shell/math.h"
#include "shell/mipsync_brand.h"
#include "shell/spu.h"

/* Mipsync: the boot shell shows the Mipsync logo instead of the PCSX-Redux
   cube. The logo's four bars assemble one after another, the wordmark fades
   in below, a sheen sweeps across the bars with each idle ping, and on a
   valid disc the logo flashes and fades to black before the game boots.
   Without a disc the bars turn grey and the teal square pulses red. */

/* The logo on its 256-unit grid (the shipped icon), drawn LOGO_SIZE pixels
   wide in the 640x480 frame. */
#define LOGO_SIZE 176
#define LOGO_X (WIDTH / 2 - LOGO_SIZE / 2)
#define LOGO_Y 104
#define LOGO(u) ((u) * LOGO_SIZE / 256)

/* The wordmark's texels in the brand image, uploaded beside the framebuffer
   and drawn at twice their size. */
#define BRAND_VRAM_X 640
#define WORD_U 28
#define WORD_V 66
#define WORD_W 104
#define WORD_H 30
#define WORD_Y (LOGO_Y + LOGO_SIZE + 40)

static const union Color c_black = {.r = 0, .g = 0, .b = 0};
static const union Color c_white = {.r = 255, .g = 255, .b = 255};
static const union Color c_yellow = {.r = 247, .g = 197, .b = 33};
static const union Color c_red = {.r = 239, .g = 24, .b = 33};
static const union Color c_teal = {.r = 41, .g = 181, .b = 164};
static const union Color c_blue = {.r = 0, .g = 131, .b = 197};
static const union Color c_grey = {.r = 64, .g = 66, .b = 72};

static unsigned s_FPS = 0;
static unsigned s_frame = 0;   /* frames since start */
static int s_sweep = -1;       /* frames into the current sheen, -1: none */
static int s_errorMix = 0;     /* 0..256: towards the no-disc look */
static int s_errorTarget = 0;
static int s_bootFrames = -1;  /* frames into the boot outro, -1: idle */

/* Times are given in 60ths of a second and scaled to the video rate. */
static unsigned frames(unsigned sixtieths) { return sixtieths * s_FPS / 60; }

/* 0..256 progress of an animation starting at `start`, lasting `length`. */
static int progress(unsigned now, unsigned start, unsigned length) {
    start = frames(start);
    length = frames(length);
    if (now <= start) return 0;
    if (now >= start + length) return 256;
    return (int)((now - start) * 256 / length);
}

/* Ease out with a small overshoot (back easing), 256 = 1. */
static int easeOutBack(int t) {
    int u = t - 256;
    int u2 = (u * u) >> 8;
    int u3 = (u2 * u) >> 8;
    return 256 + ((692 * u3) >> 8) + ((436 * u2) >> 8);
}

static int easeOut(int t) {
    int u = 256 - t;
    return 256 - ((u * u) >> 8);
}

static union Color mix(union Color a, union Color b, int p) {
    if (p < 0) p = 0;
    if (p > 256) p = 256;
    union Color r;
    r.r = a.r + (((int)b.r - a.r) * p >> 8);
    r.g = a.g + (((int)b.g - a.g) * p >> 8);
    r.b = a.b + (((int)b.b - a.b) * p >> 8);
    return r;
}

/* Only a command's first word waits for the GPU: the "ready for a command"
   status bit stays clear while it takes the rest of a command. */
static void drawRect(int x0, int y0, int x1, int y1, union Color c) {
    if (x1 <= x0 || y1 <= y0) return;
    sendGPUData(0x28000000 | c.r | c.g << 8 | c.b << 16);
    GPU_DATA = (uint16_t)x0 | (uint32_t)(uint16_t)y0 << 16;
    GPU_DATA = (uint16_t)x1 | (uint32_t)(uint16_t)y0 << 16;
    GPU_DATA = (uint16_t)x0 | (uint32_t)(uint16_t)y1 << 16;
    GPU_DATA = (uint16_t)x1 | (uint32_t)(uint16_t)y1 << 16;
}

/* A logo-grid rectangle. */
static void drawLogoRect(int u0, int v0, int u1, int v1, union Color c) {
    drawRect(LOGO_X + LOGO(u0), LOGO_Y + LOGO(v0), LOGO_X + LOGO(u1), LOGO_Y + LOGO(v1), c);
}

static void uploadBrand() {
    uint32_t rowWords[MIPSYNC_BOOT_BRAND_WIDTH / 2];
    uint16_t *row = (uint16_t *)rowWords;
    unsigned run = 0, remaining = 0;
    uint16_t color = 0;
    const unsigned runs = sizeof(k_mipsync_boot_brand_runs) / sizeof(k_mipsync_boot_brand_runs[0]);
    sendGPUData(0xa0000000);
    GPU_DATA = BRAND_VRAM_X;
    GPU_DATA = MIPSYNC_BOOT_BRAND_WIDTH | MIPSYNC_BOOT_BRAND_HEIGHT << 16;
    for (unsigned y = 0; y < MIPSYNC_BOOT_BRAND_HEIGHT; y++) {
        for (unsigned x = 0; x < MIPSYNC_BOOT_BRAND_WIDTH; x++) {
            if (!remaining && run < runs) {
                color = k_mipsync_boot_brand_runs[run][0];
                remaining = k_mipsync_boot_brand_runs[run++][1];
            }
            row[x] = remaining ? color : 0;
            if (remaining) remaining--;
        }
        for (unsigned i = 0; i < MIPSYNC_BOOT_BRAND_WIDTH / 2; i++) GPU_DATA = rowWords[i];
    }
    flushGPUCache();
}

/* The wordmark, modulated by `level` (128 = as uploaded). */
static void drawWordmark(int level) {
    if (level <= 0) return;
    if (level > 128) level = 128;
    const int x0 = WIDTH / 2 - WORD_W, x1 = WIDTH / 2 + WORD_W;
    const int y0 = WORD_Y, y1 = WORD_Y + WORD_H * 2;
    const uint32_t page = (BRAND_VRAM_X / 64) | (2 << 7); /* 15-bit texels */
    const uint32_t u0 = WORD_U, v0 = WORD_V, u1 = WORD_U + WORD_W, v1 = WORD_V + WORD_H;
    sendGPUData(0x2c000000 | level | level << 8 | level << 16);
    GPU_DATA = (uint16_t)x0 | (uint32_t)y0 << 16;
    GPU_DATA = u0 | v0 << 8;
    GPU_DATA = (uint16_t)x1 | (uint32_t)y0 << 16;
    GPU_DATA = u1 | v0 << 8 | page << 16;
    GPU_DATA = (uint16_t)x0 | (uint32_t)y1 << 16;
    GPU_DATA = u0 | v1 << 8;
    GPU_DATA = (uint16_t)x1 | (uint32_t)y1 << 16;
    GPU_DATA = u1 | v1 << 8;
}

/* Intro: 0-21 yellow column, 12-30 its arm, 20-40 red, 30-50 blue,
   42-66 teal square, 60-90 wordmark (60ths of a second). */
#define INTRO_LENGTH 96

static int introDone() { return s_frame >= frames(INTRO_LENGTH); }

/* Brightening of a bar centred at `u` while the sheen passes, 0..256. */
static int sheen(int u) {
    if (s_sweep < 0) return 0;
    int x = -64 + s_sweep * (256 + 128) / (int)frames(40);
    int d = u - x;
    if (d < 0) d = -d;
    return d >= 48 ? 0 : (48 - d) * 160 / 48;
}

static union Color barColor(union Color base, int u) {
    union Color c = mix(base, c_grey, s_errorMix);
    c = mix(c, c_white, sheen(u));
    if (s_bootFrames >= 0) {
        int flash = progress(s_bootFrames, 0, 12);
        int fade = progress(s_bootFrames, 12, 36);
        c = mix(c, c_white, flash - easeOut(fade));
        c = mix(c, c_black, easeOut(fade));
    }
    return c;
}

static void render() {
    unsigned t = s_frame;
    /* The yellow column rises from the bottom, then its arm reaches right. */
    int column = easeOutBack(progress(t, 0, 21));
    int arm = easeOutBack(progress(t, 12, 18));
    int red = easeOutBack(progress(t, 20, 20));
    int blue = easeOutBack(progress(t, 30, 20));
    int teal = easeOutBack(progress(t, 42, 24));

    drawLogoRect(0, 256 - 256 * column / 256, 51, 256, barColor(c_yellow, 26));
    if (arm > 0) drawLogoRect(51, 0, 51 + 51 * arm / 256, 52, barColor(c_yellow, 76));
    drawLogoRect(102, 256 - 204 * red / 256, 154, 256, barColor(c_red, 128));
    drawLogoRect(205, 256 - 204 * blue / 256, 256, 256, barColor(c_blue, 230));

    /* The teal square drops in from above, then floats gently. */
    if (teal > 0) {
        int drop = (256 - teal) * -180 / 256;
        int bob = introDone() ? (dSin((t - frames(INTRO_LENGTH)) * DC_2PI / (s_FPS * 2)) >> 16) * 3 >> 8 : 0;
        union Color c = barColor(c_teal, 180);
        if (s_errorMix > 0) {
            int pulse = 128 + (dSin(t * DC_2PI / s_FPS) >> 17);
            c = mix(c, mix(c_red, c_grey, 256 - pulse), s_errorMix);
        }
        int y = LOGO(drop) + bob;
        drawRect(LOGO_X + LOGO(154), LOGO_Y + y, LOGO_X + LOGO(205), LOGO_Y + LOGO(52) + y, c);
    }

    int word = 128 * easeOut(progress(t, 60, 30)) / 256;
    word -= word * s_errorMix / 512;
    if (s_bootFrames >= 0) word -= word * easeOut(progress(s_bootFrames, 12, 36)) / 256;
    drawWordmark(word);
}

static void step() {
    s_frame++;
    if (s_sweep >= 0 && ++s_sweep > (int)frames(40)) s_sweep = -1;
    if (s_bootFrames >= 0) s_bootFrames++;
    int speed = 1024 / s_FPS; /* a quarter second */
    if (s_errorMix < s_errorTarget) s_errorMix = s_errorMix + speed > s_errorTarget ? s_errorTarget : s_errorMix + speed;
    if (s_errorMix > s_errorTarget) s_errorMix = s_errorMix - speed < s_errorTarget ? s_errorTarget : s_errorMix - speed;
    /* A ping and a sheen every five seconds while waiting. */
    if (introDone() && s_bootFrames < 0 && !s_errorTarget &&
        (s_frame - frames(INTRO_LENGTH)) % (5 * s_FPS) == s_FPS) {
        s_sweep = 0;
        spuSchedulePing();
    }
}

static void idle() {
    checkCD(0);
    checkSPU();
}

int main() {
    ramsyscall_printf("*** OpenBIOS Mipsync shell - starting ***\n");
    int wasLocked = enterCriticalSection();
    int isPAL = (*((char *)0xbfc7ff52) == 'E');
    s_FPS = isPAL ? 50 : 60;
    generateCosTable();
    initGPU(isPAL);
    initSPU();
    initCD();
    uploadBrand();
    enableDisplay();
    int wasError = 0;
    int wasSuccess = 0;
    int scheduleBoot = 0;
    while (1) {
        if (scheduleBoot && introDone() && s_bootFrames < 0) {
            s_bootFrames = 0;
            spuScheduleOutro();
        }
        if (s_bootFrames >= (int)frames(60)) break;
        step();
        checkCD(s_FPS);
        int isError = isCDError();
        int isSuccess = isCDSuccess();
        if (isError && !wasError) {
            wasError = 1;
            s_errorTarget = 256;
            s_sweep = -1;
            spuScheduleError();
            pcsx_message("Invalid disc inserted, or no disc.\nUse File->Open ISO to insert a valid PlayStation disc.");
        } else if (isSuccess && !wasSuccess) {
            wasSuccess = 1;
            if (!isCDAudio()) {
                ramsyscall_printf("*** Data is acceptable, booting now. ***\n");
                scheduleBoot = 1;
            }
        } else if (!isError && wasError) {
            wasError = 0;
            s_errorTarget = 0;
            spuScheduleIdle();
        }
        waitVSync(1, idle);
        flip(0, c_black);
        render();
    }
    uninitSPU();
    if (!wasLocked) leaveCriticalSection();
}
