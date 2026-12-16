/* The play screen (ETUDE §25, §39; FROST: drawn as a cassette, below) and its keys. */
#include "ui_priv.h"
#include "bt.h"
#include "eq.h"
#include "stretch.h"

static const char *codec_name(uint32_t c)
{
    static const char *const n[] = { "", "WAV", "FLAC", "MP3", "Vorbis", "Opus", "AIFF", "AAC", "ALAC", "MPC", "DSD", "APE", "WMA" };
    return c < sizeof n / sizeof *n ? n[c] : "";
}

/* ---- FROST: the play screen is a cassette. The shell fills the screen; on its label, the
 * status line, the window with the two reels, and between the reels what plays (title,
 * artist, album, time); under the window the tape's progress and the format; in the shell's
 * bottom (where the heads go) the level meters and the next track.
 *
 *   0..170  the shell (SHELL), screws in the corners
 *   4..126  the label (BG), x 8..312
 *     6     status line
 *     24    two stripes
 *     30..100 the window: reels at x 50 and 270, the text between x 86..234
 *     104   the tape's progress
 *     110   format, volume, ReplayGain
 *   130..170 the bottom of the shell, a trapezoid (BG): meters, next track ---- */
/* FROST 1.2j: the same cassette upright (170 x 320): the window with both reels on top, the
 * lines under it (title, artist, album, time), the tape's progress, the format, the volume; the
 * meters and the next track in the trapezoid. Each layout's numbers; ly is the one in use (set
 * by draw_playing, before anything of this screen is drawn). */
struct layout {
    int16_t lb_x0, lb_x1, lb_y0, lb_y1;         /* the label */
    int16_t wn_y0, wn_y1;                       /* the window */
    int16_t ry, rl, rr;                         /* the reels' centres */
    int16_t gap0, gap1;                         /* the window's dark middle, between the reels */
    int16_t tx0, tx1, ty[4];                    /* the lines: title, artist, album, time */
    int16_t bar_y, fmt_y, fmt_x1, vol_y, vol_x0;    /* the tape's progress, format, volume */
    int16_t tz_y, tz_x, tz_slope;               /* the trapezoid: its top, left edge, 1/16 px a row */
    int16_t hole_x, hole_y;                     /* its two holes (and their mirror) */
    int16_t vu_x0, vu_y, vu_seg;                /* the level meters */
    int16_t nx_x, nx_y;                         /* the next track (to LCD_W - nx_x) */
    int16_t rmax, hub_r, hole_r;                /* the reels: the full pack, the hub, its hole */
    int16_t sl_x0, sl_x1, sl_y;                 /* the status line */
    int16_t bar_x0, bar_x1;                     /* the tape's progress */
    int16_t ax0, ax1, ay;                       /* the album (or the chapter) */
    int16_t deck;                               /* 1.2j: portrait, the deck (draw_deck) */
};
static const struct layout lay_land = {
    8, 312, 4, 127, 30, 101, 64, 50, 270, 84, 236, 86, 234, { 32, 48, 64, 82 },
    104, 110, 200, 110, 200, 131, 56, 8, 66, 160, 82, 135, 26, 80, 150,
    30, 11, 7, 8, 312, 6, 14, 306, 86, 234, 64, 0,
};
/* Portrait: the deck (draw_deck). The label (lb_*) is the cassette's own, in the tape door */
static const struct layout lay_port = {
    19, 151, 34, 97, 58, 94, 76, 49, 121, 67, 103, 9, 161, { 139, 156, 0, 191 },
    207, 104, 0, 191, 0, 0, 0, 0, 0, 0, 14, 241, 22, 8, 303,
    17, 8, 5, 4, 166, 1, 14, 156, 36, 148, 42, 1,
};
static const struct layout *ly = &lay_land;

#define LB_X0  (ly->lb_x0)
#define LB_X1  (ly->lb_x1)
#define LB_Y0  (ly->lb_y0)
#define LB_Y1  (ly->lb_y1)
#define WN_Y0  (ly->wn_y0)
#define WN_Y1  (ly->wn_y1)
#define RY     (ly->ry)                         /* the reels' centre */
#define RL     (ly->rl)
#define RR     (ly->rr)
#define RMAX   (ly->rmax)
#define TX0    (ly->tx0)                        /* the text (landscape: between the reels) */
#define TX1    (ly->tx1)
#define TZ_Y   (ly->tz_y)
#define TAPE_Y (WN_Y1 - 2)                      /* the tape runs along the window's foot */
#define GUIDE_L (LB_X0 + 8)                     /* its guides, in the window's lower corners */
#define GUIDE_R (LB_X1 - 9)
#define TZ_EDGE(y) (ly->tz_x - ((y) - TZ_Y) * ly->tz_slope / 16)   /* the trapezoid's left */

/* ---- level meters, in the trapezoid ---- */
#define VU_X0   (ly->vu_x0)
#define VU_SEG  (ly->vu_seg)
#define VU_SW   5                               /* segment width, then 1 px of gap */
#define VU_Y    (ly->vu_y)
static int vu_lit[2] = { -1, -1 }, vu_pk[2], vu_drawn[2] = { -1, -1 }, vu_pkd[2] = { -1, -1 };
static uint32_t vu_t, vu_pk_t[2];

static void vu_reset(void)
{
    vu_drawn[0] = vu_drawn[1] = vu_pkd[0] = vu_pkd[1] = -1;
}

static int vu_segments(uint32_t peak)
{
    if (peak < 16)
        return 0;
    int msb = 31 - __builtin_clz(peak);
    int lg4 = msb * 4 + (int)((peak >> (msb - 2)) & 3);   /* log2 in quarter steps: 1.5 dB */
    int n = (lg4 - 32) * VU_SEG / 31;
    return n < 0 ? 0 : n > VU_SEG ? VU_SEG : n;
}

static uint16_t vu_color(int i)
{
    return i >= VU_SEG * 9 / 10 ? th->vu_hi : i >= VU_SEG * 7 / 10 ? th->vu_mid : th->vu_lo;
}

static void vu_meters(void)
{
    if (ticks() - vu_t < 40000)
        return;
    vu_t = ticks();
    if (!q_playing && !q_n)
        return;
    uint32_t lv[2];
    audio_levels(512, &lv[0], &lv[1]);
    for (int c = 0; c < 2; c++) {
        int n = vu_segments(lv[c]);
        if (n >= vu_lit[c])
            vu_lit[c] = n;
        else if (vu_lit[c] > 0)
            vu_lit[c]--;                        /* falls one segment a tick */
        if (n >= vu_pk[c]) {
            vu_pk[c] = n;
            vu_pk_t[c] = millis();
        } else if (millis() - vu_pk_t[c] > 1000 && vu_pk[c] > 0)
            vu_pk[c]--;
        if (vu_lit[c] == vu_drawn[c] && vu_pk[c] == vu_pkd[c])
            continue;
        int y = VU_Y + c * 7;
        for (int i = 0; i < VU_SEG; i++) {
            int on = i < vu_lit[c], was = i < vu_drawn[c];
            int pk = i == vu_pk[c] - 1 && vu_pk[c] > vu_lit[c];
            int pkw = i == vu_pkd[c] - 1 && vu_pkd[c] > vu_drawn[c];
            if (vu_drawn[c] >= 0 && on == was && pk == pkw)
                continue;
            int x = VU_X0 + 8 + i * (VU_SW + 1);
            lcd_fill(x, y, VU_SW, 5, on || pk ? vu_color(i) : BAR_BG);
        }
        vu_drawn[c] = vu_lit[c];
        vu_pkd[c] = vu_pk[c];
    }
}

/* Lines too long for the window (title, artist, album) scroll left: 1.5 s still at the start,
 * then 1 pixel every 33 ms (30 px/s), round and round with a gap of 32 pixels. A line that
 * fits is centred between the reels. */
#define MQ_GAP   32
#define MQ_PAUSE 1500000u
#define MQ_STEP  33000u
#define MQ_N     3
static struct marquee {
    const char *s;
    int x, xmax, y, w, off;
    uint16_t fg;
    uint32_t t;                                 /* start of the pause, then of the last step */
} mq[MQ_N];

