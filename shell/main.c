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

#include <stdint.h>

#include "common/hardware/hwregs.h"
#include "common/hardware/pcsxhw.h"
#include "common/syscalls/syscalls.h"
#include "shell/cdrom.h"
#include "shell/gpu.h"

/* Mipsync: the boot shell is a plain text log instead of the PCSX-Redux
   animation. It prints the hardware it runs on and each step of the CD
   check as it happens, then hands over to the game. It plays no sound. */

/* A 5x7 font, uppercase only (lowercase is printed as uppercase). The
   digits and letters are the Mipsync PS1 runtime's built-in UI font. */
static const char c_glyphChars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ .:-/(),>_=[]\\;+!?%'";
static const uint8_t c_glyphs[][7] = {
    {0x0e, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0e}, {0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e},
    {0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f}, {0x1e, 0x01, 0x01, 0x0e, 0x01, 0x01, 0x1e},
    {0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02}, {0x1f, 0x10, 0x10, 0x1e, 0x01, 0x01, 0x1e},
    {0x0e, 0x10, 0x10, 0x1e, 0x11, 0x11, 0x0e}, {0x1f, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    {0x0e, 0x11, 0x11, 0x0e, 0x11, 0x11, 0x0e}, {0x0e, 0x11, 0x11, 0x0f, 0x01, 0x01, 0x0e},
    {0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}, {0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e},
    {0x0e, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0e}, {0x1e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1e},
    {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f}, {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10},
    {0x0e, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0f}, {0x11, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11},
    {0x0e, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e}, {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0c},
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f},
    {0x11, 0x1b, 0x15, 0x15, 0x11, 0x11, 0x11}, {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11},
    {0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e}, {0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10, 0x10},
    {0x0e, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0d}, {0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11},
    {0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e}, {0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x0a, 0x04},
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x1b, 0x11}, {0x11, 0x11, 0x0a, 0x04, 0x0a, 0x11, 0x11},
    {0x11, 0x11, 0x0a, 0x04, 0x04, 0x04, 0x04}, {0x1f, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1f},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* space */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x0c, 0x0c}, /* . */
    {0x00, 0x0c, 0x0c, 0x00, 0x0c, 0x0c, 0x00}, /* : */
    {0x00, 0x00, 0x00, 0x1f, 0x00, 0x00, 0x00}, /* - */
    {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10}, /* / */
    {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02}, /* ( */
    {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08}, /* ) */
    {0x00, 0x00, 0x00, 0x00, 0x0c, 0x04, 0x08}, /* , */
    {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08}, /* > */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1f}, /* _ */
    {0x00, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x00}, /* = */
    {0x0e, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0e}, /* [ */
    {0x0e, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0e}, /* ] */
    {0x10, 0x10, 0x08, 0x04, 0x02, 0x01, 0x01}, /* \ */
    {0x00, 0x0c, 0x0c, 0x00, 0x0c, 0x04, 0x08}, /* ; */
    {0x00, 0x04, 0x04, 0x1f, 0x04, 0x04, 0x00}, /* + */
    {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04}, /* ! */
    {0x0e, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04}, /* ? */
    {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03}, /* % */
    {0x04, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00}, /* ' */
};
#define GLYPH_COUNT ((int)(sizeof(c_glyphs) / sizeof(c_glyphs[0])))

/* The glyphs live in VRAM beside the framebuffer, 40 to a row of 6x8 cells,
   and are drawn at twice their size. */
#define FONT_VRAM_X 640
#define FONT_PER_ROW 40
#define FONT_W (FONT_PER_ROW * 6)
#define FONT_H 16
#define CELL_W 12
#define CELL_H 18
#define MARGIN_X 24
#define MARGIN_Y 24
#define COLUMNS ((WIDTH - 2 * MARGIN_X) / CELL_W)
#define ROWS ((HEIGHT - 2 * MARGIN_Y) / CELL_H)

static const union Color c_black = {.r = 0, .g = 0, .b = 0};
static const union Color c_white = {.r = 235, .g = 235, .b = 235};
static const union Color c_grey = {.r = 150, .g = 150, .b = 150};
static const union Color c_green = {.r = 110, .g = 220, .b = 120};
static const union Color c_red = {.r = 240, .g = 90, .b = 80};

