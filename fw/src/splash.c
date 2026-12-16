/* FROST 1.2k: the start-up, about and power-off screens, in the theme. Every pixel is worked out
 * as it is sent (lcd_shade): a gradient with a glow, a few stars, a six-armed snowflake that
 * grows, the title in a gradient with its shadow and a shine passing over it. Switching off ends
 * like an old television: the picture folds into a line, then a dot. */
#include "ui_priv.h"
#include "version.h"
#include "font.h"

#define WHITE 0xffff

static uint16_t mix(uint16_t a, uint16_t b, int k)     /* RGB565: a toward b by k / 256 */
{
    if (k <= 0)
        return a;
    if (k >= 256)
        return b;
    int ar = a >> 11, ag = a >> 5 & 63, ab = a & 31, br = b >> 11, bg = b >> 5 & 63, bb = b & 31;
    return (uint16_t)((ar + ((br - ar) * k >> 8)) << 11 | (ag + ((bg - ag) * k >> 8)) << 5 |
                      (ab + ((bb - ab) * k >> 8)));
}

enum { W_TITLE, W_TEXT, W_PILL };
struct word {
    const char *s;
    int x, y, sc, w, kind;
};

static struct {
    int cx, cy, r, grow;                        /* the snowflake: centre, radius, grown (/256) */
    int shine;                                  /* the shine's place on the title (x + y) */
    int n;
    struct word w[4];
} sp;

static void word(const char *s, int y, int sc, int kind, int x)  /* x < 0: centred */
{
    struct word *w = &sp.w[sp.n++];
    w->s = s;
    w->sc = sc;
    w->w = lcd_text_width_x(s, sc);
    w->x = x >= 0 ? x : (LCD_W - w->w) / 2;
    w->y = y;
    w->kind = kind;
}

/* Is (x, y) a pixel of the word's letters? (printable ASCII: the built-in glyphs) */
static int lit(const struct word *w, int x, int y)
{
    int rx = x - w->x, ry = y - w->y;
    if (rx < 0 || ry < 0 || rx >= w->w || ry >= FONT_LINE * w->sc)
        return 0;
    rx /= w->sc;
    ry /= w->sc;
    for (const char *s = w->s; *s; s++) {
        const uint8_t *g = font_glyph((uint8_t)*s);
        if (rx < g[0]) {
            int gw = g[1], gh = g[2], gx = rx - (int8_t)g[3], gy = ry - (font_ascent - (int8_t)g[4] - gh);
            return gy >= 0 && gy < gh && gx >= 0 && gx < gw &&
                   (g[5 + gy * ((gw + 7) / 8) + (gx >> 3)] & (0x80 >> (gx & 7)));
        }
        rx -= g[0];
    }
    return 0;
}

/* The snowflake over c: six arms, each with two pairs of branches, a ring at the centre. The
 * point is folded into the wedge of 0 to 30 degrees (the flake's twelve mirrors), its arm along
 * 30 degrees. Coordinates in 1/16 pixel. */