static void marquee_set(struct marquee *m, int x, int xmax, int y, const char *s, uint16_t fg)
{
    m->s = s;
    m->x = x;
    m->xmax = xmax;
    m->y = y;
    m->fg = fg;
    m->off = 0;
    m->t = ticks();
    m->w = lcd_text_width(s);
    if (m->w <= xmax - x) {                     /* it fits: centred, drawn once */
        int x0 = x + (xmax - x - m->w) / 2;
        lcd_fill(x, y, x0 - x, 16, BG);
        lcd_text_clip(x0, y, s, xmax, fg, BG);
        m->w = 0;
        return;
    }
    lcd_text_clip(x, y, s, xmax, fg, BG);
}

void marquee_tick(void)
{
    uint32_t now = ticks();
    for (int i = 0; i < MQ_N; i++) {
        struct marquee *m = &mq[i];
        if (!m->w || now - m->t < (m->off ? MQ_STEP : MQ_PAUSE))
            continue;
        m->off += m->off ? (int)((now - m->t) / MQ_STEP) : 1;
        m->t = now;
        if (m->off >= m->w + MQ_GAP)
            m->off = 0;                         /* back at the start: still again */
        lcd_text_scroll(m->x, m->y, m->s, m->xmax, m->off, MQ_GAP, m->fg, BG);
    }
}

/* ---- the status line, on the top of the label: state, place in the queue, play mode on the
 * left; date and time, the output jack, the battery (an icon and its percentage) on the right */
#define SL_Y  (ly->sl_y)
static int battery_low;                         /* under 3,425 mV without USB: shown in red */
static uint32_t bat_t, bat_mv;
int jack_out;                                   /* 0 none, 1: 3.5 mm, 2: 4.4 mm (ui.c) */

static void battery_icon(int x, int y, unsigned pct)
{
    uint16_t c = battery_low ? WARN : pct < 30 ? th->vu_mid : th->vu_lo;
    lcd_fill(x, y + 3, 1, 9, DIM);              /* the outline, the tip at the right */
    lcd_fill(x + 18, y + 3, 1, 9, DIM);
    lcd_fill(x, y + 3, 19, 1, DIM);
    lcd_fill(x, y + 11, 19, 1, DIM);
    lcd_fill(x + 19, y + 5, 2, 5, DIM);
    int w = (int)(pct * 15 / 100);
    lcd_fill(x + 2, y + 5, w, 5, c);
    lcd_fill(x + 2 + w, y + 5, 15 - w, 5, BG);
    lcd_fill(x + 1, y + 4, 1, 7, BG);
    lcd_fill(x + 17, y + 4, 1, 7, BG);
    lcd_fill(x + 1, y + 4, 17, 1, BG);
    lcd_fill(x + 1, y + 10, 17, 1, BG);
}

/* "dd/mm hh:mm", or "" while the clock is not set */
static void put_clock(char *p)
{
    struct rtc_tm t;
    if (rtc_get(&t) == 1) {
        *p++ = (char)('0' + t.day / 10);
        *p++ = (char)('0' + t.day % 10);
        *p++ = '/';
        *p++ = (char)('0' + t.mon / 10);
        *p++ = (char)('0' + t.mon % 10);
        *p++ = ' ';
        *p++ = (char)('0' + t.hour / 10);
        *p++ = (char)('0' + t.hour % 10);
        *p++ = ':';
        *p++ = (char)('0' + t.min / 10);
        *p++ = (char)('0' + t.min % 10);
    }
    *p = 0;
}

static void status_line(void)
{
    char b[64], *p;
    static const uint32_t mode_glyph[MODE_COUNT] = { 0, 0x21bb, 0x2460, 0x21c4, 0x21c9 };
    uint32_t st = !q_playing || audio_paused ? (parked || audio_paused ? 0x2016 : 0x25a0) : 0x25b6;
    int x = ly->sl_x0 + 4;
    x += lcd_glyph(x, SL_Y, st, TITLE_FG, BG);
    p = put_str(b, " ");
    if (q_n && !ly->deck) {
        p = put_dec(p, (uint32_t)q_cur + 1);
        p = put_str(p, "/");
        p = put_dec(p, (uint32_t)q_n);
        p = put_str(p, " ");
    }
    *p = 0;
    x = lcd_text(x, SL_Y, b, FG, BG);
    if (q_book) {                               /* FROST: a book, in a badge (1.2k: its speed) */
        char bk[12];
        *put_str(bk, "BOOK") = 0;
        if (stretch_on())
            *put_str(put_str(bk + 4, " "), speed_names[book_speed]) = 0;
        int bw = lcd_text_width(bk) + 6;
        lcd_fill(x, SL_Y + 2, bw, 12, TITLE_FG);
        lcd_text_clip(x + 3, SL_Y, bk, x + bw - 3, BG, TITLE_FG);
        lcd_fill(x, SL_Y, bw, 2, BG);
        lcd_fill(x, SL_Y + 14, bw, 2, BG);
        x += bw + 4;
    } else if (play_mode) {                     /* the mode: its sign and a word */
        static const char *const mode_word[MODE_COUNT] = { "", "all", "one", "mix", "folders" };
        x += lcd_glyph(x, SL_Y, mode_glyph[play_mode], ACCENT, BG);
        x = lcd_text(x, SL_Y, mode_word[play_mode], DIM, BG);
        x = lcd_text(x, SL_Y, " ", DIM, BG);
    }
    if (sleep_set) {                            /* the sleep timer: a moon, the minutes left */
        x += lcd_glyph(x, SL_Y, 0x263e, ACCENT, BG);
        p = b;
        if (sleep_set == SLEEP_CHAPTER)
            p = put_str(p, "ch");
        else
            p = put_dec(p, sleep_left_min());
        p = put_str(p, " ");
        *p = 0;
        x = lcd_text(x, SL_Y, b, DIM, BG);
    }
    if (bt_linked() && !ly->deck)               /* FROST: playing to Bluetooth headphones */
        x = lcd_text(x, SL_Y, "BT ", ACCENT, BG);
    if (eq_active() && !ly->deck)               /* 1.2c */
        x = lcd_text(x, SL_Y, "EQ ", ACCENT, BG);
    if (!bat_mv || ticks() - bat_t > 5000000) {
        bat_t = ticks();
        bat_mv = battery_mv();
        battery_low = !vbus() && bat_mv < 3425;     /* = BAT_WARN_MV (ui.c) */
    }
    unsigned pct = battery_pct(bat_mv);
    p = b;
    if (vbus())
        p = put_str(p, charging() ? "CHG " : "USB ");
    p = put_dec(p, pct);
    p = put_str(p, "%");
    *p = 0;
    int xr = ly->sl_x1 - 4 - 22;
    battery_icon(xr, SL_Y + 1, pct);           /* 1.2j: centred on the digits (was 1 px high) */
    lcd_fill(xr + 21, SL_Y, ly->sl_x1 - xr - 21, 16, BG);
    int tw = lcd_text_width(b);
    lcd_text(xr - 2 - tw, SL_Y, b, battery_low ? WARN : FG, BG);
    lcd_fill(xr - 2, SL_Y, 2, 16, BG);
    xr -= 2 + tw + 6;
    if (ly->deck) {                             /* the rest: in the deck's display */
        text_right(x, xr, SL_Y, "", DIM, BG);
        return;
    }
    const char *jk = jack_out == 2 ? "4.4" : jack_out == 1 ? "3.5" : "";
    if (*jk) {
        int jw = lcd_text_width(jk) + 6;
        lcd_fill(xr - jw, SL_Y + 2, jw, 12, ACCENT);
        lcd_text_clip(xr - jw + 3, SL_Y, jk, xr - 3, BG, ACCENT);
        lcd_fill(xr - jw, SL_Y, jw, 2, BG);
        lcd_fill(xr - jw, SL_Y + 14, jw, 2, BG);
        lcd_fill(xr, SL_Y, 6, 16, BG);
        xr -= jw + 6;
    }
    put_clock(b);
    text_right(x, xr, SL_Y, b, DIM, BG);
}