struct Line {
    char text[COLUMNS + 1];
    union Color color;
};

static struct Line s_lines[ROWS];
static int s_lineCount = 0;
/* Lines waiting to be printed, one every few frames, like a terminal. */
static struct Line s_pending[16];
static int s_pendingCount = 0;

static int glyphIndex(char c) {
    if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    for (int i = 0; i < GLYPH_COUNT; i++)
        if (c_glyphChars[i] == c) return i;
    return 36; /* space */
}

static void uploadFont() {
    static uint16_t pixels[FONT_W * FONT_H];
    for (int i = 0; i < FONT_W * FONT_H; i++) pixels[i] = 0;
    for (int g = 0; g < GLYPH_COUNT; g++) {
        int ox = (g % FONT_PER_ROW) * 6, oy = (g / FONT_PER_ROW) * 8;
        for (int y = 0; y < 7; y++)
            for (int x = 0; x < 5; x++)
                if (c_glyphs[g][y] & (0x10 >> x)) pixels[(oy + y) * FONT_W + ox + x] = 0x7fff;
    }
    /* Only a command's first word waits for the GPU: the "ready for a
       command" status bit stays clear while it takes the rest. */
    sendGPUData(0xa0000000);
    GPU_DATA = FONT_VRAM_X;
    GPU_DATA = FONT_W | FONT_H << 16;
    const uint32_t *words = (const uint32_t *)pixels;
    for (int i = 0; i < FONT_W * FONT_H / 2; i++) GPU_DATA = words[i];
    flushGPUCache();
}

static void drawChar(int x, int y, char c, union Color color) {
    int g = glyphIndex(c);
    if (g == 36) return;
    const uint32_t u0 = (g % FONT_PER_ROW) * 6, v0 = (g / FONT_PER_ROW) * 8;
    const uint32_t u1 = u0 + 5, v1 = v0 + 7;
    const uint32_t page = (FONT_VRAM_X / 64) | (2 << 7); /* 15-bit texels */
    /* Texture modulation: 128 keeps the white texels at full white. */
    sendGPUData(0x2c000000 | (color.r >> 1) | (color.g >> 1) << 8 | (color.b >> 1) << 16);
    GPU_DATA = (uint16_t)x | (uint32_t)y << 16;
    GPU_DATA = u0 | v0 << 8;
    GPU_DATA = (uint16_t)(x + 10) | (uint32_t)y << 16;
    GPU_DATA = u1 | v0 << 8 | page << 16;
    GPU_DATA = (uint16_t)x | (uint32_t)(y + 14) << 16;
    GPU_DATA = u0 | v1 << 8;
    GPU_DATA = (uint16_t)(x + 10) | (uint32_t)(y + 14) << 16;
    GPU_DATA = u1 | v1 << 8;
}

static void drawRect(int x0, int y0, int x1, int y1, union Color c) {
    sendGPUData(0x28000000 | c.r | c.g << 8 | c.b << 16);
    GPU_DATA = (uint16_t)x0 | (uint32_t)y0 << 16;
    GPU_DATA = (uint16_t)x1 | (uint32_t)y0 << 16;
    GPU_DATA = (uint16_t)x0 | (uint32_t)y1 << 16;
    GPU_DATA = (uint16_t)x1 | (uint32_t)y1 << 16;
}

static void copyText(char *dst, const char *a, const char *b) {
    int n = 0;
    while (a && *a && n < COLUMNS) dst[n++] = *a++;
    while (b && *b && n < COLUMNS) dst[n++] = *b++;
    dst[n] = 0;
}

/* Queue "<label><text>". */
static void print(const char *label, const char *text, union Color color) {
    if (s_pendingCount >= (int)(sizeof(s_pending) / sizeof(s_pending[0]))) return;
    struct Line *line = &s_pending[s_pendingCount++];
    copyText(line->text, label, text);
    line->color = color;
}

