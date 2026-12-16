/* FROST 1.2k: an audiobook's speed at the same pitch (stretch.h). SOLA, as SoundTouch's TDStretch
 * does it: the PCM is cut in sequences of 40 ms; each one is laid 8 ms over the end of the one
 * before (a crossfade), at the place within 14 ms where the two match best (the correlation of
 * their mono, every 4th frame), and the input then moves on by the speed times what was output.
 * Speech keeps its pitch and its pace sounds natural; music would warble a little.
 *
 * The input is read in place in core B's output ring: its read offset moves past what is used
 * only (the 8 ms kept for the next crossfade are copied, 16-bit). The output goes into the DAC
 * ring with audio_write(), as player.c's copy. Any jump of the read offset (a seek, a new track
 * started over), of the rate or of the frame size starts again from scratch. At the end of the
 * stream the last bit (under 70 ms) goes out unchanged. */
#include "stretch.h"
#include "audio.h"
#include "book.h"
#include "hifi_proto.h"

int book_speed;
const char *const speed_names[SPEEDS] = { "1x", "1.25x", "1.5x", "1.75x", "2x" };

#define D    4                                  /* the correlation: every 4th frame */
#define OMAX 384                                /* the overlap: 8 ms at 48 kHz */
_Static_assert((HP_OUT_SIZE & (HP_OUT_SIZE - 1)) == 0, "the output ring's size");

static int16_t mid[OMAX][2];                    /* the end of the last sequence, to fade from */
static int16_t ref[OMAX / D];                   /* its mono, every 4th frame */
static uint32_t stage[128];                     /* the crossfade on its way out */
static struct {
    int on, primed;
    uint32_t rd, fb, rate;
    uint32_t w, o, s, need;                     /* frames: sequence, overlap, seek, input needed */
    uint32_t step, frac;                        /* the input's advance per sequence, 1/65536 frame */
} st;

int stretch_on(void)
{
    return st.on = book_speed > 0 && q_book && audio.rate <= 48000;
}

int32_t stretch_src(int32_t n)
{
    return st.on ? (int32_t)((int64_t)n * (4 + book_speed) / 4) : n;
}

static inline uint32_t at(uint32_t off)
{
    return off & (HP_OUT_SIZE - 1);
}

/* A frame of the ring, the data in the high bits */
static void frame(uint32_t off, int32_t *l, int32_t *r)
{
    const volatile uint32_t *p = (const volatile uint32_t *)(HP_OUT_BASE + at(off));
    if (st.fb == 4) {
        uint32_t v = p[0];
        *l = (int32_t)(v << 16);
        *r = (int32_t)(v & 0xffff0000u);
    } else {
        *l = (int32_t)p[0];
        *r = (int32_t)p[1];
    }
}

static int32_t mono(uint32_t off)               /* 12 bits */
{
    int32_t l, r;
    frame(off, &l, &r);
    return (l >> 21) + (r >> 21);
}

static uint32_t staged;
static void stage_put(int32_t l, int32_t r)
{
    if (st.fb == 4)
        stage[staged++] = (uint32_t)l >> 16 | ((uint32_t)r & 0xffff0000u);
    else {
        stage[staged++] = (uint32_t)l;
        stage[staged++] = (uint32_t)r;
    }
    if (staged == 128) {
        audio_write(stage, sizeof stage);
        staged = 0;
    }
}

static void stage_flush(void)
{
    if (staged)
        audio_write(stage, staged * 4);
    staged = 0;
}

static void put_raw(uint32_t off, uint32_t n)   /* n bytes of the ring as they are */
{
    while (n) {
        off = at(off);
        uint32_t k = HP_OUT_SIZE - off < n ? HP_OUT_SIZE - off : n;
        audio_write((const void *)(HP_OUT_BASE + off), k);
        off += k;
        n -= k;
    }
}

static void keep_mid(uint32_t off)              /* o frames from off: the next crossfade's start */
{
    for (uint32_t i = 0; i < st.o; i++, off += st.fb) {
        int32_t l, r;
        frame(off, &l, &r);
        mid[i][0] = (int16_t)(l >> 16);
        mid[i][1] = (int16_t)(r >> 16);
    }
    for (uint32_t j = 0; j < st.o / D; j++)
        ref[j] = (int16_t)((mid[j * D][0] >> 5) + (mid[j * D][1] >> 5));
}