/* ---- the cassette, drawn with anti-aliased edges (FROST): every pixel of the reels, the
 * screws, the holes and the slanted edges is computed (coverage of the shape blended with what
 * is under it), then sent as a block. The tape is wound from the left reel onto the right one:
 * the left pack empties down to its hub as the track goes on, the right one fills, their area
 * kept (as on a real tape). ---- */
#define HUB_R   (ly->hub_r)                     /* the white hub; the pack around it */
#define HOLE_R  (ly->hole_r)
#define REEL_T  (2 * RMAX + 4)                  /* a reel's tile */
#define REEL_TMAX 64                            /* (RMAX 30 at most) */
#define SHELL   (th->shell ? th->shell : SEL_BG)  /* 1.2h: a body of its own, else the selection's */
static int cs_angle, cs_r16[2] = { -1, -1 }, cs_hub[2] = { -1, -1 };
static uint32_t cs_t;
static uint16_t tile[REEL_TMAX * REEL_TMAX] __attribute__((section(".dirbuf")));

static uint16_t tape_color(void)
{
    return th->tape;
}

/* RGB565: a toward b by k / 256 */
static uint16_t mix(uint16_t a, uint16_t b, int k)
{
    if (k <= 0)
        return a;
    if (k >= 256)
        return b;
    int ar = a >> 11, ag = a >> 5 & 63, ab = a & 31, br = b >> 11, bg = b >> 5 & 63, bb = b & 31;
    return (uint16_t)((ar + ((br - ar) * k >> 8)) << 11 | (ag + ((bg - ag) * k >> 8)) << 5 |
                      (ab + ((bb - ab) * k >> 8)));
}

static uint32_t isqrt(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v)
        b >>= 2;
    while (b) {
        if (v >= r + b) {
            v -= r + b;
            r = (r >> 1) + b;
        } else
            r >>= 1;
        b >>= 2;
    }
    return r;
}

/* Coverage (0-256) of a disc of radius r16 (1/16 px) at distance d16 of its centre */
static int cover(int r16, int d16)
{
    int c = (r16 + 8 - d16) * 16;
    return c < 0 ? 0 : c > 256 ? 256 : c;
}

/* The glass of the window: its colour, a little lighter in a diagonal reflection */
/* THEME_GRID: the window a night sky with stars over a glowing horizon, a magenta grid below
 * running to the vanishing point (the reels turn over it) */
static uint16_t grid_at(int x, int y)
{
    int hz = WN_Y0 + (WN_Y1 - WN_Y0) * 5 / 8, vx = (LB_X0 + LB_X1) / 2;
    if (y < hz) {
        uint32_t h = (uint32_t)(x * 7919 + y * 104729) ^ (uint32_t)(x * y * 31);
        if (h % 89 == 0)
            return h & 0x100 ? RGB(255, 255, 255) : RGB(150, 160, 220);    /* a star */
        return mix(RGB(6, 6, 28), RGB(64, 22, 96), (y - WN_Y0) * 256 / (hz - WN_Y0 + 1));
    }
    int dy = y - hz;
    if (dy == 0)
        return RGB(255, 150, 235);              /* the horizon */
    int k = (int)isqrt((uint32_t)(2 * dy));
    int d = x > vx ? x - vx : vx - x, sp = (dy + 2) * 3 / 2;
    if (k * (k + 1) / 2 == dy || d % sp == 0)
        return mix(RGB(200, 40, 180), RGB(255, 120, 230), 256 - dy * 16);  /* a line */
    return RGB(22, 6, 44);
}

static uint16_t glass(int x, int y)
{
    if (th->deco & THEME_GRID)
        return grid_at(x, y);
    int band = (x + (y >> 1)) % 56;
    return band < 7 ? mix(BAR_BG, FG, 22) : band < 9 ? mix(BAR_BG, FG, 10) : BAR_BG;
}

/* sin, cos of 10-degree steps, Q12 */
static const int16_t sn[36] = {
    0, 711, 1401, 2048, 2633, 3138, 3547, 3849, 4034, 4096, 4034, 3849, 3547, 3138, 2633,
    2048, 1401, 711, 0, -711, -1401, -2048, -2633, -3138, -3547, -3849, -4034, -4096, -4034,
    -3849, -3547, -3138, -2633, -2048, -1401, -711,
};
#define CS(a) sn[((a) + 9) % 36]

/* One pixel of a reel at (dx16, dy16) from its centre: glass g, the pack to r16, the hub */
static uint16_t reel_px(int dx16, int dy16, uint16_t g, int r16, int ang)
{
    int d = (int)isqrt((uint32_t)(dx16 * dx16 + dy16 * dy16));
    uint16_t c = g;
    if (r16 > HUB_R * 16 && d < r16 + 16) {     /* the pack, in bands, lit from the top left */
        uint16_t t = tape_color();
        if ((d >> 4) % 3 == 0)
            t = mix(t, 0, 40);
        int lit = (-dx16 - dy16) * 24 / (r16 + 1);
        t = lit > 0 ? mix(t, FG, lit) : mix(t, 0, -lit);
        c = mix(c, t, cover(r16, d));
    }
    if (d < HUB_R * 16 + 16) {
        uint16_t w = mix(FG, 0xffff, 120);
        c = mix(c, w, cover(HUB_R * 16, d));                /* the white wheel */
        if (d < HOLE_R * 16 + 16) {
            c = mix(c, mix(BG, SHELL, 60), cover(HOLE_R * 16, d));    /* its hole */
            for (int k = 0; k < 6; k++) {       /* six teeth into the hole, turning */
                int a = (ang + 6 * k) % 36;
                int u = (dx16 * CS(a) + dy16 * sn[a]) >> 12, v = (-dx16 * sn[a] + dy16 * CS(a)) >> 12;
                if (u > 3 * 16 && u < HOLE_R * 16 + 8) {
                    int cv = (22 - (v < 0 ? -v : v)) * 16;
                    c = mix(c, w, cv < 0 ? 0 : cv);
                }
            }
            c = mix(c, DIM, cover(16, d));      /* the spindle */
        }
    }
    return c;
}

/* A rectangle of a reel (screen x, y, w, h), drawn from the model */
static void reel_draw(int cx, int x, int y, int w, int h, int r16)
{
    uint16_t *p = tile;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            *p++ = reel_px((x + i - cx) * 16, (y + j - RY) * 16, glass(x + i, y + j), r16, cs_angle);
    lcd_blit(x, y, w, h, tile);
}

static void reels(int force)
{
    uint32_t len = player_heard.length_ms, pos = now_ms();
    uint32_t done = len ? (uint32_t)((uint64_t)(pos > len ? len : pos) * 4096 / len) : 0;  /* of 4096 */
    const uint32_t h2 = HUB_R * HUB_R * 256, m2 = RMAX * RMAX * 256;   /* in (1/16 px)^2 */
    int r16[2] = { (int)isqrt(h2 + (uint32_t)((uint64_t)(m2 - h2) * (4096 - done) / 4096)),
                   (int)isqrt(h2 + (uint32_t)((uint64_t)(m2 - h2) * done / 4096)) };
    const int cx[2] = { RL, RR };
    for (int i = 0; i < 2; i++) {
        if (force || (r16[i] >> 2) != (cs_r16[i] >> 2)) {      /* the pack: a quarter pixel */
            int x0 = cx[i] - RMAX - 2;
            reel_draw(cx[i], x0, RY - RMAX - 2, REEL_T, REEL_T, r16[i]);
            /* below the tile cleared, then the tape: it leaves each pack on its outer side
             * (the left reel's left, the right reel's right) and goes down to the run along
             * the window's foot, as on a real cassette */
            int tx = cx[i] + (i ? (r16[i] + 8) / 16 : -(r16[i] + 8) / 16);
            uint16_t row[REEL_TMAX];
            for (int y = RY + RMAX + 2; y < TAPE_Y; y++) {
                for (int x = x0; x < x0 + REEL_T; x++)
                    row[x - x0] = glass(x, y);
                lcd_blit(x0, y, REEL_T, 1, row);
            }
            for (int y = RY; y < TAPE_Y; y++)
                if ((tx - cx[i]) * (tx - cx[i]) * 256 + (y - RY) * (y - RY) * 256 > r16[i] * r16[i])
                    lcd_fill(tx, y, 1, 1, tape_color());
            cs_r16[i] = r16[i];
            cs_hub[i] = cs_angle;
        }
        if (cs_hub[i] != cs_angle) {            /* only the hub, turning */
            reel_draw(cx[i], cx[i] - HUB_R - 1, RY - HUB_R - 1, 2 * HUB_R + 3, 2 * HUB_R + 3, r16[i]);
            cs_hub[i] = cs_angle;
        }
    }
}