static void flushOne() {
    if (!s_pendingCount) return;
    if (s_lineCount == ROWS) {
        for (int i = 1; i < ROWS; i++) s_lines[i - 1] = s_lines[i];
        s_lineCount--;
    }
    s_lines[s_lineCount++] = s_pending[0];
    for (int i = 1; i < s_pendingCount; i++) s_pending[i - 1] = s_pending[i];
    s_pendingCount--;
}

static void render(unsigned frame, unsigned fps) {
    for (int i = 0; i < s_lineCount; i++) {
        const char *t = s_lines[i].text;
        for (int c = 0; t[c]; c++) drawChar(MARGIN_X + c * CELL_W, MARGIN_Y + i * CELL_H, t[c], s_lines[i].color);
    }
    /* A blinking block cursor below the last line. */
    if (s_lineCount < ROWS && (frame / (fps / 2)) % 2 == 0) {
        int y = MARGIN_Y + s_lineCount * CELL_H;
        drawRect(MARGIN_X, y, MARGIN_X + 10, y + 14, c_grey);
    }
}


/* Log each CD step. The drive moves through several within a frame, so
   this also runs while waiting for the vertical blank. */
static void logStep() {
    static int lastStep = -1;
    int step = cdStep();
    if (step == lastStep) return;
    lastStep = step;
    const char *name = cdStepName(step);
    if (!name) return;
    union Color color = c_grey;
    if (isCDSuccess()) color = isCDAudio() ? c_red : c_green;
    print("CD-ROM ", name, color);
}

static void idle() {
    checkCD(0);
    logStep();
}

static void formatUnsigned(char *out, unsigned v) {
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = '0' + v % 10;
        v /= 10;
    } while (v);
    while (n) *out++ = tmp[--n];
    *out = 0;
}

int main() {
    ramsyscall_printf("*** OpenBIOS Mipsync shell - starting ***\n");
    int wasLocked = enterCriticalSection();
    int isPAL = (*((char *)0xbfc7ff52) == 'E');
    unsigned fps = isPAL ? 50 : 60;
    initGPU(isPAL);
    initCD();
    uploadFont();
    flip(0, c_black);
    enableDisplay();

    print("", "MIPSYNC PS1 BIOS - OPENBIOS (PCSX-REDUX FORK)", c_white);
    print("", "", c_grey);
    print("CPU    ", "R3000A 33.8688 MHZ", c_grey);
    print("VIDEO  ", isPAL ? "PAL 50 HZ" : "NTSC 60 HZ", c_grey);
    print("CD-ROM ", "CHECKING DISC", c_grey);

    unsigned frame = 0;
    unsigned lastRetries = 0;
    int reportedError = 0;
    int bootFrames = -1;
    while (1) {
        checkCD(fps);
        logStep();
        unsigned retries = cdRetries();
        if (retries != lastRetries && retries) {
            lastRetries = retries;
            char text[24];
            copyText(text, "RETRY ", 0);
            formatUnsigned(text + 6, retries);
            print("CD-ROM ", text, c_red);
        }
        if (isCDError() && !reportedError) {
            reportedError = 1;
            print("CD-ROM ", "NO DISC OR UNREADABLE DISC", c_red);
            pcsx_message("Invalid disc inserted, or no disc.\nUse File->Open ISO to insert a valid PlayStation disc.");
        } else if (!isCDError() && reportedError) {
            reportedError = 0;
        }
        if (isCDSuccess() && !isCDAudio() && bootFrames < 0) {
            ramsyscall_printf("*** Data is acceptable, booting now. ***\n");
            print("BOOT   ", "LOADING CDROM:SYSTEM.CNF", c_white);
            bootFrames = 0;
        }
        /* Leave once the boot line has been on screen for a moment. */
        if (bootFrames >= 0 && !s_pendingCount && ++bootFrames > (int)(fps / 2)) break;

        if (frame % 3 == 0) flushOne();
        waitVSync(1, idle);
        flip(0, c_black);
        render(frame, fps);
        frame++;
    }
    flip(0, c_black);
    if (!wasLocked) leaveCriticalSection();
}