static uint16_t flake(int x, int y, uint16_t c)
{
    int r = sp.r * sp.grow >> 8;
    if (r < 2)
        return c;
    int R = r * 16, fx = (x - sp.cx) * 16, fy = (y - sp.cy) * 16;
    if (fx < 0)
        fx = -fx;
    if (fy < 0)
        fy = -fy;
    if (fx > R + 48 || fy > R + 48)
        return c;
    if (fy * 256 > fx * 443) {                  /* above 60 degrees: across the 60 degree line */
        int a = (fy * 222 - fx * 128) >> 8;
        fy = (fx * 222 + fy * 128) >> 8;
        fx = a;
    }
    if (fy * 256 > fx * 148) {                  /* above 30 degrees: across the 30 degree line */
        int a = (fx * 128 + fy * 222) >> 8;
        fy = (fx * 222 - fy * 128) >> 8;
        fx = a;
    }
    int t = (fx * 222 + fy * 128) >> 8, d = (fx * 128 - fy * 222) >> 8;   /* along, across the arm */
    if (d < 0)
        d = -d;
    int half = 18 + 22 * (R - t) / R, hit = t <= R && d <= half, near = t <= R + 16 && d <= half + 20;
    static const uint8_t at[2] = { 46, 72 }, len[2] = { 34, 22 };   /* per cent of the radius */
    for (int b = 0; b < 2 && !hit; b++) {       /* the branches, toward -30 degrees */
        int tb = R * at[b] / 100, vx = fx - (tb * 222 >> 8), vy = fy - (tb * 128 >> 8);
        int t2 = (vx * 222 - vy * 128) >> 8, d2 = (vx * 128 + vy * 222) >> 8;
        if (d2 < 0)
            d2 = -d2;
        if (t2 >= -8 && t2 <= R * len[b] / 100) {
            hit = d2 <= 17;
            near |= d2 <= 36;
        }
    }
    int r2 = (fx * fx + fy * fy) >> 8, ring = R * 20 / 100;     /* the centre: a ring */
    if (r2 <= ring * ring >> 8 && r2 >= (ring - 24) * (ring - 24) >> 8)
        hit = 1;
    if (hit)
        return mix(mix(WHITE, TITLE_FG, 90), ACCENT, t * 256 / R);
    return near ? mix(c, ACCENT, 110) : c;
}

static uint16_t px(int x, int y)
{
    /* the back: darker at the top, a glow around the flake, a few stars */
    uint16_t c = mix(mix(BG, 0, 110), BG, y * 256 / LCD_H);
    int dx = x - sp.cx, dy = y - sp.cy, g = sp.r * 2, d2 = dx * dx + dy * dy;
    if (d2 < g * g) {
        int k = 256 - d2 * 256 / (g * g);
        c = mix(c, ACCENT, k * k >> 10);
    }
    uint32_t h = (uint32_t)(x * 7919 + y * 104729);
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    if ((h & 1023) < 3)
        c = mix(c, FG, 110 + (int)(h >> 10 & 127));
    c = flake(x, y, c);
    for (int i = 0; i < sp.n; i++) {
        const struct word *w = &sp.w[i];
        if (w->kind == W_PILL) {                /* the version, in a pill of the accent */
            int px0 = w->x - 7, px1 = w->x + w->w + 7, py0 = w->y + 1, py1 = w->y + 15;
            if (x >= px0 && x < px1 && y >= py0 && y < py1) {
                int ex = x < px0 + 7 ? px0 + 7 - x : x >= px1 - 7 ? x - (px1 - 8) : 0;
                int ey = y - (py0 + 7);
                if (ex * ex + ey * ey <= 50)
                    return lit(w, x, y) ? mix(BG, 0, 60) : ACCENT;
            }
        } else if (lit(w, x, y) || (w->kind == W_TITLE && lit(w, x - w->sc / 2, y))) {   /* bold */
            if (w->kind == W_TEXT)
                return mix(FG, DIM, 70);
            int k = (y - w->y) * 256 / (FONT_LINE * w->sc), s = x + (y - w->y) / 2 - sp.shine;
            uint16_t t = k < 128 ? mix(WHITE, TITLE_FG, 120 + k) : mix(TITLE_FG, ACCENT, (k - 128) * 2);
            if (s > -10 && s < 10)
                t = mix(t, WHITE, 230 - (s < 0 ? -s : s) * 20);
            return t;
        } else if (w->kind == W_TITLE && (lit(w, x - 3, y - 3) || lit(w, x - 3 - w->sc / 2, y - 3)))
            c = mix(c, 0, 170);                 /* its shadow */
    }
    return c;
}

