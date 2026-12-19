////////////////////////////////////////////////////////////////////////////////////////
//
// gpu.c: software model of the Vircon32 GPU
//
// Keeps a 640x360 RGB framebuffer and carries out the GPU_Command port commands
// (clear screen, draw region with optional zoom and/or rotation). The geometry,
// the sampling corrections, the pixel-capacity accounting and the three blending
// modes follow DesktopEmulator (ConsoleLogic/V32GPU.cpp, Emulator/VideoOutput.cpp).
// Sampling is nearest-neighbour, as the emulator configures OpenGL.
//
// gpu_screenshot() writes the framebuffer as an RGB PNG using stored (uncompressed)
// deflate blocks, so no PNG/zlib/GD library is needed.
//
////////////////////////////////////////////////////////////////////////////////////////
#include "defines.h"
#include <regex.h>
#include "globals.h"
#include "ioports.h"
#include "vtex.h"
#include "biosfont.h"
#include <math.h>
#include <time.h>

#define  GPU_SCREEN_W            640
#define  GPU_SCREEN_H            360
#define  GPU_SCREEN_PIXELS       (GPU_SCREEN_W * GPU_SCREEN_H)
#define  GPU_TEXTURE_SIZE        1024.0f
#define  GPU_CAPACITY            (9 * GPU_SCREEN_PIXELS)
#define  GPU_SCALING_PENALTY     0.15f
#define  GPU_ROTATION_PENALTY    0.25f
#define  GPU_CLEAR_PENALTY       (-0.50f)

static uint8_t  framebuffer[GPU_SCREEN_H][GPU_SCREEN_W][3];

////////////////////////////////////////////////////////////////////////////////////////
//
// highlight: screenshot overlay. Regions named by the user (texture:region) leave the
// outline of every quad drawn from them in a list; gpu_screenshot() paints the outlines
// onto the copy it writes. The framebuffer, and so the machine, never sees them.
// An outline lives until the screen is cleared or two frames have passed.
//
#define  HL_MAX_REGIONS   512
#define  HL_MAX_BOXES     512

typedef struct { int32_t tex; int32_t region; uint32_t rgb; } hlreg_t;
typedef struct { float x[4]; float y[4]; uint32_t rgb; uint32_t frame; } hlbox_t;

static hlreg_t   hl_reg[HL_MAX_REGIONS];
static int       hl_nreg      = 0;
static hlbox_t   hl_box[HL_MAX_BOXES];
static int       hl_nbox      = 0;
static int       hl_head      = 0;                       // ring when full
static uint32_t  hl_frame     = 0;
static int       hl_enabled   = TRUE;

//
// screengrid: a light grid over the screenshot, to judge where things were drawn.
// noextra: screenshots are plain (grid and outlines stay set but are not painted)
//
static int       grid_on      = FALSE;
static int       grid_dx      = 40;                      // 640/40 = 16 columns, 360/40 = 9 rows: square cells
static int       grid_dy      = 40;
static uint32_t  grid_rgb     = 0x00FF00;
static int       grid_alpha   = 55;                      // percent
static int       grid_labels  = TRUE;                    // pixel coordinates on the lines
static int       noextra      = FALSE;

////////////////////////////////////////////////////////////////////////////////////////
//
// Pixels. The framebuffer is only ever looked at by a screenshot or a save state, so the
// pixel work is deferred: what a draw or a clear would paint is queued (pend[]) and painted,
// in order, when something asks for the framebuffer (gpu_flush) or when the queue is full.
// The result is exactly what painting at once would give. A clear that overwrites every
// pixel (opaque, not additive/subtractive) makes everything queued before it unnecessary, so
// a program that clears the screen every frame never has anything to paint but its last frame.
// Under --turbo the older half of a full queue is dropped instead of painted (gpu_skipped
// counts the draws).
//
// The arithmetic below is the arithmetic of the original per-pixel blend() in the same order
// (so the same floats): the speedups are the same results reached with fewer steps (a
// transparent source leaves the pixel alone, an opaque one replaces it, the per-channel
// colour products come from a table). Do not build this with -ffast-math or -march=native:
// fused multiply-adds would change the last bit of some pixels.
//
#define  PEND_MAX   16384

typedef struct
{
    uint8_t   clear;                 // 1 = fill the screen with colour 'mult'
    int32_t   seltex;
    int32_t   mode;
    uint32_t  mult;
    float     vx[4];
    float     vy[4];
    float     tminx, tmaxx, tminy, tmaxy;
} pend_t;

static pend_t    pend[PEND_MAX];
static uint32_t  pend_n         = 0;
uint8_t          gpu_eager      = FALSE;       // --gpu-eager: paint every command at once
uint8_t          gpu_turbo      = FALSE;       // --turbo: half of a full queue is dropped, not painted
uint64_t         gpu_skipped    = 0;           // draws dropped that way

static inline __attribute__((always_inline)) void  blend_px (uint8_t *dst, float r, float g, float b, float a, int32_t mode)
{
    float  src[3]  = { r, g, b };
    float  v       = 0.0f;
    int    i       = 0;

    if (a == 0.0f)
    {
        return;                                        // nothing is added, subtracted or mixed in
    }
    for (i = 0; i < 3; i = i + 1)
    {
        switch (mode)
        {
            case GPUBlendingMode_Add:
                v = dst[i] + src[i] * a;
                break;
            case GPUBlendingMode_Subtract:
                v = dst[i] - src[i] * a;
                break;
            default: // alpha
                v = (a == 1.0f) ? src[i] : (src[i] * a + dst[i] * (1.0f - a));
                break;
        }
        if (v < 0.0f)   v = 0.0f;
        if (v > 255.0f) v = 255.0f;
        dst[i] = (uint8_t) (v + 0.5f);
    }
}

//
// per-channel products of the multiply colour: lut_c[k][v] = v * mult_k / 255 and lut_a[v] =
// (v / 255) * (mult_a / 255), the floats the per-pixel formulas give. Rebuilt when the colour changes.
//
static float     lut_c[3][256];
static float     lut_a[256];
static uint32_t  lut_mult   = 0;
static uint8_t   lut_ok     = FALSE;

static void  lut_build (uint32_t mult)
{
    float  m[3]  = { (float) (mult & 0xFF), (float) ((mult >> 8) & 0xFF), (float) ((mult >> 16) & 0xFF) };
    float  ma    = (float) (mult >> 24);
    int    v     = 0;
    int    k     = 0;

    if ((lut_ok == TRUE) && (lut_mult == mult))
    {
        return;
    }
    for (v = 0; v < 256; v = v + 1)
    {
        for (k = 0; k < 3; k = k + 1)
        {
            lut_c[k][v]  = (float) v * m[k] / 255.0f;
        }
        lut_a[v]  = ((float) v / 255.0f) * (ma / 255.0f);
    }
    lut_mult  = mult;
    lut_ok    = TRUE;
}

static uint32_t  gpu_texel (const vtex_t *tex, int x, int y);

static void  pend_fill (uint32_t  c,  int32_t  mode)
{
    uint8_t  *dst  = &framebuffer[0][0][0];
    float     a    = (float) (c >> 24) / 255.0f;
    int       n    = 0;

    if ((a == 1.0f) && (mode != GPUBlendingMode_Add) && (mode != GPUBlendingMode_Subtract))
    {
        uint8_t  r  = (uint8_t) (c & 0xFF);
        uint8_t  g  = (uint8_t) ((c >> 8) & 0xFF);
        uint8_t  b  = (uint8_t) ((c >> 16) & 0xFF);

        for (n = 0; n < GPU_SCREEN_PIXELS; n = n + 1)
        {
            dst[3 * n]      = r;
            dst[3 * n + 1]  = g;
            dst[3 * n + 2]  = b;
        }
        return;
    }
    for (n = 0; n < GPU_SCREEN_PIXELS; n = n + 1)
    {
        blend_px (dst + 3 * n, (float) (c & 0xFF), (float) ((c >> 8) & 0xFF), (float) ((c >> 16) & 0xFF), a, mode);
    }
}

//
// the texel array of a texture: a pointer to the data_t of its first texel when all
// wide * high texels are in the page, else NULL (then every texel is looked up on its own)
//
static const data_t  *tex_base (const vtex_t *tex)
{
    uint32_t  page  = (tex -> offset & V32_PAGE_MASK) >> 28;
    uint64_t  off   = (tex -> offset & 0x0FFFFFFF);
    uint64_t  n     = (uint64_t) tex -> wide * tex -> high;

    if ((memory + page) -> data == NULL)                           return (NULL);
    if (n == 0)                                                    return (NULL);
    if (off + n > (uint64_t) (memory + page) -> size + (memory + page) -> extra)  return (NULL);
    return ((memory + page) -> data + off);
}