static int64_t match(uint32_t off)              /* how well the input at off continues mid */
{
    int32_t c = 0, e = 0;
    for (uint32_t j = 0; j < st.o / D; j++, off += D * st.fb) {
        int32_t x = mono(off);
        c += ref[j] * x;
        e += x * x;
    }
    return (int64_t)c * (c < 0 ? -c : c) / (e + 1);
}

static uint32_t seek(uint32_t rd)               /* the best start within s frames of rd */
{
    uint32_t best = 0;
    int64_t top = INT64_MIN;
    for (uint32_t k = 0; k < st.s; k += D) {    /* every 4th place, then around the best */
        int64_t m = match(rd + k * st.fb);
        if (m > top)
            top = m, best = k;
    }
    uint32_t a = best >= D - 1 ? best - (D - 1) : 0, b = best + D < st.s ? best + D : st.s;
    for (uint32_t k = a; k < b; k++) {
        if (k == best || (k - a) % D == (best - a) % D)
            continue;
        int64_t m = match(rd + k * st.fb);
        if (m > top)
            top = m, best = k;
    }
    return best;
}

static void crossfade(uint32_t in)              /* from mid into the o frames at in */
{
    uint32_t inv = 65536 / st.o;
    for (uint32_t i = 0; i < st.o; i++, in += st.fb) {
        int32_t l, r, a = mid[i][0] * 65536, b = mid[i][1] * 65536;
        frame(in, &l, &r);
        uint32_t q = i * inv;
        stage_put(a + (int32_t)((((int64_t)l - a) * q) >> 16),
                  b + (int32_t)((((int64_t)r - b) * q) >> 16));
    }
    stage_flush();
}

static void restart(uint32_t rd)
{
    st.rd = rd;
    st.fb = audio.frame_bytes;
    st.rate = audio.rate;
    st.w = st.rate * 40 / 1000;
    st.o = st.rate * 8 / 1000 / D * D;
    if (st.o > OMAX)
        st.o = OMAX;
    st.s = st.rate * 14 / 1000;
    st.frac = 0;
    st.primed = 0;
}

uint32_t stretch_copy(uint32_t rd, uint32_t avail, int end)
{
    if (rd != st.rd || audio.frame_bytes != st.fb || audio.rate != st.rate)
        restart(rd);
    st.step = (uint32_t)(4 + book_speed) * (st.w - st.o) * 16384;   /* x (4 + speed) / 4 */
    uint32_t adv = (st.step >> 16) + 1;
    st.need = st.s + st.w > adv ? st.s + st.w : adv;
    for (;;) {
        uint32_t fb = st.fb;
        if (!st.primed && avail >= st.o * fb) {
            keep_mid(rd);                       /* the first 8 ms: faded from */
            rd = at(rd + st.o * fb);
            avail -= st.o * fb;
            st.primed = 1;
            continue;
        }
        if (!st.primed || avail < st.need * fb) {
            if (!end || audio_free() < avail + st.o * fb)
                break;
            uint32_t fr = avail / fb, k = 0;    /* the end: faded into, then the rest unchanged */
            if (st.primed && fr >= st.o) {
                uint32_t s = st.s;
                if (st.s > fr - st.o + 1)
                    st.s = fr - st.o + 1;
                k = seek(rd);
                st.s = s;
                crossfade(rd + k * fb);
                k += st.o;
            }
            put_raw(rd + k * fb, avail - k * fb);
            rd = at(rd + avail);
            avail = 0;
            st.primed = 0;
            break;
        }
        if (audio_free() < (st.w - st.o) * fb)
            break;
        uint32_t in = rd + seek(rd) * fb;
        crossfade(in);
        in += st.o * fb;
        put_raw(in, (st.w - 2 * st.o) * fb);    /* the sequence's middle */
        keep_mid(in + (st.w - 2 * st.o) * fb);
        st.frac += st.step;
        uint32_t n = (st.frac >> 16) * fb;
        st.frac &= 0xffff;
        rd = at(rd + n);
        avail -= n;
    }
    st.rd = rd;
    return rd;
}