static void layout(int power)
{
    int port = LCD_H > LCD_W;
    sp.n = 0;
    sp.shine = -1000;
    sp.cx = port ? LCD_W / 2 : power ? LCD_W / 2 : 64;
    sp.cy = port ? (power ? 112 : 92) : power ? 56 : 72;
    sp.r = power ? 38 : port ? 50 : 46;
    if (power) {
        int y = sp.cy + sp.r + 4;
        word("Power off", y, 3, W_TITLE, -1);
        word(state_saved_anywhere() ? "your place is kept" : "no place to keep your state",
             y + 48, 1, W_TEXT, -1);
    } else if (port) {
        word("FROST", 140, 4, W_TITLE, -1);
        word("custom firmware", 206, 1, W_TEXT, -1);
        word("for ECHO MINI", 222, 1, W_TEXT, -1);
        word("v" FW_VERSION, 248, 1, W_PILL, -1);
    } else {
        word("FROST", 14, 4, W_TITLE, 124);
        word("custom firmware for ECHO MINI", 80, 1, W_TEXT, 128);
        word("v" FW_VERSION " on newfw " NEWFW_BASE, 102, 1, W_PILL, 135);
    }
}

static void pace(uint32_t *t, uint32_t us)      /* a frame every 'us' at most */
{
    while (ticks() - *t < us)
        ;
    *t = ticks();
}

static void show(int power, int animate)
{
    layout(power);
    sp.grow = animate ? 0 : 256;
    lcd_shade(0, 0, LCD_W, LCD_H, px);
    if (!animate)
        return;
    uint32_t t = ticks();
    int box = sp.r + 4;
    for (int f = 1; f <= 8; f++) {              /* the flake grows, overshoots, settles */
        static const uint16_t g[8] = { 40, 96, 156, 212, 258, 282, 268, 256 };
        sp.grow = g[f - 1];
        pace(&t, 28000);
        lcd_shade(sp.cx - box - 8, sp.cy - box - 8, 2 * box + 17, 2 * box + 17, px);
    }
    const struct word *w = &sp.w[0];            /* the shine over the title */
    for (sp.shine = w->x - 30; sp.shine < w->x + w->w + 40; sp.shine += 16) {
        pace(&t, 22000);
        lcd_shade(w->x, w->y, w->w + 3 + w->sc / 2, FONT_LINE * w->sc + 3, px);
    }
    sp.shine = -1000;
    lcd_shade(w->x, w->y, w->w + 3 + w->sc / 2, FONT_LINE * w->sc + 3, px);
}

void splash(void)
{
    show(0, 0);
    if (!state_saved_anywhere())                /* no state can be kept without it */
        lcd_text(8, LCD_H - 18, "no NEWFWLOG.TXT: copy it to the root to resume", WARN, BG);
}

void splash_boot(void)
{
    show(0, 1);
    if (!state_saved_anywhere())
        lcd_text(8, LCD_H - 18, "no NEWFWLOG.TXT: copy it to the root to resume", WARN, BG);
}

/* The power-off screen, then (ui_power_fade) the fold into a line and a dot */
void ui_power_splash(void)
{
    audio_silence();
    show(1, 1);
}

void ui_power_fade(void)
{
    uint32_t t = ticks();
    int W = LCD_W, H = LCD_H;
    for (int s = 1; s <= 7; s++) {              /* the picture folds into a glowing line */
        int h = H * (7 - s) / 7 + 2, y = (H - h) / 2;
        pace(&t, 24000);
        lcd_fill(0, 0, W, y, 0);
        lcd_fill(0, y + h, W, H - y - h, 0);
        lcd_fill(0, y, W, h, mix(ACCENT, WHITE, s * 36));
    }
    int y = H / 2 - 1;
    for (int s = 1; s <= 8; s++) {              /* the line shrinks into a dot */
        int w = W * (8 - s) / 8 + 3, x = (W - w) / 2;
        pace(&t, 22000);
        lcd_fill(0, y, x, 3, 0);
        lcd_fill(x + w, y, W - x - w, 3, 0);
        lcd_fill(x, y, w, 3, WHITE);
    }
    for (int s = 0; s < 3; s++) {               /* the dot fades */
        pace(&t, 40000);
        lcd_fill(W / 2 - 3, y - 2, 7, 7, 0);
        lcd_fill(W / 2 - 1, y, 3, 3, mix(WHITE, 0, s * 90));
    }
    pace(&t, 40000);
    lcd_fill(0, 0, W, H, 0);
}