static void cassette_tick(void)
{
    if (ticks() - cs_t < 80000)
        return;
    cs_t = ticks();
    if (q_playing && !audio_paused)
        cs_angle = (cs_angle + 35) % 36;        /* 10 degrees a step, turning left */
    reels(0);
}

void vu_tick(void)                              /* the reels and the meters */
{
    cassette_tick();
    vu_meters();
}

/* ---- the shell, the label, the window, the bottom ---- */
static void aa_disc(int cx, int cy, int r16, uint16_t c, uint16_t (*under)(int, int))
{
    int r = (r16 >> 4) + 2, w = 2 * r + 1;
    uint16_t *p = tile;
    for (int j = 0; j < w; j++)
        for (int i = 0; i < w; i++) {
            int dx = (i - r) * 16, dy = (j - r) * 16;
            int d = (int)isqrt((uint32_t)(dx * dx + dy * dy));
            *p++ = mix(under(cx - r + i, cy - r + j), c, cover(r16, d));
        }
    lcd_blit(cx - r, cy - r, w, w, tile);
}

static uint16_t shell_at(int x, int y)          /* the shell: lit from the top */
{
    (void)x;
    return mix(SHELL, y < LCD_H / 2 ? FG : BG, y < LCD_H / 2 ? (LCD_H / 2 - y) / 3 : (y - LCD_H / 2) / 2);
}

static uint16_t tz_at(int x, int y)             /* in the trapezoid */
{
    (void)x;
    (void)y;
    return BG;
}

/* A marquee bulb: a red glow and a warm core, smoothed on the shell (THEME_BULBS) */
static void bulb(int cx, int cy, int lit)
{
    uint16_t glow = lit ? RGB(150, 24, 12) : RGB(60, 20, 14), core = lit ? RGB(255, 214, 160) : RGB(110, 40, 28);
    uint16_t *p = tile;
    for (int j = -4; j <= 4; j++)
        for (int i = -4; i <= 4; i++) {
            int d = (int)isqrt((uint32_t)((i * i + j * j) * 256));
            *p++ = mix(mix(shell_at(cx + i, cy + j), glow, cover(2 * 16 + 8, d)), core, cover(16 + 8, d));
        }
    lcd_blit(cx - 4, cy - 4, 9, 9, tile);
}

static void screw(int x, int y)
{
    aa_disc(x, y, 3 * 16 + 8, mix(DIM, FG, 60), shell_at);
    lcd_fill(x - 2, y, 5, 1, mix(DIM, BG, 120));             /* its slot */
    lcd_fill(x, y - 2, 1, 5, mix(DIM, BG, 120));
}

/* THEME_GRID: a chrome band of 7 rows, the 80s logo's: sky blue up to white, a hard line, then
 * copper up to pale gold */
static void chrome_band(int x, int y, int w)
{
    static const uint16_t c[7] = {
        RGB(50, 80, 180), RGB(120, 170, 250), RGB(220, 235, 255), RGB(255, 255, 255),
        RGB(110, 46, 28), RGB(220, 120, 60), RGB(255, 222, 160),
    };
    for (int i = 0; i < 7; i++)
        lcd_fill(x, y + i, w, 1, c[i]);
}

/* The window: a frame with a soft inner edge, the glass with its reflection, the guides in its
 * lower corners and the tape run between them (under both reels) */
static void cass_window(void)
{
    uint16_t row[LCD_LONG];
    lcd_fill(LB_X0 + 4, WN_Y0, LB_X1 - LB_X0 - 8, WN_Y1 - WN_Y0, mix(DIM, BG, 60));
    lcd_fill(LB_X0 + 5, WN_Y0 + 1, LB_X1 - LB_X0 - 10, 1, mix(DIM, FG, 60));
    for (int y = WN_Y0 + 1; y < WN_Y1 - 1; y++) {
        int x0 = LB_X0 + 5, x1 = ly->gap0, x2 = ly->gap1, x3 = LB_X1 - 5;
        for (int x = x0; x < x1; x++)
            row[x - x0] = glass(x, y);
        lcd_blit(x0, y, x1 - x0, 1, row);
        for (int x = x2; x < x3; x++)
            row[x - x2] = glass(x, y);
        lcd_blit(x2, y, x3 - x2, 1, row);
    }
    lcd_fill(ly->gap0, WN_Y0 + 1, ly->gap1 - ly->gap0, WN_Y1 - WN_Y0 - 2, BG);
    lcd_fill(GUIDE_L, TAPE_Y, GUIDE_R - GUIDE_L, 1, tape_color());
    aa_disc(GUIDE_L, TAPE_Y, 2 * 16, DIM, glass);
    aa_disc(GUIDE_R, TAPE_Y, 2 * 16, DIM, glass);
}