static inline __attribute__((always_inline)) uint32_t  tex_at (const vtex_t *tex, const data_t *tb, int x, int y)
{
    if ((x < 0) || (y < 0) || (x >= tex -> wide) || (y >= tex -> high))
    {
        return (0);
    }
    if (tb != NULL)
    {
        return ((tb + (size_t) y * tex -> wide + x) -> value.raw);
    }
    return (gpu_texel (tex, x, y));
}

//
// paint one queued draw: the rasterization the original gpu_draw_impl did inline. The pixel
// centre (x + 0.5, y + 0.5) is expressed as P = V0 + s (V1-V0) + t (V2-V0) and is inside
// when 0 <= s,t < 1; the texel is that of (u, v) = lerp (s, t) of the region corners.
//
static void  pend_draw (const pend_t *p)
{
    const vtex_t  *tex   = NULL;
    const data_t  *tb    = NULL;
    const float   *vx    = p -> vx;
    const float   *vy    = p -> vy;
    float          e1x   = vx[1] - vx[0];
    float          e1y   = vy[1] - vy[0];
    float          e2x   = vx[2] - vx[0];
    float          e2y   = vy[2] - vy[0];
    float          det   = e1x * e2y - e1y * e2x;
    float          lox   = vx[0];
    float          hix   = vx[0];
    float          loy   = vy[0];
    float          hiy   = vy[0];
    int            x0    = 0;
    int            x1    = 0;
    int            y0    = 0;
    int            y1    = 0;
    int            x     = 0;
    int            y     = 0;
    int            i     = 0;
    int32_t        mode  = p -> mode;
    float          tminx = p -> tminx, tmaxx = p -> tmaxx, tminy = p -> tminy, tmaxy = p -> tmaxy;

    if (p -> seltex == -1)
    {
        tex = bios_vtex;
    }
    else if ((p -> seltex >= 0) && (cart_vtex != NULL) && ((uint32_t) p -> seltex < cart_vtex -> qty))
    {
        tex = cart_vtex + p -> seltex;
    }
    if ((tex == NULL) || (tex -> size == 0))
    {
        return;
    }
    tb  = tex_base (tex);
    lut_build (p -> mult);

    for (i = 1; i < 4; i = i + 1)
    {
        if (vx[i] < lox) lox = vx[i];
        if (vx[i] > hix) hix = vx[i];
        if (vy[i] < loy) loy = vy[i];
        if (vy[i] > hiy) hiy = vy[i];
    }
    x0 = (int) floorf (lox);  if (x0 < 0) x0 = 0;
    y0 = (int) floorf (loy);  if (y0 < 0) y0 = 0;
    x1 = (int) ceilf  (hix);  if (x1 > GPU_SCREEN_W) x1 = GPU_SCREEN_W;
    y1 = (int) ceilf  (hiy);  if (y1 > GPU_SCREEN_H) y1 = GPU_SCREEN_H;
    if ((x0 >= x1) || (y0 >= y1))
    {
        return;
    }

    if ((e1y == 0.0f) && (e2x == 0.0f))
    {
        //
        // axis-aligned (no rotation): s depends only on the column and t only on the row
        // (the terms with e1y and e2x are +-0), so find the source column of every pixel
        // column and the source row of every pixel row once
        //
        int  colx[GPU_SCREEN_W];
        int  rowy[GPU_SCREEN_H];

        for (x = x0; x < x1; x = x + 1)
        {
            float  dx  = ((float) x + 0.5f) - vx[0];
            float  s   = (dx * e2y - 0.0f) / det;

            colx[x]  = ((s < 0.0f) || (s >= 1.0f)) ? -1 : (int) floorf (tminx + s * (tmaxx - tminx));
        }
        for (y = y0; y < y1; y = y + 1)
        {
            float  dy  = ((float) y + 0.5f) - vy[0];
            float  t   = (e1x * dy - 0.0f) / det;

            rowy[y]  = ((t < 0.0f) || (t >= 1.0f)) ? -1 : (int) floorf (tminy + t * (tmaxy - tminy));
        }
        for (y = y0; y < y1; y = y + 1)
        {
            uint8_t  *row  = &framebuffer[y][0][0];
            int       ty   = rowy[y];

            if ((ty < 0) || (ty >= tex -> high))
            {
                continue;                                    // outside the texture: transparent, nothing to paint
            }
            for (x = x0; x < x1; x = x + 1)
            {
                int       tx  = colx[x];
                uint32_t  c   = 0;

                if ((tx < 0) || (tx >= tex -> wide))
                {
                    continue;
                }
                c  = (tb != NULL) ? (tb + (size_t) ty * tex -> wide + tx) -> value.raw : gpu_texel (tex, tx, ty);
                if ((c >> 24) == 0)
                {
                    continue;                                // a = 0: the pixel is left as it is, in every mode
                }
                blend_px (row + 3 * x, lut_c[0][c & 0xFF], lut_c[1][(c >> 8) & 0xFF], lut_c[2][(c >> 16) & 0xFF],
                          lut_a[c >> 24], mode);
            }
        }
        return;
    }

    for (y = y0; y < y1; y = y + 1)
    {
        for (x = x0; x < x1; x = x + 1)
        {
            float     dx  = ((float) x + 0.5f) - vx[0];
            float     dy  = ((float) y + 0.5f) - vy[0];
            float     s   = (dx * e2y - dy * e2x) / det;
            float     t   = (e1x * dy - e1y * dx) / det;
            float     u   = 0.0f;
            float     v   = 0.0f;
            uint32_t  c   = 0;

            if ((s < 0.0f) || (s >= 1.0f) || (t < 0.0f) || (t >= 1.0f))
            {
                continue;
            }
            u  = tminx + s * (tmaxx - tminx);
            v  = tminy + t * (tmaxy - tminy);
            c  = tex_at (tex, tb, (int) floorf (u), (int) floorf (v));
            if ((c >> 24) == 0)
            {
                continue;
            }
            blend_px (&framebuffer[y][x][0], lut_c[0][c & 0xFF], lut_c[1][(c >> 8) & 0xFF], lut_c[2][(c >> 16) & 0xFF],
                      lut_a[c >> 24], mode);
        }
    }
}

//
// gpu_flush(): paint what is queued. Called before the framebuffer is read, and by the
// loaders before the textures a queued draw refers to are replaced
//
void  gpu_flush (void)
{
    uint32_t  n  = 0;

    for (n = 0; n < pend_n; n = n + 1)
    {
        if (pend[n].clear == TRUE)  pend_fill (pend[n].mult, pend[n].mode);
        else                        pend_draw (pend + n);
    }
    pend_n  = 0;
}