static void cassette(void)
{
    for (int y = 0; y < LCD_H; y++) {           /* the shell, shaded */
        uint16_t c = shell_at(0, y);
        lcd_fill(0, y, LCD_W, 1, c);
    }
    lcd_fill(0, 0, LCD_W, 1, mix(SHELL, FG, 90));          /* its edge catching the light */
    lcd_fill(0, 0, 2, 2, BG);                   /* rounded corners: the screen's own black */
    lcd_fill(LCD_W - 2, 0, 2, 2, BG);
    lcd_fill(0, LCD_H - 2, 2, 2, BG);
    lcd_fill(LCD_W - 2, LCD_H - 2, 2, 2, BG);
    if (th->deco & THEME_JEWELS) {              /* the eagle suit: gold piping, and its stones in
                                                   three rows along the trapezoid's slanted edges */
        static const uint16_t stone[3] = { RGB(236, 186, 60), RGB(210, 30, 44), RGB(40, 80, 200) };
        lcd_fill(3, 1, LCD_W - 6, 1, stone[0]);
        lcd_fill(3, LCD_H - 2, LCD_W - 6, 1, stone[0]);
        lcd_fill(1, 3, 1, LCD_H - 6, stone[0]);
        lcd_fill(LCD_W - 2, 3, 1, LCD_H - 6, stone[0]);
        for (int k = 0; k < 3; k++)
            for (int y = TZ_Y + 3; y < LCD_H - 8; y += 6) {
                int x = TZ_EDGE(y) - 6 - 5 * k;
                aa_disc(x, y, 26, stone[k], shell_at);
                aa_disc(LCD_W - 1 - x, y, 26, stone[k], shell_at);
                lcd_fill(x, y - 1, 1, 1, 0xffff);   /* the glint */
                lcd_fill(LCD_W - 1 - x, y - 1, 1, 1, 0xffff);
            }
    }
    if (th->deco & THEME_BULBS) {               /* the '68 stage: stitched leather, bulbs down the
                                                   sides and along the trapezoid, one in five out */
        uint16_t thread = mix(SHELL, FG, 70);
        for (int x = 10; x < LCD_W - 10; x += 5) {
            lcd_fill(x, 2, 3, 1, thread);
            lcd_fill(x, LCD_H - 3, 3, 1, thread);
        }
        int n = 0;
        for (int y = 14; y < TZ_Y - 4; y += 9, n++) {
            bulb(4, y, n % 5 != 4);
            bulb(LCD_W - 5, y, n % 5 != 4);
        }
        for (int y = TZ_Y + 4; y < LCD_H - 9; y += 8, n++) {
            int x = TZ_EDGE(y) - 7;
            bulb(x, y, n % 5 != 4);
            bulb(LCD_W - 1 - x, y, n % 5 != 4);
        }
    }
    screw(5, 5);
    screw(LCD_W - 6, 5);
    screw(5, LCD_H - 6);
    screw(LCD_W - 6, LCD_H - 6);
    /* the label: rounded, a side letter, two coloured stripes */
    lcd_fill(LB_X0 + 2, LB_Y0, LB_X1 - LB_X0 - 4, LB_Y1 - LB_Y0, BG);
    lcd_fill(LB_X0, LB_Y0 + 2, 2, LB_Y1 - LB_Y0 - 4, BG);
    lcd_fill(LB_X1 - 2, LB_Y0 + 2, 2, LB_Y1 - LB_Y0 - 4, BG);
    lcd_fill(LB_X0 + 1, LB_Y0 + 1, 1, 1, mix(SHELL, BG, 160));
    lcd_fill(LB_X1 - 2, LB_Y0 + 1, 1, 1, mix(SHELL, BG, 160));
    lcd_fill(LB_X0 + 1, LB_Y1 - 2, 1, 1, mix(SHELL, BG, 160));
    lcd_fill(LB_X1 - 2, LB_Y1 - 2, 1, 1, mix(SHELL, BG, 160));
    if (th->deco & THEME_GRID)
        chrome_band(LB_X0 + 4, 22, LB_X1 - LB_X0 - 8);
    else {
        lcd_fill(LB_X0 + 4, 23, LB_X1 - LB_X0 - 8, 2, ACCENT);
        lcd_fill(LB_X0 + 4, 25, LB_X1 - LB_X0 - 8, 1, mix(ACCENT, BG, 128));
        lcd_fill(LB_X0 + 4, 27, LB_X1 - LB_X0 - 8, 1, TITLE_FG);
    }
    cass_window();
    /* the bottom of the shell: a trapezoid, its slanted edges smoothed, two holes */
    for (int y = TZ_Y; y < LCD_H; y++) {
        int e16 = ly->tz_x * 16 - (y - TZ_Y) * ly->tz_slope;    /* the left edge, 1/16 px */
        int xl = e16 >> 4, f = e16 & 15, xr = LCD_W - 1 - xl;
        lcd_fill(xl + 1, y, xr - xl - 1, 1, BG);
        lcd_fill(xl, y, 1, 1, mix(shell_at(xl, y), BG, 256 - f * 16));
        lcd_fill(xr, y, 1, 1, mix(shell_at(xr, y), BG, 256 - f * 16));
    }
    aa_disc(ly->hole_x, ly->hole_y, 4 * 16 + 8, mix(SHELL, BG, 90), tz_at);
    aa_disc(LCD_W - 1 - ly->hole_x, ly->hole_y, 4 * 16 + 8, mix(SHELL, BG, 90), tz_at);
    cs_r16[0] = cs_r16[1] = cs_hub[0] = cs_hub[1] = -1;
    reels(1);
    vu_reset();
}

/* The tape's progress under the window: wound part in the tape's colour, the rest dim; in the
 * seek mode, the target as a mark */
#define BAR_Y   (ly->bar_y)
static void tape_bar(uint32_t pos, uint32_t len, int target)
{
    int x0 = ly->bar_x0, w = ly->bar_x1 - ly->bar_x0;
    int f = len ? (int)((uint64_t)(pos > len ? len : pos) * (uint32_t)w / len) : 0;
    lcd_fill(x0, BAR_Y - 2, w, 2, BG);
    lcd_fill(x0, BAR_Y + 4, w, 3, BG);
    lcd_fill(x0, BAR_Y, f, 4, BAR_FG);
    lcd_fill(x0 + f, BAR_Y, w - f, 4, BAR_BG);
    if (target >= 0) {
        int t = x0 + (len ? (int)((uint64_t)((uint32_t)target > len ? len : (uint32_t)target) *
                                 (uint32_t)w / len) : 0);
        if (t > x0 + w - 2)
            t = x0 + w - 2;
        lcd_fill(t - 1, BAR_Y - 2, 3, 9, SK_FG);
    }
}

/* FROST: a sample rate in kHz as it is written: 44.1, 22.05, 11.025, 48, 88.2 */
static char *put_khz(char *p, uint32_t hz)
{
    p = put_dec(p, hz / 1000);
    uint32_t f = hz % 1000;
    if (f) {
        *p++ = '.';
        *p++ = (char)('0' + f / 100);
        if (f % 100) {
            *p++ = (char)('0' + f / 10 % 10);
            if (f % 10)
                *p++ = (char)('0' + f % 10);
        }
    }
    return p;
}

/* The format line: lossless files their rate and bit depth; lossy ones (MP3, AAC, Vorbis,
 * Opus, Musepack) their rate and mean bitrate (the decoder's 16 bits say nothing about them);
 * DSD its own rate and what it is converted to */
static void format_line(char *b)
{
    const struct entry *e = q_ent(q_cur);
    uint32_t c = e ? e->flags & F_CODEC : 0, len = player_heard.length_ms;
    uint32_t kbps = e && len > 1000 ? (uint32_t)((uint64_t)e->size * 8 / len) : 0;
    char *p = b;
    if (c == HP_CODEC_DSD) {
        uint32_t per = kbps / (player.channels ? player.channels : 2);   /* kbit/s a channel */
        uint32_t m = per > 8000 ? 256 : per > 4000 ? 128 : 64;
        p = put_str(p, "DSD");
        p = put_dec(p, m);
        p = put_str(p, m == 64 ? " 2.8 MHz" : m == 128 ? " 5.6 MHz" : " 11.3 MHz");
        p = put_str(p, " \xe2\x86\x92 ");
        p = put_khz(p, player_heard.rate);
        p = put_str(p, " kHz");
    } else {
        p = put_str(p, codec_name(c));
        p = put_str(p, "  ");
        p = put_khz(p, player_heard.rate);
        p = put_str(p, " kHz  ");
        int lossy = c == HP_CODEC_MP3 || c == HP_CODEC_AAC || c == HP_CODEC_VORBIS ||
                    c == HP_CODEC_OPUS || c == HP_CODEC_MPC || c == HP_CODEC_WMA;
        if (lossy && kbps) {
            p = put_dec(p, kbps);
            p = put_str(p, " kbps");
        } else {
            p = put_dec(p, player_heard.bps);
            p = put_str(p, " bit");
        }
    }
    *p = 0;
}

/* A book's third line: "chapter 3/12" (its files), or inside an .m4b its chapter, number and
 * title; drawn again when the chapter changes */
static void book_line(int force)
{
    static char line[64];
    static int shown = -2;
    int c = chapter_at(tg.ch, now_ms());
    if (!force && c == shown)
        return;
    shown = c;
    char *p = line;
    if (c >= 0) {
        p = put_str(p, "ch ");
        p = put_dec(p, (uint32_t)c + 1);
        p = put_str(p, "/");
        p = put_dec(p, tg.ch->n);
        if (tg.ch->title[c][0]) {
            p = put_str(p, " \xc2\xb7 ");
            p = put_str(p, tg.ch->title[c]);
        }
    } else {
        p = put_str(p, "chapter ");
        p = put_dec(p, (uint32_t)q_cur + 1);
        p = put_str(p, " of ");
        p = put_dec(p, (uint32_t)q_n);
    }
    *p = 0;
    marquee_set(&mq[2], ly->ax0, ly->ax1, ly->ay, line, DIR_FG);
}


/* ---- FROST 1.2j: portrait, a tape deck. On top, the cassette in the deck's door (its label: the
 * side, A internal or B card, and the album; its window: both reels and the place in the queue;
 * its notch: the format); under it the deck's display (title, artist, the clock and the jack,
 * elapsed, volume and total, the tape's progress, Bluetooth, EQ and ReplayGain), the meters, the
 * transport keys (the one down shows the state) and the next track ---- */
static char *put_vol(char *p)                   /* "-40 dB", "0 dB", "Mute" */
{
    if (play_level == VOL_MUTE)                 /* 1.2e: "Mute", and 0 dB without a sign */
        return put_str(p, "Mute");
    p = play_level ? put_str(p, "-") : p;
    p = put_dec(p, (uint32_t)play_level / 2);
    return put_str(p, " dB");
}

static char *put_rg(char *p)                    /* "RG-6.5" */
{
    unsigned a = (unsigned)(rg_steps < 0 ? -rg_steps : rg_steps);
    p = put_str(p, "RG");
    *p++ = rg_steps < 0 ? '-' : '+';
    p = put_dec(p, a / 2);
    *p++ = '.';
    *p++ = a % 2 ? '5' : '0';
    return p;
}

#define DK_TAPE  (SHELL)                        /* the cassette's body */
#define DK_NOTCH (mix(BG, SHELL, 40))
static uint16_t tape_at(int x, int y)
{
    (void)x;
    (void)y;
    return DK_TAPE;
}

static void box(int x, int y, int w, int h, uint16_t c, uint16_t edge, uint16_t under)
{
    lcd_fill(x, y, w, h, edge);
    lcd_fill(x + 1, y + 1, w - 2, h - 2, c);
    lcd_fill(x, y, 1, 1, under);                /* the corners, rounded */
    lcd_fill(x + w - 1, y, 1, 1, under);
    lcd_fill(x, y + h - 1, 1, 1, under);
    lcd_fill(x + w - 1, y + h - 1, 1, 1, under);
}

/* The format, split for the deck: on the cassette's notch "FLAC 24/96", "MP3 44.1",
 * "DSD64→88.2" (what it is converted to); a lossy file's mean bitrate in 'kb' ("320 kbps", else
 * "") for the display */
static void format_short(char *b, char *kb)
{
    const struct entry *e = q_ent(q_cur);
    uint32_t c = e ? e->flags & F_CODEC : 0, len = player_heard.length_ms;
    uint32_t kbps = e && len > 1000 ? (uint32_t)((uint64_t)e->size * 8 / len) : 0;
    char *p = put_str(b, c == HP_CODEC_DSD ? "DSD" : codec_name(c));
    int lossy = c == HP_CODEC_MP3 || c == HP_CODEC_AAC || c == HP_CODEC_VORBIS ||
                c == HP_CODEC_OPUS || c == HP_CODEC_MPC || c == HP_CODEC_WMA;
    *kb = 0;
    if (c == HP_CODEC_DSD) {
        uint32_t per = kbps / (player.channels ? player.channels : 2);
        p = put_dec(p, per > 8000 ? 256 : per > 4000 ? 128 : 64);
        p = put_str(p, "\xe2\x86\x92");
        p = put_khz(p, player_heard.rate);
    } else {
        p = put_str(p, " ");
        if (!lossy || !kbps) {
            p = put_dec(p, player_heard.bps);
            p = put_str(p, "/");
        } else
            *put_str(put_dec(kb, kbps), " kbps") = 0;
        p = put_khz(p, player_heard.rate);
    }
    *p = 0;
}

static char dk_kbps[16];                        /* the bitrate line of the display */

static void deck(void)
{
    for (int y = 0; y < LCD_H; y++)             /* the deck's body, lit from the top */
        lcd_fill(0, y, LCD_W, 1, shell_at(0, y));
    lcd_fill(0, 0, LCD_W, 18, BG);              /* the status strip, the next track's */
    lcd_fill(0, 302, LCD_W, LCD_H - 302, BG);
    if (th->deco & THEME_JEWELS) {              /* gold piping, a row of stones under the door */
        static const uint16_t stone[3] = { RGB(236, 186, 60), RGB(210, 30, 44), RGB(40, 80, 200) };
        lcd_fill(1, 18, 1, 284, stone[0]);
        lcd_fill(LCD_W - 2, 18, 1, 284, stone[0]);
        for (int x = 12, k = 0; x < LCD_W - 10; x += 7, k++) {
            aa_disc(x, 132, 26, stone[k % 3], shell_at);
            lcd_fill(x, 131, 1, 1, 0xffff);
        }
    }
    if (th->deco & THEME_BULBS) {               /* stitching down the sides, bulbs under the door */
        uint16_t thread = mix(SHELL, FG, 70);
        for (int y = 20; y < 300; y += 5) {
            lcd_fill(2, y, 1, 3, thread);
            lcd_fill(LCD_W - 3, y, 1, 3, thread);
        }
        for (int x = 11, n = 0; x < LCD_W - 8; x += 10, n++)
            bulb(x, 132, n % 5 != 4);
    }
    /* the door: a dark frame, the cassette behind its glass */
    box(5, 20, 160, 110, mix(BG, SHELL, 40), mix(SHELL, FG, 70), shell_at(0, 20));
    lcd_fill(9, 24, 152, 102, mix(BG, 0, 120));
    box(13, 30, 144, 92, DK_TAPE, mix(SHELL, FG, 50), mix(BG, 0, 120));
    box(LB_X0, LB_Y0, LB_X1 - LB_X0, LB_Y1 - LB_Y0, BG, BG, DK_TAPE);  /* its label */
    if (th->deco & THEME_GRID)
        chrome_band(LB_X0 + 2, 35, LB_X1 - LB_X0 - 4);
    else {
        lcd_fill(LB_X0 + 2, 37, LB_X1 - LB_X0 - 4, 2, ACCENT);
        lcd_fill(LB_X0 + 2, 39, LB_X1 - LB_X0 - 4, 1, mix(ACCENT, BG, 128));
        lcd_fill(LB_X0 + 2, 40, LB_X1 - LB_X0 - 4, 1, TITLE_FG);
    }
    cass_window();
    for (int y = 100; y < 122; y++) {           /* its notch, the slanted edges smoothed */
        int e16 = 48 * 16 - (y - 100) * 6, xl = e16 >> 4, f = e16 & 15, xr = 170 - xl;
        lcd_fill(xl + 1, y, xr - xl - 1, 1, DK_NOTCH);
        lcd_fill(xl, y, 1, 1, mix(DK_TAPE, DK_NOTCH, 256 - f * 16));
        lcd_fill(xr, y, 1, 1, mix(DK_TAPE, DK_NOTCH, 256 - f * 16));
    }
    for (int k = 0; k < 4; k++)                 /* its screws */
        aa_disc(k & 1 ? 153 : 17, k & 2 ? 118 : 34, 2 * 16, mix(DIM, FG, 60), tape_at);
    /* the display, the meters' recess */
    box(6, 135, 158, 98, mix(BG, 0, 60), mix(SHELL, FG, 40), shell_at(0, 135));
    lcd_fill(9, 138, 152, 92, BG);
    box(8, 237, 154, 26, mix(BG, 0, 60), mix(BG, 0, 60), shell_at(0, 237));
    cs_r16[0] = cs_r16[1] = cs_hub[0] = cs_hub[1] = -1;
    reels(1);
    vu_reset();
}

/* The transport keys, piano style: the one of the state down and lit */
static int keys_shown = -1;

static void deck_keys(int force)
{
    static const char *const sym[5] = {
        "\xe2\x97\x80\xe2\x97\x80", "\xe2\x96\xb6", "\xe2\x96\xb6\xe2\x96\xb6", "\xe2\x96\xa0",
        "\xe2\x80\x96",
    };
    int st = !q_playing || audio_paused ? (parked || audio_paused ? 4 : 3) : 1;
    if (!force && st == keys_shown)
        return;
    keys_shown = st;
    for (int i = 0; i < 5; i++) {
        int x0 = 8 + i * 31, down = i == st, top = 268 + (down ? 3 : 0);
        uint16_t face = down ? mix(SHELL, ACCENT, 160) : mix(SHELL, FG, 90);
        for (int y = 268; y < top; y++)
            lcd_fill(x0, y, 30, 1, shell_at(0, y));
        box(x0, top, 30, 299 - top, face, mix(SHELL, BG, 120), shell_at(0, top));
        lcd_fill(x0 + 1, 296, 28, 2, mix(SHELL, BG, 160));
        int w = lcd_text_width(sym[i]);
        lcd_text_clip(x0 + (30 - w) / 2, top + 6, sym[i], x0 + 29, down ? BG : mix(SHELL, BG, 180), face);
    }
}