static pend_t  *pend_next (void)
{
    if (pend_n == PEND_MAX)
    {
        if (gpu_turbo == TRUE)
        {
            // the older half goes: the newest draws, many frames of them, are what a picture shows
            // of a program that paints over its whole screen instead of clearing it
            gpu_skipped  = gpu_skipped + (PEND_MAX / 2);
            pend_n       = PEND_MAX - (PEND_MAX / 2);
            memmove (pend, pend + (PEND_MAX / 2), pend_n * sizeof (pend_t));
        }
        else
        {
            gpu_flush ();
        }
    }
    return (pend + pend_n++);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// gpu_clear(): fill the framebuffer with the clear color, blended like any draw
//
static void  gpu_clear (void)
{
    uint32_t  c     = (uint32_t) IPORTGET(GPU_ClearColor);
    int32_t   mode  = IPORTGET(GPU_ActiveBlending);
    pend_t   *q     = NULL;

    perf_gpu_clear ();
    hl_nbox  = 0;                                        // what was drawn is gone
    hl_head  = 0;

    if (((c >> 24) == 255) && (mode != GPUBlendingMode_Add) && (mode != GPUBlendingMode_Subtract))
    {
        pend_n  = 0;                                     // every pixel is replaced: the queue is moot
    }
    else if ((c >> 24) == 0)
    {
        return;                                          // no change at all
    }
    q         = pend_next ();
    q -> clear  = TRUE;
    q -> mult   = c;
    q -> mode   = mode;
}

////////////////////////////////////////////////////////////////////////////////////////
//
// gpu_reset(): power-on state of the framebuffer (black)
//
void  gpu_reset (void)
{
    pend_n  = 0;
    memset (framebuffer, 0, sizeof (framebuffer));
}

////////////////////////////////////////////////////////////////////////////////////////
//
// The host-cost model of the V32TRACE recorder (GBtoV32's emulator-v32trace.patch,
// V32GPU::StatQuad/StatClear/StatChange): it changes nothing, it counts the quads a frame
// draws and the batches the DesktopEmulator's video queue (20 quads) has to send for them.
// A batch ends when the queue is full, when the screen is cleared, or when the selected
// texture, the multiply colour or the blending mode really changes while quads wait.
//
uint32_t  gpustat_quads    = 0;
uint32_t  gpustat_flushes  = 0;
uint32_t  gpustat_pending  = 0;

void  gpustat_change (void)
{
    if (gpustat_pending > 0)
    {
        gpustat_flushes  = gpustat_flushes + 1;
        gpustat_pending  = 0;
    }
}

static void  gpustat_quad (void)
{
    gpustat_quads    = gpustat_quads + 1;
    gpustat_pending  = gpustat_pending + 1;
    if (gpustat_pending >= 20)
    {
        gpustat_flushes  = gpustat_flushes + 1;
        gpustat_pending  = 0;
    }
}

////////////////////////////////////////////////////////////////////////////////////////
//
// gpu_new_frame(): restore the per-frame drawing capacity
//
void  gpu_new_frame (void)
{
    SYSPORTSET(GPU_RemainingPixels, GPU_CAPACITY);
    hl_frame         = hl_frame + 1;
    gpustat_quads    = 0;                        // the video queue is emptied at the end of a frame
    gpustat_flushes  = 0;
    gpustat_pending  = 0;
}

////////////////////////////////////////////////////////////////////////////////////////
//
// gpu_texel(): fetch pixel (x, y) of the selected texture as 0xAABBGGRR, or 0 if
// outside the texture
//
static uint32_t  gpu_texel (const vtex_t *tex, int x, int y)
{
    word_t  *w  = NULL;

    if ((x < 0) || (y < 0) || (x >= tex -> wide) || (y >= tex -> high))
    {
        return (0);
    }
    w  = memory_texel (tex -> offset + (uint32_t) y * tex -> wide + (uint32_t) x);
    return ((w == NULL) ? 0 : w -> raw);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// The text console. Draws with the BIOS texture (id -1) are also kept as characters, so
// that a text interface can be read (and shown on a terminal) without looking at pixels.
// Two layouts are recognized, both with region = character code:
//
//   BIOS      the BIOS font as print_at() lays it out: regions 14-255, 10x20 pixel
//             cells, 64x18 characters
//   v32term   the 80x24 terminal of v32c++'s libc: 8x15 pixel cells, glyphs drawn
//             slightly scaled from regions the library defines on the BIOS texture
//             (body 256+C, shade blocks 769-776); the cell's background is a "paper"
//             draw (region 768) that comes first, so it blanks the cell. Tail
//             regions (512+C, 1024+C) are the descenders of the same character
//
// The layout that was drawn to last is the one shown. ClearScreen empties both.
//
#define  CON_A_COLS  64
#define  CON_A_ROWS  18
#define  CON_B_COLS  80
#define  CON_B_ROWS  24

//
// A cell: the character and the colors it was drawn with. Colors are the GPU's
// multiply color (0xAABBGGRR); the foreground is the glyph draw's, the background the
// "paper" draw's (v32term). Alpha is ignored.
//
typedef struct
{
    uint8_t   ch;
    uint32_t  fg;
    uint32_t  bg;
} ccell_t;

#define  CON_WHITE  0xFFFFFFFFu

static ccell_t   console_a[CON_A_ROWS][CON_A_COLS];
static ccell_t   console_b[CON_B_ROWS][CON_B_COLS];
static uint8_t   console_use_b  = FALSE;
uint32_t         console_gen    = 0;           // changes whenever the text or its colors do

int8_t           console_color   = -1;         // -1 unset (tty: auto, dump: none), 0 none, 1 16, 2 256, 3 true
uint32_t         console_cursor  = 0;          // 0xAABBGGRR, 0 = leave the guest's color
uint8_t          console_cursor_codes[8] = { 20 };
int              console_ncursor = 1;

static void  console_cell (ccell_t *c, uint8_t ch, uint32_t fg, int setbg, uint32_t bg)
{
    fg  = fg & 0x00FFFFFF;
    bg  = bg & 0x00FFFFFF;
    if ((c -> ch != ch) || (c -> fg != fg) || ((setbg != 0) && (c -> bg != bg)))
    {
        c -> ch  = ch;
        c -> fg  = fg;
        if (setbg != 0)  c -> bg  = bg;
        console_gen  = console_gen + 1;
    }
}

static void  console_put (int32_t region, int32_t x, int32_t y, uint32_t mult)
{
    if ((x < 0) || (y < 0))
    {
        return;
    }
    if ((region >= 14) && (region <= 255))
    {
        if (((x % 10) == 0) && ((y % 20) == 0) && ((x / 10) < CON_A_COLS) && ((y / 20) < CON_A_ROWS))
        {
            console_use_b  = FALSE;
            console_cell (&console_a[y / 20][x / 10], (uint8_t) region, mult, 0, 0);
        }
        return;
    }
    if (((x % 8) != 0) || ((y % 15) != 0) || ((x / 8) >= CON_B_COLS) || ((y / 15) >= CON_B_ROWS))
    {
        return;
    }
    if (region == 768)                                   // paper: the cell starts blank
    {
        console_use_b  = TRUE;
        console_cell (&console_b[y / 15][x / 8], 0, CON_WHITE, 1, mult);
    }
    else if ((region >= 256 + 14) && (region <= 256 + 255))
    {
        console_use_b  = TRUE;
        console_cell (&console_b[y / 15][x / 8], (uint8_t) (region - 256), mult, 0, 0);
    }
    else if ((region >= 769) && (region <= 776))        // shade blocks 17-20
    {
        console_use_b  = TRUE;
        console_cell (&console_b[y / 15][x / 8], (uint8_t) (17 + (region - 769) / 2), mult, 0, 0);
    }
}

static void  console_clear (void)
{
    memset (console_a, 0, sizeof (console_a));
    memset (console_b, 0, sizeof (console_b));
    console_gen  = console_gen + 1;
}

static const ccell_t *console_cells (int *rows, int *cols)
{
    if (console_use_b == TRUE)
    {
        *rows  = CON_B_ROWS;
        *cols  = CON_B_COLS;
        return (&console_b[0][0]);
    }
    *rows  = CON_A_ROWS;
    *cols  = CON_A_COLS;
    return (&console_a[0][0]);
}

//
// gpu_console_utf8(): the text of a BIOS font code, as UTF-8; returns the byte count
//
static int  console_utf8 (uint8_t c, char *out)
{
    uint16_t  u  = (c == 0) ? ' ' : (c >= 32 && c < 127) ? c : 0;
    int       k  = 0;

    if ((u == 0) && (c != 0))
    {
        for (k = 0; k < (int) BIOS_CHARS; k = k + 1)
        {
            if (bios_chars[k].code == c)  { u = bios_chars[k].unicode;  break; }
        }
        if (u == 0)  u = '?';
    }
    if (u < 0x80)   { out[0] = (char) u;  return (1); }
    if (u < 0x800)  { out[0] = (char) (0xC0 | (u >> 6));  out[1] = (char) (0x80 | (u & 0x3F));  return (2); }
    out[0] = (char) (0xE0 | (u >> 12));  out[1] = (char) (0x80 | ((u >> 6) & 0x3F));  out[2] = (char) (0x80 | (u & 0x3F));
    return (3);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// Colors on a terminal. No curses library is needed: all the terminal is asked for is
// SGR color sequences, and the three levels every modern terminal knows are produced
// directly (16 colors, the 256 color cube and grays, 24 bit). A GPU color is brought
// to the nearest color of the level by distance in RGB.
//
static const uint8_t  ansi16[16][3] =
{
    {   0,   0,   0 }, { 205,   0,   0 }, {   0, 205,   0 }, { 205, 205,   0 },
    {   0,   0, 238 }, { 205,   0, 205 }, {   0, 205, 205 }, { 229, 229, 229 },
    { 127, 127, 127 }, { 255,   0,   0 }, {   0, 255,   0 }, { 255, 255,   0 },
    {  92,  92, 255 }, { 255,   0, 255 }, {   0, 255, 255 }, { 255, 255, 255 }
};

static int  dist2 (int r, int g, int b, int pr, int pg, int pb)
{
    return ((r - pr) * (r - pr) + (g - pg) * (g - pg) + (b - pb) * (b - pb));
}

static int  nearest16 (uint32_t c)
{
    int  r = (int) (c & 0xFF), g = (int) ((c >> 8) & 0xFF), b = (int) ((c >> 16) & 0xFF);
    int  i = 0, best = 0, bd = 1 << 30, d = 0;

    for (i = 0; i < 16; i = i + 1)
    {
        d  = dist2 (r, g, b, ansi16[i][0], ansi16[i][1], ansi16[i][2]);
        if (d < bd)  { bd = d;  best = i; }
    }
    return (best);
}

static int  nearest256 (uint32_t c)
{
    static const int  lv[6]  = { 0, 95, 135, 175, 215, 255 };
    int  r = (int) (c & 0xFF), g = (int) ((c >> 8) & 0xFF), b = (int) ((c >> 16) & 0xFF);
    int  ri = 0, gi = 0, bi = 0, i = 0, gray = 0, gl = 0;
    int  dc = 0, dg = 0;

    for (i = 1; i < 6; i = i + 1)
    {
        if (abs (r - lv[i]) < abs (r - lv[ri]))  ri = i;
        if (abs (g - lv[i]) < abs (g - lv[gi]))  gi = i;
        if (abs (b - lv[i]) < abs (b - lv[bi]))  bi = i;
    }
    dc    = dist2 (r, g, b, lv[ri], lv[gi], lv[bi]);
    gray  = (r + g + b) / 3;
    gl    = (gray - 8 + 5) / 10;
    if (gl < 0)  gl = 0;
    if (gl > 23) gl = 23;
    dg    = dist2 (r, g, b, 8 + 10 * gl, 8 + 10 * gl, 8 + 10 * gl);
    return ((dg < dc) ? 232 + gl : 16 + 36 * ri + 6 * gi + bi);
}

//
// sgr(): the escape sequence that sets a foreground and background (0 = default)
//
static int  sgr (char *out, int mode, uint32_t fg, uint32_t bg)
{
    int  n = 0, f = 0, b = 0;

    n  = sprintf (out, "\033[0");
    if ((fg & 0xFFFFFF) != 0xFFFFFF)
    {
        if (mode == 3)       n += sprintf (out + n, ";38;2;%u;%u;%u", fg & 0xFF, (fg >> 8) & 0xFF, (fg >> 16) & 0xFF);
        else if (mode == 2)  n += sprintf (out + n, ";38;5;%d", nearest256 (fg));
        else                 { f = nearest16 (fg);  n += sprintf (out + n, ";%d", (f < 8) ? 30 + f : 90 + f - 8); }
    }
    if ((bg & 0xFFFFFF) != 0)
    {
        if (mode == 3)       n += sprintf (out + n, ";48;2;%u;%u;%u", bg & 0xFF, (bg >> 8) & 0xFF, (bg >> 16) & 0xFF);
        else if (mode == 2)  n += sprintf (out + n, ";48;5;%d", nearest256 (bg));
        else                 { b = nearest16 (bg);  n += sprintf (out + n, ";%d", (b < 8) ? 40 + b : 100 + b - 8); }
    }
    n += sprintf (out + n, "m");
    return (n);
}

//
// gpu_console_auto(): the color level the terminal advertises
//
int  gpu_console_auto (void)
{
    const char *ct = getenv ("COLORTERM");
    const char *tm = getenv ("TERM");

    if ((getenv ("NO_COLOR") != NULL) && (getenv ("NO_COLOR")[0] != '\0'))  return (0);
    if ((ct != NULL) && (strstr (ct, "truecolor") || strstr (ct, "24bit")))  return (3);
    if ((tm != NULL) && strstr (tm, "256color"))                              return (2);
    if ((tm != NULL) && (strcmp (tm, "dumb") != 0) && (tm[0] != '\0'))        return (1);
    return (0);
}

int  gpu_console_set_color (const char *name)
{
    if      (0 == strcmp (name, "none") || 0 == strcmp (name, "off") || 0 == strcmp (name, "0"))  console_color = 0;
    else if (0 == strcmp (name, "16"))                                                             console_color = 1;
    else if (0 == strcmp (name, "256"))                                                            console_color = 2;
    else if (0 == strcmp (name, "true") || 0 == strcmp (name, "24") || 0 == strcmp (name, "truecolor") || 0 == strcmp (name, "on"))  console_color = 3;
    else if (0 == strcmp (name, "auto"))                                                           console_color = (int8_t) gpu_console_auto ();
    else  return (-1);
    console_gen  = console_gen + 1;
    return (0);
}

//
// gpu_console_set_cursor(): the color the cursor is shown in (a name, #RRGGBB or
// 0xRRGGBB), or "off". The cursor is a drawn solid block, character 20 unless more
// codes are listed
//
int  gpu_console_set_cursor (const char *name)
{
    static const struct { const char *n; uint32_t rgb; } names[] =
    {
        { "black", 0x000000 }, { "red", 0xCD0000 }, { "green", 0x00CD00 }, { "yellow", 0xCDCD00 },
        { "blue", 0x5C5CFF }, { "magenta", 0xCD00CD }, { "cyan", 0x00CDCD }, { "white", 0xE5E5E5 },
        { "orange", 0xFF8000 }, { "gray", 0x7F7F7F }, { NULL, 0 }
    };
    unsigned long  v  = 0;
    char          *e  = NULL;
    int            i  = 0;

    if (0 == strcmp (name, "off"))  { console_cursor = 0;  console_gen = console_gen + 1;  return (0); }
    for (i = 0; names[i].n != NULL; i = i + 1)
    {
        if (0 == strcmp (name, names[i].n))  { v = names[i].rgb;  goto have; }
    }
    if (name[0] == '#')  name = name + 1;
    v  = strtoul (name, &e, 16);
    if ((e == name) || (*e != '\0') || (v > 0xFFFFFF))  return (-1);
have:
    console_cursor  = 0x01000000u | (((v >> 16) & 0xFF) | (v & 0xFF00) | ((v & 0xFF) << 16));   // to 0xAABBGGRR
    console_gen     = console_gen + 1;
    return (0);
}

void  gpu_console_set_cursor_codes (const uint8_t *codes, int n)
{
    int  i  = 0;

    console_ncursor  = 0;
    for (i = 0; (i < n) && (i < 8); i = i + 1)  console_cursor_codes[console_ncursor++]  = codes[i];
}

void  gpu_console_status (FILE *out)
{
    static const char *lv[]  = { "none", "16 colors", "256 colors", "24 bit" };

    fprintf (out, "console: %s layout, color %s%s, cursor %s",
                  (console_use_b == TRUE) ? "80x24" : "64x18",
                  (console_color < 0) ? "unset (tty: auto, dump: none)" : lv[(int) console_color],
                  "", (console_cursor == 0) ? "as drawn" : "recolored");
    if (console_cursor != 0)  fprintf (out, " (#%02X%02X%02X)", console_cursor & 0xFF, (console_cursor >> 8) & 0xFF, (console_cursor >> 16) & 0xFF);
    fprintf (out, "\n");
}

//
// gpu_console_render(): the screen as text for a terminal. tty = 1 emits every row
// (each cleared to its end, ready to be placed at the top of the screen); 0 trims
// blank rows at the end and blanks at the end of each row. Returns a malloc'd string
//
char *gpu_console_render (int tty, size_t *length)
{
    int            rows = 0, cols = 0, row = 0, col = 0, last = -1, end = 0, k = 0, i = 0;
    int            mode = (console_color < 0) ? ((tty != 0) ? gpu_console_auto () : 0) : console_color;
    const ccell_t *g    = console_cells (&rows, &cols);
    char          *out  = (char *) malloc ((size_t) (rows * cols * 40 + rows * 16 + 64));
    size_t         n    = 0;
    uint32_t       cf = CON_WHITE, cb = 0, fg = 0, bg = 0;
    char           u8[4];

    if (out == NULL)  return (NULL);
    for (row = 0; row < rows; row = row + 1)
    {
        for (col = 0; col < cols; col = col + 1)
        {
            const ccell_t *c = g + row * cols + col;
            if (((c -> ch != 0) && (c -> ch != ' ')) || (((c -> bg & 0xFFFFFF) != 0) && (mode > 0)))  last = row;
        }
    }
    for (row = 0; row < ((tty != 0) ? rows : last + 1); row = row + 1)
    {
        end = -1;
        for (col = 0; col < cols; col = col + 1)
        {
            const ccell_t *c = g + row * cols + col;
            if (((c -> ch != 0) && (c -> ch != ' ')) || (((c -> bg & 0xFFFFFF) != 0) && (mode > 0)))  end = col;
        }
        cf = CON_WHITE;  cb = 0;
        for (col = 0; col <= end; col = col + 1)
        {
            const ccell_t *c = g + row * cols + col;

            fg = c -> fg;  bg = c -> bg;
            if (console_cursor != 0)
            {
                for (i = 0; i < console_ncursor; i = i + 1)
                {
                    if (c -> ch == console_cursor_codes[i])  fg = console_cursor;
                }
            }
            if (mode > 0)
            {
                if (((fg & 0xFFFFFF) != (cf & 0xFFFFFF)) || ((bg & 0xFFFFFF) != (cb & 0xFFFFFF)))
                {
                    n   = n + (size_t) sgr (out + n, mode, fg, bg);
                    cf  = fg;  cb  = bg;
                }
            }
            k  = console_utf8 (c -> ch, u8);
            memcpy (out + n, u8, (size_t) k);  n = n + (size_t) k;
        }
        if ((mode > 0) && ((cf & 0xFFFFFF) != 0xFFFFFF || (cb & 0xFFFFFF) != 0))
        {
            memcpy (out + n, "\033[0m", 4);  n = n + 4;
        }
        if (tty != 0)  { memcpy (out + n, "\033[K", 3);  n = n + 3; }
        out[n++]  = '\n';
    }
    if (length != NULL)  *length = n;
    out[n]  = '\0';
    return (out);
}

//
// gpu_console_show(): the screen as text on a stream (blank rows at the end trimmed)
//
int  gpu_console_show (FILE *out)
{
    size_t  n    = 0;
    char   *text = gpu_console_render (0, &n);
    size_t  i    = 0;
    int     rows = 0;

    if (text == NULL)  return (0);
    fwrite (text, 1, n, out);
    for (i = 0; i < n; i = i + 1)  if (text[i] == '\n')  rows = rows + 1;
    free (text);
    return (rows);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// Reading the text console from the command language (until, expect console).
//
// console_rows(): the rows `console` would print, as plain text: no colors, trailing
// blanks removed, and the solid block (character 20, the cursor) read as a blank so that
// a blinking cursor never changes what the screen says. The rows run to the last one
// with anything on it. Returns the number of rows; *text receives a malloc'd array of
// malloc'd strings (free with console_rows_free()).
//
static int  console_rows (char ***text)
{
    int            rows = 0, cols = 0, row = 0, col = 0, last = -1, end = 0, k = 0;
    const ccell_t *g    = console_cells (&rows, &cols);
    char         **out  = (char **) calloc ((size_t) rows + 1, sizeof (char *));
    char           u8[4];
    size_t         n    = 0;

    if (out == NULL)  { *text = NULL;  return (0); }
    for (row = 0; row < rows; row = row + 1)
    {
        out[row]  = (char *) malloc ((size_t) cols * 3 + 1);
        if (out[row] == NULL)  continue;
        end = -1;
        for (col = 0; col < cols; col = col + 1)
        {
            const ccell_t *c = g + row * cols + col;
            if ((c -> ch != 0) && (c -> ch != ' ') && (c -> ch != 20))  end = col;
        }
        n = 0;
        for (col = 0; col <= end; col = col + 1)
        {
            const ccell_t *c = g + row * cols + col;
            if (c -> ch == 20)  { out[row][n++] = ' ';  continue; }
            k  = console_utf8 (c -> ch, u8);
            memcpy (out[row] + n, u8, (size_t) k);  n = n + (size_t) k;
        }
        out[row][n]  = '\0';
        if (end >= 0)  last = row;
    }
    *text  = out;
    return (last + 1);
}

static void  console_rows_free (char **text, int allocated)
{
    int  row  = 0;

    if (text == NULL)  return;
    for (row = 0; row < allocated; row = row + 1)  free (text[row]);
    free (text);
}

static int  console_row_count (void)
{
    int  rows = 0, cols = 0;

    console_cells (&rows, &cols);
    return (rows);
}

//
// gpu_console_snapshot(): the screen as one plain string (rows joined by newlines), what
// `until` compares from frame to frame. malloc'd.
//
char *gpu_console_snapshot (void)
{
    char   **text  = NULL;
    int      used  = console_rows (&text);
    int      row   = 0;
    size_t   len   = 1;
    char    *out   = NULL;

    for (row = 0; row < used; row = row + 1)  len = len + strlen (text[row]) + 1;
    out  = (char *) calloc (len, 1);
    for (row = 0; (out != NULL) && (row < used); row = row + 1)
    {
        strcat (out, text[row]);
        strcat (out, "\n");
    }
    console_rows_free (text, console_row_count ());
    return (out);
}

//
// gpu_console_match(): is PATTERN on the screen? The pattern is looked for inside each of
// the last `lastrows` rows (0 = all of them) in turn: a pattern that starts with '^' must
// match from the start of a row, one that ends with '$' up to its end (so "A:\>$" is a
// row that ends with the DOS prompt and "^Ready" a row that starts with Ready). Nothing
// else is special: '.', '*', '[', '\\' and so on are plain characters. A pattern that
// starts with "regex:" is a POSIX extended regular expression (regcomp) tried on each row.
//
static int  console_regex_match (const char *re, char **text, int first, int used)
{
    static char  bad[512]  = "";
    regex_t      rx;
    char         msg[160];
    int          row       = 0;
    int          code      = 0;
    int          found     = FALSE;

    code  = regcomp (&rx, re, REG_EXTENDED | REG_NOSUB);
    if (code != 0)
    {
        if (strcmp (bad, re) != 0)                    // say it once, not at every frame
        {
            regerror (code, &rx, msg, sizeof (msg));
            fprintf (stderr, "[ERROR] bad regular expression \"%s\": %s\n", re, msg);
            snprintf (bad, sizeof (bad), "%s", re);
        }
        return (FALSE);
    }
    for (row = first; (row < used) && (found == FALSE); row = row + 1)
    {
        found  = (0 == regexec (&rx, text[row], 0, NULL, 0));
    }
    regfree (&rx);
    return (found);
}

//
int  gpu_console_match (const char *pattern, uint32_t lastrows)
{
    char     **text    = NULL;
    int        used    = console_rows (&text);
    int        first   = 0;
    int        row     = 0;
    size_t     plen    = strlen (pattern);
    size_t     rlen    = 0;
    int        head    = FALSE;
    int        tail    = FALSE;
    int        found   = FALSE;
    char       want[512];
    const char *hit    = NULL;

    if ((lastrows > 0) && ((int) lastrows < used))  first = used - (int) lastrows;
    if (0 == strncmp (pattern, "regex:", 6))
    {
        found  = console_regex_match (pattern + 6, text, first, used);
        console_rows_free (text, console_row_count ());
        return (found);
    }
    if ((plen > 0) && (pattern[0] == '^'))                    { head = TRUE;  pattern = pattern + 1;  plen = plen - 1; }
    if ((plen > 0) && (pattern[plen - 1] == '$'))             { tail = TRUE;  plen = plen - 1; }
    snprintf (want, sizeof (want), "%.*s", (int) plen, pattern);
    plen  = strlen (want);

    for (row = first; (row < used) && (found == FALSE); row = row + 1)
    {
        rlen = strlen (text[row]);
        if (plen > rlen)  continue;
        if ((head == TRUE) && (tail == TRUE))      found = (rlen == plen) && (0 == strcmp (text[row], want));
        else if (head == TRUE)                     found = (0 == strncmp (text[row], want, plen));
        else if (tail == TRUE)                     found = (0 == strcmp (text[row] + (rlen - plen), want));
        else
        {
            hit    = (plen == 0) ? text[row] : strstr (text[row], want);
            found  = (hit != NULL);
        }
    }
    console_rows_free (text, console_row_count ());
    return (found);
}

//
// gpu_console_attrs(): the colors of the cells `console` prints, as grids of one character
// per cell laid out exactly like the text (so row N, column M of a grid describes row N,
// column M of the text): the 16-color index of the cell's color as a hex digit (0 black,
// 1 red, 2 green, 3 yellow, 4 blue, 5 magenta, 6 cyan, 7 light gray, 8-F the bright
// versions, F being the default white), or '.' for a blank. WHAT is 1 for the foreground,
// 2 for the background, 3 for both (each preceded by a line "-- fg --" / "-- bg --").
//
void  gpu_console_attrs (FILE *out, int what)
{
    int            rows = 0, cols = 0, row = 0, col = 0, last = -1, end = 0, pass = 0, i = 0;
    const ccell_t *g    = console_cells (&rows, &cols);
    uint32_t       color = 0;

    for (row = 0; row < rows; row = row + 1)
    {
        for (col = 0; col < cols; col = col + 1)
        {
            const ccell_t *c = g + row * cols + col;
            if ((c -> ch != 0) && (c -> ch != ' ') && (c -> ch != 20))  last = row;
        }
    }
    for (pass = 1; pass <= 2; pass = pass + 1)
    {
        if ((what & pass) == 0)  continue;
        fprintf (out, "-- %s --\n", (pass == 1) ? "fg" : "bg");
        for (row = 0; row <= last; row = row + 1)
        {
            end = -1;
            for (col = 0; col < cols; col = col + 1)
            {
                const ccell_t *c = g + row * cols + col;
                if ((c -> ch != 0) && (c -> ch != ' ') && (c -> ch != 20))  end = col;
            }
            for (col = 0; col <= end; col = col + 1)
            {
                const ccell_t *c = g + row * cols + col;
                color  = (pass == 1) ? c -> fg : c -> bg;
                if (pass == 1)
                {
                    for (i = 0; i < console_ncursor; i = i + 1)
                    {
                        if ((console_cursor != 0) && (c -> ch == console_cursor_codes[i]))  color = console_cursor;
                    }
                }
                if ((c -> ch == 0) || (c -> ch == ' ') || (c -> ch == 20))
                {
                    fputc ((pass == 2) ? (int) "0123456789ABCDEF"[nearest16 (color)] : '.', out);
                }
                else
                {
                    fputc ("0123456789ABCDEF"[nearest16 (color)], out);
                }
            }
            fputc ('\n', out);
        }
    }
}

////////////////////////////////////////////////////////////////////////////////////////
//
// gpu_draw(): DrawRegion with optional scaling and rotation
//
static void  gpu_draw_impl (uint8_t scaling, uint8_t rotation)
{
    int32_t   remaining  = IPORTGET(GPU_RemainingPixels);
    int32_t   seltex     = IPORTGET(GPU_SelectedTexture);
    int32_t   mode       = IPORTGET(GPU_ActiveBlending);
    uint32_t  mult       = (uint32_t) IPORTGET(GPU_MultiplyColor);
    int32_t   minX       = IPORTGET(GPU_RegionMinX);
    int32_t   minY       = IPORTGET(GPU_RegionMinY);
    int32_t   maxX       = IPORTGET(GPU_RegionMaxX);
    int32_t   maxY       = IPORTGET(GPU_RegionMaxY);
    int32_t   hotX       = IPORTGET(GPU_RegionHotspotX);
    int32_t   hotY       = IPORTGET(GPU_RegionHotspotY);
    float     px         = (float) IPORTGET(GPU_DrawingPointX);
    float     py         = (float) IPORTGET(GPU_DrawingPointY);
    float     sx         = ioports_get (GPU_DrawingScaleX, TRUE).f32;
    float     sy         = ioports_get (GPU_DrawingScaleY, TRUE).f32;
    float     angle      = ioports_get (GPU_DrawingAngle,  TRUE).f32;
    vtex_t   *tex        = NULL;
    int32_t   rw         = abs (maxX - minX) + 1;
    int32_t   rh         = abs (maxY - minY) + 1;
    float     renderw    = (float) rw;
    float     renderh    = (float) rh;
    int32_t   needed     = 0;
    float     cost       = 1.0f;
    float     tminx      = minX + 0.5f;
    float     tmaxx      = maxX + 0.5f;
    float     tminy      = minY + 0.5f;
    float     tmaxy      = maxY + 0.5f;
    float     vx[4];
    float     vy[4];
    float     acos_      = 0.0f;
    float     asin_      = 0.0f;
    int       i          = 0;

    if (remaining < 0)
    {
        return; // already out of capacity this frame
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // pixel capacity accounting
    //
    if (scaling)
    {
        renderw  = renderw * fabsf (sx);
        renderh  = renderh * fabsf (sy);
    }
    {
        int32_t  ew  = ((int) renderw < GPU_SCREEN_W) ? (int) renderw : GPU_SCREEN_W;
        int32_t  eh  = ((int) renderh < GPU_SCREEN_H) ? (int) renderh : GPU_SCREEN_H;

        if (scaling)  cost = cost + GPU_SCALING_PENALTY;
        if (rotation) cost = cost + GPU_ROTATION_PENALTY;
        needed = (int32_t) (cost * ew * eh);
    }
    remaining = remaining - needed;
    if (remaining < 0)
    {
        SYSPORTSET(GPU_RemainingPixels, -1);
        return;
    }
    SYSPORTSET(GPU_RemainingPixels, remaining);
    gpustat_quad ();

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // locate the selected texture
    //
    if (seltex == -1)
    {
        tex = bios_vtex;
    }
    else if ((seltex >= 0) && (cart_vtex != NULL) && ((uint32_t) seltex < cart_vtex -> qty))
    {
        tex = cart_vtex + seltex;
    }
    if (seltex == -1)
    {
        console_put (IPORTGET(GPU_SelectedRegion), (int32_t) px - hotX + minX, (int32_t) py - hotY + minY, mult);
    }
    if ((tex == NULL) || (tex -> size == 0))
    {
        return;
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // texture coordinates, with the emulator's sub-pixel correction for zooming
    //
    if (scaling)
    {
        if (fabsf (sx) > 1.0f)
        {
            float  corr  = 0.5f - 1.0f / (2.0f * fabsf (sx));

            if (tminx < tmaxx) { tminx -= corr; tmaxx += corr; }
            else               { tmaxx -= corr; tminx += corr; }
        }
        if (fabsf (sy) > 1.0f)
        {
            float  corr  = 0.5f - 1.0f / (2.0f * fabsf (sy));

            if (tminy < tmaxy) { tminy -= corr; tmaxy += corr; }
            else               { tmaxy -= corr; tminy += corr; }
        }
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // quad geometry: 0=(min,min) 1=(max,min) 2=(min,max) 3=(max,max), relative to
    // the hotspot, then scaled, rotated and translated
    //
    {
        int  rminx  = minX - hotX;
        int  rminy  = minY - hotY;
        int  rmaxx  = rminx + rw;
        int  rmaxy  = rminy + rh;

        vx[0] = (float) rminx;  vy[0] = (float) rminy;
        vx[1] = (float) rmaxx;  vy[1] = (float) rminy;
        vx[2] = (float) rminx;  vy[2] = (float) rmaxy;
        vx[3] = (float) rmaxx;  vy[3] = (float) rmaxy;
    }
    if (rotation)
    {
        acos_  = cosf (angle);
        asin_  = sinf (angle);
    }
    for (i = 0; i < 4; i = i + 1)
    {
        if (scaling)
        {
            vx[i] = vx[i] * sx;
            vy[i] = vy[i] * sy;
        }
        if (rotation)
        {
            float  cx  = vx[i];
            float  cy  = vy[i];

            vx[i] = cx * acos_ - cy * asin_;
            vy[i] = cx * asin_ + cy * acos_;
        }
        vx[i] = vx[i] + px;
        vy[i] = vy[i] + py;
        if (scaling)
        {
            if (sx < 0.0f) vx[i] = vx[i] + 1.0f;
            if (sy < 0.0f) vy[i] = vy[i] + 1.0f;
        }
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // the quad is known: note where it was drawn for the highlight outlines, and queue the
    // pixels (pend_draw() rasterizes the parallelogram when the framebuffer is needed)
    //
    {
        float  det  = (vx[1] - vx[0]) * (vy[2] - vy[0]) - (vy[1] - vy[0]) * (vx[2] - vx[0]);
        pend_t *q   = NULL;

        if (fabsf (det) < 1e-9f)
        {
            return; // degenerate (zero scale)
        }
        for (i = 0; i < hl_nreg; i = i + 1)
        {
            if ((hl_enabled == TRUE) && (hl_reg[i].tex == seltex) && (hl_reg[i].region == IPORTGET(GPU_SelectedRegion)))
            {
                hlbox_t  *b  = hl_box + ((hl_nbox < HL_MAX_BOXES) ? hl_nbox : hl_head);

                if (hl_nbox < HL_MAX_BOXES)  hl_nbox = hl_nbox + 1;
                else                         hl_head = (hl_head + 1) % HL_MAX_BOXES;
                memcpy (b -> x, vx, sizeof (vx));
                memcpy (b -> y, vy, sizeof (vy));
                b -> rgb    = hl_reg[i].rgb;
                b -> frame  = hl_frame;
                break;
            }
        }
        q          = pend_next ();
        q -> clear = FALSE;
        q -> seltex = seltex;
        q -> mode  = mode;
        q -> mult  = mult;
        memcpy (q -> vx, vx, sizeof (vx));
        memcpy (q -> vy, vy, sizeof (vy));
        q -> tminx = tminx;  q -> tmaxx = tmaxx;
        q -> tminy = tminy;  q -> tmaxy = tmaxy;
    }
}

//
// the draw command, watched by the counters of perfstats.c
//
static void  gpu_draw (uint8_t scaling, uint8_t rotation)
{
    int32_t  before  = IPORTGET(GPU_RemainingPixels);
    int32_t  tex     = IPORTGET(GPU_SelectedTexture);
    int32_t  region  = IPORTGET(GPU_SelectedRegion);

    gpu_draw_impl (scaling, rotation);
    perf_gpu_draw (tex, region, before, IPORTGET(GPU_RemainingPixels));
}

////////////////////////////////////////////////////////////////////////////////////////
//
// gpu_command(): execute a value written to GPU_Command (unknown commands are
// ignored, as on the hardware)
//
static void  gpu_command_impl (int32_t command)
{
    perf_gpu_command (command);
    int32_t  remaining  = 0;
    int32_t  needed     = 0;

    switch (command)
    {
        case GPUCommand_ClearScreen:
            remaining  = IPORTGET(GPU_RemainingPixels);
            if (remaining < 0)
            {
                break;
            }
            needed     = (int32_t) ((1.0f + GPU_CLEAR_PENALTY) * GPU_SCREEN_PIXELS);
            remaining  = remaining - needed;
            if (remaining < 0)
            {
                SYSPORTSET(GPU_RemainingPixels, -1);
                break;
            }
            SYSPORTSET(GPU_RemainingPixels, remaining);
            gpustat_change ();                   // a clear sends what is queued
            gpu_clear ();
            console_clear ();
            break;

        case GPUCommand_DrawRegion:            gpu_draw (FALSE, FALSE); break;
        case GPUCommand_DrawRegionZoomed:      gpu_draw (TRUE,  FALSE); break;
        case GPUCommand_DrawRegionRotated:     gpu_draw (FALSE, TRUE);  break;
        case GPUCommand_DrawRegionRotozoomed:  gpu_draw (TRUE,  TRUE);  break;
        default: break;
    }
}

////////////////////////////////////////////////////////////////////////////////////////
//
// save states: the framebuffer, stored as one word (0x00BBGGRR) per pixel
//
int  gpu_save (FILE *f)
{
    int  x  = 0;
    int  y  = 0;

    gpu_flush ();

    for (y = 0; y < GPU_SCREEN_H; y = y + 1)
    {
        for (x = 0; x < GPU_SCREEN_W; x = x + 1)
        {
            uint8_t  *p  = framebuffer[y][x];

            if (state_wr32 (f, (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16)) != 0)
            {
                return (-1);
            }
        }
    }
    return (0);
}

int  gpu_restore (FILE *f)
{
    int       x  = 0;
    int       y  = 0;
    uint32_t  v  = 0;

    pend_n  = 0;                      // the saved screen replaces whatever was pending

    for (y = 0; y < GPU_SCREEN_H; y = y + 1)
    {
        for (x = 0; x < GPU_SCREEN_W; x = x + 1)
        {
            if (state_rd32 (f, &v) != 0)
            {
                return (-1);
            }
            framebuffer[y][x][0]  = (uint8_t) v;
            framebuffer[y][x][1]  = (uint8_t) (v >> 8);
            framebuffer[y][x][2]  = (uint8_t) (v >> 16);
        }
    }
    return (0);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// PNG output
//
static uint32_t  crc_table[256];
static uint8_t   crc_ready  = FALSE;

static uint32_t  crc_update (uint32_t crc, const uint8_t *buf, size_t len)
{
    size_t  i  = 0;

    if (crc_ready == FALSE)
    {
        uint32_t  n  = 0;
        uint32_t  k  = 0;
        uint32_t  c  = 0;

        for (n = 0; n < 256; n = n + 1)
        {
            c  = n;
            for (k = 0; k < 8; k = k + 1)
            {
                c  = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            crc_table[n]  = c;
        }
        crc_ready  = TRUE;
    }
    for (i = 0; i < len; i = i + 1)
    {
        crc  = crc_table[(crc ^ buf[i]) & 0xFF] ^ (crc >> 8);
    }
    return (crc);
}

static void  put32 (uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t) (v >> 24);
    p[1] = (uint8_t) (v >> 16);
    p[2] = (uint8_t) (v >> 8);
    p[3] = (uint8_t) v;
}

static int  png_chunk (FILE *f, const char *type, const uint8_t *data, uint32_t len)
{
    uint8_t   hdr[8];
    uint8_t   end[4];
    uint32_t  crc  = 0xFFFFFFFFu;

    put32 (hdr, len);
    memcpy (hdr + 4, type, 4);
    crc  = crc_update (crc, (const uint8_t *) type, 4);
    crc  = crc_update (crc, data, len);
    put32 (end, crc ^ 0xFFFFFFFFu);
    if ((fwrite (hdr, 1, 8, f) != 8) ||
        ((len > 0) && (fwrite (data, 1, len, f) != len)) ||
        (fwrite (end, 1, 4, f) != 4))
    {
        return (-1);
    }
    return (0);
}

int  gpu_highlight_add (int32_t tex, int32_t region, uint32_t rgb)
{
    int  i  = 0;

    for (i = 0; i < hl_nreg; i = i + 1)
    {
        if ((hl_reg[i].tex == tex) && (hl_reg[i].region == region))
        {
            hl_reg[i].rgb  = rgb;
            return (0);
        }
    }
    if (hl_nreg >= HL_MAX_REGIONS)
    {
        return (-1);
    }
    hl_reg[hl_nreg].tex     = tex;
    hl_reg[hl_nreg].region  = region;
    hl_reg[hl_nreg].rgb     = rgb;
    hl_nreg                 = hl_nreg + 1;
    return (0);
}

int  gpu_highlight_remove (int32_t tex, int32_t region)
{
    int  i  = 0;

    for (i = 0; i < hl_nreg; i = i + 1)
    {
        if ((hl_reg[i].tex == tex) && (hl_reg[i].region == region))
        {
            hl_reg[i]  = hl_reg[hl_nreg - 1];
            hl_nreg    = hl_nreg - 1;
            return (0);
        }
    }
    return (-1);
}

void  gpu_highlight_clear (void)
{
    hl_nreg  = 0;
    hl_nbox  = 0;
    hl_head  = 0;
}

void  gpu_highlight_enable (int on)
{
    hl_enabled  = (on != 0) ? TRUE : FALSE;
}

void  gpu_highlight_show (FILE *out)
{
    int  i  = 0;

    fprintf (out, "highlight: %s, %d region%s, %d outline%s on the screen\n", (hl_enabled == TRUE) ? "on" : "off",
             hl_nreg, (hl_nreg == 1) ? "" : "s", hl_nbox, (hl_nbox == 1) ? "" : "s");
    for (i = 0; i < hl_nreg; i = i + 1)
    {
        fprintf (out, "  texture %d region %d  #%06X\n", hl_reg[i].tex, hl_reg[i].region, hl_reg[i].rgb);
    }
}

int  gpu_grid_set (int on, int dx, int dy, int32_t rgb, int alpha, int labels)
{
    if ((dx < 0) || (dy < 0) || (dx > GPU_SCREEN_W) || (dy > GPU_SCREEN_H) || (alpha > 100))
    {
        return (-1);
    }
    if (on >= 0)   grid_on     = (on != 0) ? TRUE : FALSE;
    if (dx > 0)    grid_dx     = dx;
    if (dy > 0)    grid_dy     = dy;
    if (rgb >= 0)  grid_rgb    = (uint32_t) rgb;
    if (alpha >= 0) grid_alpha = alpha;
    if (labels >= 0) grid_labels = (labels != 0) ? TRUE : FALSE;
    return (0);
}

void  gpu_noextra (int on)
{
    noextra  = (on != 0) ? TRUE : FALSE;
}

void  gpu_grid_show (FILE *out)
{
    fprintf (out, "screengrid: %s, every %d x %d pixels (%d columns, %d rows), #%06X at %d%%, labels %s\n", (grid_on == TRUE) ? "on" : "off",
             grid_dx, grid_dy, GPU_SCREEN_W / grid_dx, GPU_SCREEN_H / grid_dy, grid_rgb, grid_alpha, (grid_labels == TRUE) ? "on" : "off");
    fprintf (out, "noextra: %s\n", (noextra == TRUE) ? "on (screenshots are plain)" : "off");
}

static void  grid_mix (uint8_t shot[GPU_SCREEN_H][GPU_SCREEN_W][3], int x, int y)
{
    int  c[3]  = { (int) ((grid_rgb >> 16) & 0xFF), (int) ((grid_rgb >> 8) & 0xFF), (int) (grid_rgb & 0xFF) };
    int  k     = 0;

    for (k = 0; k < 3; k = k + 1)
    {
        shot[y][x][k]  = (uint8_t) ((shot[y][x][k] * (100 - grid_alpha) + c[k] * grid_alpha + 50) / 100);
    }
}

//
// pixel coordinates on the lines: 3 x 5 digits at double size, on a darkened patch, in the
// grid color at full strength. Along the top for the vertical lines, down the left for the
// horizontal ones; lines close together share labels (every 2nd, 3rd...)
//
static const uint16_t  digit_rows[10][5]  =
{
    { 7, 5, 5, 5, 7 }, { 2, 6, 2, 2, 7 }, { 7, 1, 7, 4, 7 }, { 7, 1, 7, 1, 7 }, { 5, 5, 7, 1, 1 },
    { 7, 4, 7, 1, 7 }, { 7, 4, 7, 5, 7 }, { 7, 1, 1, 1, 7 }, { 7, 5, 7, 5, 7 }, { 7, 5, 7, 1, 7 }
};

static void  grid_label (uint8_t shot[GPU_SCREEN_H][GPU_SCREEN_W][3], int x, int y, int value)
{
    char  text[8];
    int   n    = snprintf (text, sizeof (text), "%d", value);
    int   w    = n * 8 + 1;
    int   i    = 0;
    int   px   = 0;
    int   py   = 0;
    int   r    = 0;
    int   c    = 0;
    int   k    = 0;

    for (py = -1; py < 11; py = py + 1)                      // the patch, a pixel wider than the digits
    {
        for (px = -1; px < w; px = px + 1)
        {
            if ((x + px >= 0) && (x + px < GPU_SCREEN_W) && (y + py >= 0) && (y + py < GPU_SCREEN_H))
            {
                for (k = 0; k < 3; k = k + 1)  shot[y + py][x + px][k]  = (uint8_t) (shot[y + py][x + px][k] / 3);
            }
        }
    }
    for (i = 0; i < n; i = i + 1)
    {
        for (r = 0; r < 5; r = r + 1)
        {
            for (c = 0; c < 3; c = c + 1)
            {
                if ((digit_rows[text[i] - '0'][r] >> (2 - c)) & 1)
                {
                    for (py = 0; py < 2; py = py + 1)
                    {
                        for (px = 0; px < 2; px = px + 1)
                        {
                            int  xx  = x + i * 8 + c * 2 + px;
                            int  yy  = y + r * 2 + py;

                            if ((xx >= 0) && (xx < GPU_SCREEN_W) && (yy >= 0) && (yy < GPU_SCREEN_H))
                            {
                                shot[yy][xx][0]  = (uint8_t) (grid_rgb >> 16);
                                shot[yy][xx][1]  = (uint8_t) (grid_rgb >> 8);
                                shot[yy][xx][2]  = (uint8_t) grid_rgb;
                            }
                        }
                    }
                }
            }
        }
    }
}

//
// lines at every multiple of the spacing (the screen edges need none)
//
static void  grid_paint (uint8_t shot[GPU_SCREEN_H][GPU_SCREEN_W][3])
{
    int  x  = 0;
    int  y  = 0;

    if (grid_on != TRUE)
    {
        return;
    }
    for (x = grid_dx; x < GPU_SCREEN_W; x = x + grid_dx)
    {
        for (y = 0; y < GPU_SCREEN_H; y = y + 1)  grid_mix (shot, x, y);
    }
    for (y = grid_dy; y < GPU_SCREEN_H; y = y + grid_dy)
    {
        for (x = 0; x < GPU_SCREEN_W; x = x + 1)
        {
            if ((x % grid_dx) != 0)  grid_mix (shot, x, y);      // a crossing is mixed once
        }
    }
    if (grid_labels == TRUE)
    {
        int  sx  = (36 + grid_dx - 1) / grid_dx;             // a label is up to 4 digits (33 pixels) wide, 11 high
        int  sy  = (12 + grid_dy - 1) / grid_dy;
        int  k   = 0;

        for (k = 1; (k * grid_dx) < GPU_SCREEN_W; k = k + 1)
        {
            if ((k % sx) == 0)  grid_label (shot, k * grid_dx + 2, 2, k * grid_dx);
        }
        for (k = 1; (k * grid_dy) < GPU_SCREEN_H; k = k + 1)
        {
            if ((k % sy) == 0)  grid_label (shot, 2, k * grid_dy + 2, k * grid_dy);
        }
    }
}

static void  hl_plot (uint8_t shot[GPU_SCREEN_H][GPU_SCREEN_W][3], int x, int y, uint32_t rgb)
{
    if ((x >= 0) && (x < GPU_SCREEN_W) && (y >= 0) && (y < GPU_SCREEN_H))
    {
        shot[y][x][0]  = (uint8_t) (rgb >> 16);
        shot[y][x][1]  = (uint8_t) (rgb >> 8);
        shot[y][x][2]  = (uint8_t) rgb;
    }
}

static void  hl_line (uint8_t shot[GPU_SCREEN_H][GPU_SCREEN_W][3], int x0, int y0, int x1, int y1, uint32_t rgb)
{
    int  dx  = abs (x1 - x0);
    int  dy  = -abs (y1 - y0);
    int  sx  = (x0 < x1) ? 1 : -1;
    int  sy  = (y0 < y1) ? 1 : -1;
    int  err = dx + dy;
    int  e2  = 0;

    for ( ; ; )
    {
        hl_plot (shot, x0, y0, rgb);
        if ((x0 == x1) && (y0 == y1))
        {
            break;
        }
        e2  = 2 * err;
        if (e2 >= dy)  { err = err + dy;  x0 = x0 + sx; }
        if (e2 <= dx)  { err = err + dx;  y0 = y0 + sy; }
    }
}

//
// the outlines of the live quads, one pixel wide and just outside the quad
//
static void  hl_paint (uint8_t shot[GPU_SCREEN_H][GPU_SCREEN_W][3])
{
    static const int  order[5]  = { 0, 1, 3, 2, 0 };           // vertices 0 1 2 3 = TL TR BL BR
    int  n  = 0;
    int  k  = 0;

    if (hl_enabled != TRUE)
    {
        return;
    }
    for (n = 0; n < hl_nbox; n = n + 1)
    {
        const hlbox_t  *b   = hl_box + n;
        float           cx  = (b -> x[0] + b -> x[1] + b -> x[2] + b -> x[3]) / 4.0f;
        float           cy  = (b -> y[0] + b -> y[1] + b -> y[2] + b -> y[3]) / 4.0f;
        int             px[4];
        int             py[4];

        if (hl_frame - b -> frame > 1)
        {
            continue;                                            // not drawn this frame or the last
        }
        for (k = 0; k < 4; k = k + 1)
        {
            px[k]  = (int) floorf (b -> x[k]) - ((b -> x[k] < cx) ? 1 : 0);
            py[k]  = (int) floorf (b -> y[k]) - ((b -> y[k] < cy) ? 1 : 0);
        }
        for (k = 0; k < 4; k = k + 1)
        {
            hl_line (shot, px[order[k]], py[order[k]], px[order[k + 1]], py[order[k + 1]], b -> rgb);
        }
    }
}

static uint8_t  shot_write (const char *filename, int plain)
{
    FILE     *f         = v32_fopen_out (filename, "wb");
    uint8_t   sig[8]    = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    uint8_t   ihdr[13];
    static uint8_t shot[GPU_SCREEN_H][GPU_SCREEN_W][3];
    size_t    rawlen    = (size_t) GPU_SCREEN_H * (1 + GPU_SCREEN_W * 3);
    size_t    zlen      = 2 + rawlen + 5 * (rawlen / 65535 + 1) + 4;
    uint8_t  *raw       = NULL;
    uint8_t  *z         = NULL;
    size_t    zpos      = 0;
    size_t    pos       = 0;
    uint32_t  a         = 1;
    uint32_t  b         = 0;
    size_t    i         = 0;
    int       y         = 0;
    uint8_t   ok        = FALSE;

    if (f == NULL)
    {
        return (FALSE);
    }

    raw  = (uint8_t *) malloc (rawlen);
    z    = (uint8_t *) malloc (zlen);
    if ((raw != NULL) && (z != NULL))
    {
        gpu_flush ();
        if (gpu_skipped > 0)
        {
            fprintf (stderr, "[screenshot] warning: --turbo skipped %llu draws that did not fit the pending queue; the picture may be incomplete\n",
                     (unsigned long long) gpu_skipped);
        }
        memcpy (shot, framebuffer, sizeof (shot));       // a copy: the outlines are not on the screen
        if ((plain == FALSE) && (noextra == FALSE))
        {
            grid_paint (shot);
            hl_paint (shot);                             // outlines over the grid
        }
        for (y = 0; y < GPU_SCREEN_H; y = y + 1)
        {
            raw[pos]  = 0; // filter: none
            pos       = pos + 1;
            memcpy (raw + pos, shot[y], GPU_SCREEN_W * 3);
            pos       = pos + GPU_SCREEN_W * 3;
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // zlib stream made of stored deflate blocks
        //
        z[zpos++]  = 0x78;
        z[zpos++]  = 0x01;
        for (pos = 0; pos < rawlen; )
        {
            size_t  n    = rawlen - pos;
            uint8_t fin  = 0;

            if (n > 65535) n = 65535;
            fin          = (pos + n >= rawlen) ? 1 : 0;
            z[zpos++]    = fin;
            z[zpos++]    = (uint8_t) (n & 0xFF);
            z[zpos++]    = (uint8_t) (n >> 8);
            z[zpos++]    = (uint8_t) (~n & 0xFF);
            z[zpos++]    = (uint8_t) ((~n >> 8) & 0xFF);
            memcpy (z + zpos, raw + pos, n);
            zpos         = zpos + n;
            pos          = pos + n;
        }
        for (i = 0; i < rawlen; i = i + 1)
        {
            a  = (a + raw[i]) % 65521;
            b  = (b + a) % 65521;
        }
        put32 (z + zpos, (b << 16) | a);
        zpos  = zpos + 4;

        put32 (ihdr,     GPU_SCREEN_W);
        put32 (ihdr + 4, GPU_SCREEN_H);
        ihdr[8]   = 8;  // bit depth
        ihdr[9]   = 2;  // truecolor RGB
        ihdr[10]  = 0;
        ihdr[11]  = 0;
        ihdr[12]  = 0;

        ok  = ((fwrite (sig, 1, 8, f) == 8) &&
               (png_chunk (f, "IHDR", ihdr, 13) == 0) &&
               (png_chunk (f, "IDAT", z, (uint32_t) zpos) == 0) &&
               (png_chunk (f, "IEND", NULL, 0) == 0)) ? TRUE : FALSE;
    }
    free (raw);
    free (z);
    if (fclose (f) != 0)
    {
        ok  = FALSE;
    }
    return (ok);
}

uint8_t  gpu_screenshot (const char *filename)
{
    return (shot_write (filename, FALSE));
}

uint8_t  gpu_screenshot_plain (const char *filename)
{
    return (shot_write (filename, TRUE));
}

void  gpu_command (int32_t command)
{
    uint64_t  t0  = ft_now ();

    gpu_command_impl (command);
    if (gpu_eager == TRUE)
    {
        gpu_flush ();
    }
    ft_gpu (t0);
}