static int dk_sig = -1;                         /* what the display's small lines show */

static void draw_deck(int full)
{
    char b[64], *p;
    if (full) {
        mq[0].w = mq[1].w = mq[2].w = 0;
        deck();
        keys_shown = dk_sig = -1;
    }
    status_line();
    deck_keys(0);
    if (!q_playing && !q_n) {
        if (full) {
            marquee_set(&mq[0], TX0, TX1, ly->ty[0], "FROST", TITLE_FG);
            marquee_set(&mq[1], TX0, TX1, ly->ty[1], "nothing plays", DIM);
            marquee_set(&mq[2], ly->ax0, ly->ax1, ly->ay, "PLAY on a file", DIM);
        }
        return;
    }
    if (full) {
        const struct entry *e = q_ent(q_cur);
        const char *nm = tg.title[0] ? tg.title : q_full_name(q_cur);
        marquee_set(&mq[0], TX0, TX1, ly->ty[0], nm, FG);
        marquee_set(&mq[1], TX0, TX1, ly->ty[1], tg.artist[0] ? tg.artist : "unknown artist", TITLE_FG);
        /* the label: the side (A internal, B card), the album or the book's chapter */
        lcd_fill(22, 45, 11, 11, TITLE_FG);
        lcd_text_clip(24, 42, e && (e->flags & F_SD) ? "B" : "A", 33, BG, TITLE_FG);
        if (q_book)
            book_line(1);
        else
            marquee_set(&mq[2], ly->ax0, ly->ax1, ly->ay, tg.album[0] ? tg.album : q_folder, DIR_FG);
        /* the place in the queue, in the window between the reels */
        p = put_dec(b, (uint32_t)q_cur + 1);
        *p = 0;
        int w = lcd_text_width(b);
        lcd_text_clip(85 - w / 2, 60, b, ly->gap1, FG, BG);
        p = put_str(b, "/");
        p = put_dec(p, (uint32_t)q_n);
        *p = 0;
        w = lcd_text_width(b);
        lcd_text_clip(85 - w / 2 > ly->gap0 ? 85 - w / 2 : ly->gap0, 75, b, ly->gap1, DIM, BG);
        /* the format, on the notch */
        format_short(b, dk_kbps);
        w = lcd_text_width(b);
        lcd_text_clip(85 - w / 2 > 46 ? 85 - w / 2 : 46, ly->fmt_y, b, 124, DIM, DK_NOTCH);
        /* the next track */
        int nx = q_next_index(q_cur, 0);
        lcd_fill(0, ly->nx_y, LCD_W, 16, BG);
        if (nx >= 0 && nx != q_cur) {
            int x = lcd_glyph(ly->nx_x, ly->nx_y, 0x2192, ACCENT, BG) + ly->nx_x + 2;
            lcd_text_clip(x, ly->nx_y, q_name(nx), LCD_W - ly->nx_x, DIM, BG);
        } else if (nx < 0 && play_mode == MODE_FOLDERS) {
            int x = lcd_glyph(ly->nx_x, ly->nx_y, 0x21c9, ACCENT, BG) + ly->nx_x + 2;
            lcd_text_clip(x, ly->nx_y, "the next folder", LCD_W - ly->nx_x, DIM, BG);
        }
    }
    if (q_book)
        book_line(0);
    /* the small lines: the clock and the jack, Bluetooth, EQ, ReplayGain (when they change) */
    struct rtc_tm t;
    int sig = (rtc_get(&t) == 1 ? t.hour * 60 + t.min + 1 : 0) << 8 | jack_out << 4 |
              bt_linked() << 3 | eq_active() << 2 | (rg_mode != RG_MODE_OFF && rg_tag != RG_NONE) << 1;
    sig ^= rg_steps << 20;
    if (sig != dk_sig) {
        dk_sig = sig;
        put_clock(b);
        lcd_fill(12, 173, 146, 16, BG);
        lcd_text_clip(14, 173, b, 118, DIM, BG);
        const char *jk = jack_out == 2 ? "4.4" : jack_out == 1 ? "3.5" : "";
        if (*jk) {
            int jw = lcd_text_width(jk) + 6;
            lcd_fill(156 - jw, 175, jw, 12, ACCENT);
            lcd_text_clip(156 - jw + 3, 173, jk, 153, BG, ACCENT);
        }
        lcd_fill(12, 214, 146, 16, BG);
        int x = 14, xr = 156;
        if (rg_mode != RG_MODE_OFF && rg_tag != RG_NONE) {
            p = put_rg(b);
            *p = 0;
            int track = rg_src == RG_TRACK;
            xr -= lcd_text_width(b);
            lcd_text(xr, 214, b, track ? RG_TRACK_BG : DIM, BG);
            xr -= 6;
        }
        if (bt_linked())
            x = lcd_text(x, 214, "BT ", ACCENT, BG);
        if (eq_active())
            x = lcd_text(x, 214, "EQ ", ACCENT, BG);
        if (dk_kbps[0])                         /* a lossy file's bitrate, when it fits */
            lcd_text_clip(x, 214, dk_kbps, xr, DIM, BG);
    }
    /* the counter row: elapsed, volume, total; or, seeking, the target and how far */
    lcd_fill(12, ly->ty[3], 146, 16, BG);
    if (sk_on) {
        p = put_str(b, sk_ms >= sk_from ? "+" : "-");
        p = fmt_time(p, sk_ms >= sk_from ? sk_ms - sk_from : sk_from - sk_ms);
        p = put_str(p, " ");
        p = fmt_time(p, sk_ms);
        *p = 0;
        int w = lcd_text_width(b);
        lcd_text_clip(85 - w / 2, ly->ty[3], b, 158, SK_FG, BG);
        tape_bar(now_ms(), player_heard.length_ms, (int)sk_ms);
        lcd_fill(12, 214, 146, 16, BG);
        lcd_text_clip(14, 214, "PLAY go  BACK no", 158, SK_FG, BG);
        dk_sig = -1;                            /* (the small line again after) */
        return;
    }
    p = fmt_time(b, now_ms());
    *p = 0;
    lcd_text_clip(14, ly->ty[3], b, 62, FG, BG);
    p = fmt_time(b, player_heard.length_ms);
    *p = 0;
    text_right(108, 156, ly->ty[3], b, DIM, BG);
    p = put_vol(b);
    *p = 0;
    int w = lcd_text_width(b);
    lcd_text_clip(85 - w / 2, ly->ty[3], b, 108, FG, BG);
    tape_bar(now_ms(), player_heard.length_ms, -1);
}

/* The play screen (FROST): everything framed in the cassette */
void draw_playing(int full)
{
    char b[96], *p;
    ly = lcd_rot ? &lay_port : &lay_land;
    if (ly->deck) {
        draw_deck(full);
        return;
    }
    if (full) {
        mq[0].w = mq[1].w = mq[2].w = 0;
        cassette();
    }
    status_line();
    if (!q_playing && !q_n) {
        if (full) {
            marquee_set(&mq[0], TX0, TX1, ly->ty[0] + 2, "FROST", TITLE_FG);
            marquee_set(&mq[1], TX0, TX1, ly->ty[1] + 4, "nothing plays", DIM);
            marquee_set(&mq[2], TX0, TX1, ly->ty[2] + 4, "PLAY on a file", DIM);
        }
        return;
    }
    if (full) {
        const char *nm = tg.title[0] ? tg.title : q_full_name(q_cur);
        marquee_set(&mq[0], TX0, TX1, ly->ty[0], nm, FG);
        marquee_set(&mq[1], TX0, TX1, ly->ty[1], tg.artist[0] ? tg.artist : "unknown artist", TITLE_FG);
        if (q_book) {
            book_line(1);
        } else
            marquee_set(&mq[2], ly->ax0, ly->ax1, ly->ay, tg.album[0] ? tg.album : q_folder, DIR_FG);
        /* the format, on the label under the tape (FROST: as the file is) */
        format_line(b);
        lcd_text_clip(LB_X0 + 6, ly->fmt_y, b, ly->fmt_x1, DIM, BG);
        /* the next track, in the bottom of the shell */
        int nx = q_next_index(q_cur, 0);
        if (nx >= 0 && nx != q_cur) {
            int x = lcd_glyph(ly->nx_x, ly->nx_y, 0x2192, ACCENT, BG) + ly->nx_x + 2;
            lcd_text_clip(x, ly->nx_y, q_name(nx), LCD_W - ly->nx_x, DIM, BG);
        } else if (nx < 0 && play_mode == MODE_FOLDERS) {   /* the end of this folder */
            int x = lcd_glyph(ly->nx_x, ly->nx_y, 0x21c9, ACCENT, BG) + ly->nx_x + 2;
            lcd_text_clip(x, ly->nx_y, "the next folder", LCD_W - ly->nx_x, DIM, BG);
        }
    }
    if (sk_on) {                                /* the target, how far */
        p = put_str(b, sk_ms >= sk_from ? "+" : "-");
        p = fmt_time(p, sk_ms >= sk_from ? sk_ms - sk_from : sk_from - sk_ms);
        p = put_str(p, " ");
        *p = 0;
        int w = lcd_text_width(b);
        char t[24];
        fmt_time(t, sk_ms);
        int w2 = lcd_text_width(t), x = TX0 + (TX1 - TX0 - w - w2) / 2;
        lcd_fill(TX0, ly->ty[3], x - TX0, 16, BG);
        x = lcd_text(x, ly->ty[3], b, SK_FG, BG);
        x = lcd_text(x, ly->ty[3], t, FG, BG);
        lcd_fill(x, ly->ty[3], TX1 - x, 16, BG);
        tape_bar(now_ms(), player_heard.length_ms, (int)sk_ms);
        lcd_text_clip(ly->vol_x0, ly->vol_y, "PLAY go  BACK no", LB_X1 - 6, SK_FG, BG);
        return;
    }
    if (q_book)
        book_line(0);                           /* a new chapter inside the .m4b: said */
    p = fmt_time(b, now_ms());
    p = put_str(p, " / ");
    p = fmt_time(p, player_heard.length_ms);
    *p = 0;
    int w = lcd_text_width(b), x = TX0 + (TX1 - TX0 - w) / 2;
    lcd_fill(TX0, ly->ty[3], x - TX0, 16, BG);
    x = lcd_text(x, ly->ty[3], b, FG, BG);
    lcd_fill(x, ly->ty[3], TX1 - x, 16, BG);
    tape_bar(now_ms(), player_heard.length_ms, -1);
    /* the volume and the ReplayGain, right of the format */
    p = put_vol(b);
    if (rg_mode != RG_MODE_OFF && rg_tag != RG_NONE)
        p = put_rg(put_str(p, "  "));
    *p = 0;
    int track = rg_mode != RG_MODE_OFF && rg_tag != RG_NONE && rg_src == RG_TRACK;
    text_right(ly->vol_x0, LB_X1 - 6, ly->vol_y, b, track ? RG_TRACK_BG : FG, BG);
}

/* An action on the play screen (keymap.h), or a playback action given on the browser: VOL+/VOL-
 * volume, PLAY pause / play, PLAY held next track (stop past the last), BACK start of the track
 * or the one before, BACK held the play mode (the defaults). Returns UI_*. */
/* FROST: a chapter of the .m4b heard (book.h): from its start */
static void chapter_go(uint32_t ms)
{
    if (parked) {
        parked_ms = ms;
        resume_save();
        return;
    }
    player_seek_hint(ms ? ms : 1);
    play_index(q_cur);
}

int play_action(int a, int repeat)
{
    (void)repeat;
    int ch = q_book ? chapter_at(tg.ch, now_ms()) : -1;     /* FROST: inside an .m4b */
    if (ch >= 0 && (q_playing || parked) && (a == A_NEXT || a == A_PREV)) {
        if (a == A_NEXT && ch + 1 < (int)tg.ch->n) {
            chapter_go(tg.ch->ms[ch + 1]);
            return UI_QUICK | UI_FULL;
        }
        if (a == A_PREV && (now_ms() - tg.ch->ms[ch] > 3000 || ch > 0)) {
            chapter_go(now_ms() - tg.ch->ms[ch] > 3000 ? tg.ch->ms[ch] : tg.ch->ms[ch - 1]);
            return UI_QUICK | UI_FULL;
        }
    }
    if (a == A_VOL_UP)
        volume(-2);
    else if (a == A_VOL_DOWN)
        volume(2);
    else if (a == A_PLAYPAUSE) {
        if (q_playing) {
            audio_pause(!audio_paused);
            resume_save();
        }
        else if (q_n) {
            if (parked)                         /* FROST: a book goes 5 s back after a pause */
                player_seek_hint(q_book ? (parked_ms > 5000 ? parked_ms - 5000 : 1) : parked_ms);
            play_index(q_cur);
        }
    } else if (a == A_NEXT) {
        int n = q_next_index(q_cur, 1);
        if (n >= 0)
            play_index(n);
        else if (play_mode == MODE_FOLDERS && (q_playing || parked) && q_next_folder() == 0) {
            parked = 0;                         /* FROST: on to the next folder */
            play_index(0);
            return UI_QUICK | UI_FULL;
        }
        else if (q_n && (q_playing || parked)) {
            play_stop(STOP_NOW);                /* past the end of the queue: stopped there, */
            parked = 0;                         /* PLAY plays the last track from its start */
            player_heard.time_ms = 0;
            log_printf("ui: end of the queue (next on the last track)");
            resume_save();
        }
    } else if (a == A_PREV) {
        if (q_n) {
            int prev = q_prev_index(q_cur);     /* shuffle: the one played before */
            if (player_heard.time_ms > 3000 || prev < 0)
                play_index(q_cur);              /* back to the start of the track */
            else
                play_step(prev, -1);
        }
    } else if ((a == A_MODE || a == A_SHUFFLE) && !q_book) {     /* a book stays in order */
        if (a == A_MODE)
            play_mode = (play_mode + 1) % MODE_COUNT;
        else
            play_mode = play_mode == MODE_SHUFFLE ? MODE_ORDER : MODE_SHUFFLE;
        rnd ^= ticks();
        if (play_mode == MODE_SHUFFLE)
            q_shuffle_new();
        resume_save();
    } else if ((a == A_FWD || a == A_REW) && (q_playing || parked) && player_heard.length_ms) {
        seek_begin();                           /* 10 s at once (a book: 30 s) */
        for (int k = 0; k < (q_book ? book_skip_s / 10 : 1); k++)
            seek_move(a == A_FWD ? 1 : -1, 0);
        if (key_held() && sk_on) {              /* 1.2n: a held key goes on (ui_main), */
            sk_hold = a == A_FWD ? 1 : -1;      /* faster and faster, until it is let go */
            return UI_QUICK | UI_FULL;
        }
        seek_end(1);
        return UI_QUICK | UI_FULL;
    }
    return UI_QUICK;                            /* the bands redrawn, not the title: a new track */
}                                               /* sets a full drawing (ui_main) */

/* A key while seeking: VOL+/VOL- move the target, PLAY or MENU go there, BACK cancels */
int seek_key(const struct key_ev *e)
{
    if (key_is_vol(e->key)) {
        seek_move(key_vol_up(e->key) ? 1 : -1, e->type == EV_REPEAT);
        return UI_QUICK;
    }
    if (e->type != EV_PRESS)
        return UI_QUICK;
    seek_end(e->key != KEY_BACK);               /* PLAY, MENU: go there; BACK: cancel */
    return UI_QUICK | UI_FULL;
}
