/* Tags for the play screen (step 6, ETUDE §25): title, artist, album, track number, read by core A
 * when a track starts. ID3v2.2/2.3/2.4 (then ID3v1) for MP3, Vorbis comments for FLAC, Ogg
 * Vorbis and Opus (read through the Ogg pages), RIFF INFO or an ID3v2 chunk for WAV, ID3v2 or NAME
 * and AUTH chunks for AIFF (0.74, ETUDE §53; both after the samples too). Big fields (cover art, lyrics)
 * are skipped by position, never read. Unsynchronised or compressed ID3v2 frames are skipped.
 * ReplayGain (0.55, ETUDE §35): REPLAYGAIN_TRACK/ALBUM_GAIN/PEAK in Vorbis comments and ID3v2
 * TXXX frames; R128_TRACK/ALBUM_GAIN in Opus (Q7.8 dB for -23 LUFS: +5 dB for the -18 LUFS of
 * ReplayGain; the header's output gain is applied by the decoder). */
#include <stdint.h>
#include "bytes.h"
#include "fat.h"
#include "hifi_proto.h"
#include "tags.h"
#include "book.h"
#include "text.h"

#define SCAN_MAX (512 * 1024)                   /* never look further into a file (past the */
                                                /* samples of WAV and AIFF: further than them) */

/* ---- reading the file ---- */
static struct {
    const struct fat_file *f;
    struct fat_cursor c;
    uint32_t pos;                               /* file offset of buf[0] */
    uint32_t len;
    uint32_t chunk;                             /* bytes read per miss: 2 KiB, 16 KiB for Ogg */
    uint32_t lim;                               /* SCAN_MAX, or that much past the samples */
    uint8_t buf[16384] __attribute__((aligned(4)));
} rd;

/* 'chunk' bytes from a sector boundary: whole aligned sectors, which fat_pread() reads in one
 * eMMC command per run of clusters (each command costs a fixed delay, about 0.5 ms on the
 * device). The Ogg comment header is crossed page by page: 16 KiB at a time. */
static int rd_at(uint32_t pos, uint32_t n, const uint8_t **p)
{
    if (n > sizeof rd.buf - 512 || pos >= rd.f->size || pos + n > rd.f->size || pos + n > rd.lim)
        return -1;
    if (pos < rd.pos || pos + n > rd.pos + rd.len) {
        uint32_t base = pos & ~511u, m = rd.chunk;
        if (pos + n > base + m)
            m = sizeof rd.buf;
        if (m > rd.f->size - base)
            m = rd.f->size - base;
        if (fat_pread(rd.f, &rd.c, base, rd.buf, m) != (int)m)
            return -1;
        rd.pos = base;
        rd.len = m;
    }
    *p = rd.buf + (pos - rd.pos);
    return 0;
}

static uint32_t syncsafe(const uint8_t *p) { return p[0] << 21 | p[1] << 14 | p[2] << 7 | p[3]; }

/* ---- text into a field: UTF-8 out, cut on a character boundary ---- */
/* enc: 0 Latin-1, 1 UTF-16 with BOM, 2 UTF-16 BE, 3 UTF-8, 4 UTF-16 LE (FROST: ASF) */
int tag_cp;

/* Windows-1255 or Latin-1, for an 8-bit text (enc 0) */
static int is_cp1255(const uint8_t *s, uint32_t n)
{
    if (tag_cp != TAG_CP_AUTO)
        return tag_cp == TAG_CP_HEBREW;
    uint32_t heb = 0, lat = 0, other = 0;
    for (uint32_t i = 0; i < n && s[i]; i++) {
        uint8_t b = s[i];
        if (b >= 0xe0 && b <= 0xfa)
            heb++;
        else if ((b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z'))
            lat++;
        else if (b >= 0x80 && b != 0x96 && b != 0x97 && b != 0xa0 && !(b >= 0xc0 && b <= 0xd2))
            other++;                            /* a Latin-1 letter outside the Hebrew range */
    }
    return !other && (heb >= 3 || (heb >= 2 && !lat)) && heb >= lat;
}

static void set_text(char *d, int max, const uint8_t *s, uint32_t n, int enc)
{
    int o = 0, be = enc == 2;
    int heb = enc == 0 && is_cp1255(s, n);
    uint32_t i = 0;
    if (enc == 1 && n >= 2) {
        be = s[0] == 0xfe && s[1] == 0xff;
        i = 2;
    }
    while (i < n) {
        uint32_t c;
        if (enc == 0) {
            c = s[i++];
            if (heb) {                          /* Windows-1255: letters, dashes; points dropped */
                if (c >= 0xe0 && c <= 0xfa)
                    c = 0x05d0 + (c - 0xe0);
                else if (c == 0x96 || c == 0x97)
                    c = c == 0x96 ? 0x2013 : 0x2014;
                else if (c >= 0xc0 && c <= 0xd2)
                    continue;
            }
        }
        else if (enc == 3) {
            if (!s[i])
                break;
            if (o < max - 1)
                d[o++] = (char)s[i];
            i++;
            continue;
        } else {
            if (i + 1 >= n)
                break;
            c = be ? (uint32_t)s[i] << 8 | s[i + 1] : s[i] | (uint32_t)s[i + 1] << 8;
            i += 2;
            if (c >= 0xd800 && c < 0xdc00 && i + 1 < n) {
                uint32_t c2 = be ? (uint32_t)s[i] << 8 | s[i + 1] : s[i] | (uint32_t)s[i + 1] << 8;
                if (c2 >= 0xdc00 && c2 < 0xe000) {
                    c = 0x10000 + ((c - 0xd800) << 10) + (c2 - 0xdc00);
                    i += 2;
                }
            }
        }
        if (!c)
            break;
        utf8_put(d, max, &o, c);
    }
    /* UTF-8 cut in the middle of a character (even right after its lead byte): drop it */
    if (o > 0 && enc == 3 && ((uint8_t)d[o - 1] & 0x80)) {
        int k = o - 1;
        while (k > 0 && ((uint8_t)d[k] & 0xc0) == 0x80)
            k--;
        int need = ((uint8_t)d[k] & 0xe0) == 0xc0 ? 2 : ((uint8_t)d[k] & 0xf0) == 0xe0 ? 3 : 4;
        if (o - k < need)
            o = k;
    }
    while (o > 0 && d[o - 1] == ' ')
        o--;
    d[o] = 0;
}

static uint16_t num(const char *s)
{
    uint16_t v = 0;
    while (*s >= '0' && *s <= '9')
        v = (uint16_t)(v * 10 + (*s++ - '0'));
    return v;
}

static int key_is(const uint8_t *s, uint32_t n, const char *key)  /* "KEY=", no case */
{
    uint32_t i = 0;
    for (; key[i]; i++) {
        uint8_t c = i < n ? s[i] : 0;
        if (c >= 'a' && c <= 'z')
            c = (uint8_t)(c - 32);
        if (c != (uint8_t)key[i])
            return 0;
    }
    return i < n && s[i] == '=';
}

/* ---- ReplayGain ---- */
/* "-6.54 dB" -> -654 (1/100 dB); 1 when it does not read as a number */
static int rg_parse_db(const char *s, int32_t *out)
{
    while (*s == ' ')
        s++;
    int neg = *s == '-';
    if (*s == '-' || *s == '+')
        s++;
    if (*s < '0' || *s > '9')
        return 1;
    int32_t v = 0;
    while (*s >= '0' && *s <= '9' && v < 100000)
        v = v * 10 + (*s++ - '0');
    v *= 100;
    if (*s == '.' || *s == ',') {
        s++;
        if (*s >= '0' && *s <= '9') {
            v += (*s++ - '0') * 10;
            if (*s >= '0' && *s <= '9')
                v += *s - '0';
        }
    }
    if (v > 9900)
        return 1;
    *out = neg ? -v : v;
    return 0;
}

/* "0.988525" -> Q16 */
static uint32_t rg_parse_peak(const char *s)
{
    while (*s == ' ')
        s++;
    uint32_t ip = 0, fr = 0, scale = 1;
    while (*s >= '0' && *s <= '9' && ip < 1000)
        ip = ip * 10 + (uint32_t)(*s++ - '0');
    if (*s == '.' || *s == ',')
        for (s++; *s >= '0' && *s <= '9' && scale < 1000000; s++) {
            fr = fr * 10 + (uint32_t)(*s - '0');
            scale *= 10;
        }
    if (ip >= 1000)
        return 0;
    return ip * 65536 + (uint32_t)((uint64_t)fr * 65536 / scale);
}

/* key: the field name in capitals, value: its text */
static void rg_field(struct tags *t, const char *key, const char *value)
{
    static const char *const names[] = { "REPLAYGAIN_TRACK_GAIN", "REPLAYGAIN_ALBUM_GAIN",
                                         "REPLAYGAIN_TRACK_PEAK", "REPLAYGAIN_ALBUM_PEAK",
                                         "R128_TRACK_GAIN", "R128_ALBUM_GAIN" };
    int i = 0;
    for (; i < 6; i++) {
        const char *a = key, *b = names[i];
        while (*a && *a == *b)
            a++, b++;
        if (*a == *b)
            break;
    }
    int32_t v;
    if (i < 2) {
        if (!rg_parse_db(value, &v) && t->rg_gain[i] == RG_NONE)
            t->rg_gain[i] = (int16_t)v;
    } else if (i < 4)
        t->rg_peak[i - 2] = rg_parse_peak(value);
    else if (i < 6) {                           /* signed Q7.8, -23 LUFS: before REPLAYGAIN_* */
        const char *s = value;
        int neg = *s == '-';
        if (neg || *s == '+')
            s++;
        v = 0;
        while (*s >= '0' && *s <= '9' && v < 65536)
            v = v * 10 + (*s++ - '0');
        if (v < 32768 && s != value) {
            v = (neg ? -v : v) * 100 / 256 + 500;
            t->rg_gain[i - 4] = (int16_t)v;
        }
    }
}

/* A Vorbis comment or a TXXX description: its name in capitals (rg_field matches it) */
static int rg_key(const uint8_t *s, uint32_t n, char *key, int max)
{
    int k = 0;
    for (uint32_t i = 0; i < n && s[i] && s[i] != '='; i++) {
        if (k >= max - 1)
            return 0;
        uint8_t c = s[i];
        key[k++] = (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
    }
    key[k] = 0;
    return k > 0;
}

/* One Vorbis comment "KEY=value" (UTF-8) */
static void vorbis_comment(struct tags *t, const uint8_t *s, uint32_t n)
{
    if (key_is(s, n, "TITLE"))
        set_text(t->title, sizeof t->title, s + 6, n - 6, 3);
    else if (key_is(s, n, "ARTIST"))
        set_text(t->artist, sizeof t->artist, s + 7, n - 7, 3);
    else if (key_is(s, n, "ALBUM"))
        set_text(t->album, sizeof t->album, s + 6, n - 6, 3);
    else if (key_is(s, n, "TRACKNUMBER")) {
        char v[8];
        set_text(v, sizeof v, s + 12, n - 12, 3);
        t->track = num(v);
    } else if (key_is(s, n, "DISCNUMBER")) {    /* FROST: for the order by tags */
        char v[8];
        set_text(v, sizeof v, s + 11, n - 11, 3);
        t->disc = num(v);
    } else if ((s[0] | 0x20) == 'r') {
        char key[24], v[24];
        uint32_t k = 0;
        while (k < n && s[k] != '=')
            k++;
        if (k < n && rg_key(s, k, key, sizeof key)) {
            set_text(v, sizeof v, s + k + 1, n - k - 1, 3);
            rg_field(t, key, v);
        }
    }
}

/* An ID3v2 TXXX frame: encoding, description, value */
static void id3_txxx(struct tags *t, const uint8_t *d, uint32_t n)
{
    int enc = d[0];
    uint32_t i = 1, w = enc == 1 || enc == 2 ? 2 : 1;
    while (i + w <= n && (d[i] || (w == 2 && d[i + 1])))
        i += w;
    if (i + w > n)
        return;
    char key[24], v[24];
    set_text(key, sizeof key, d + 1, i - 1, enc);
    for (int k = 0; key[k]; k++)
        if (key[k] >= 'a' && key[k] <= 'z')
            key[k] = (char)(key[k] - 32);
    if (!rg_key((const uint8_t *)key, sizeof key, key, sizeof key))
        return;
    set_text(v, sizeof v, d + i + w, n - i - w, enc);
    rg_field(t, key, v);
}

/* ---- ID3 ---- */
/* An ID3v2 tag at 'base': the start of an MP3, or a chunk of WAV and AIFF */
static uint32_t id3v2(struct tags *t, uint32_t base)
{
    const uint8_t *h;
    if (rd_at(base, 10, &h) || h[0] != 'I' || h[1] != 'D' || h[2] != '3' || h[3] < 2 || h[3] > 4)
        return 0;
    int ver = h[3], flags = h[5];
    uint32_t end = 10 + syncsafe(h + 6), pos = 10;
    if (flags & 0x80)
        return end;                             /* whole-tag unsynchronisation: not read */
    if (ver >= 3 && (flags & 0x40)) {           /* extended header */
        const uint8_t *x;
        if (rd_at(base + 10, 4, &x))
            return end;
        pos += ver == 4 ? syncsafe(x) : 4 + be32(x);
    }
    int hl = ver == 2 ? 6 : 10;
    while (pos + hl <= end) {
        const uint8_t *fh;
        if (rd_at(base + pos, (uint32_t)hl, &fh) || !fh[0])
            break;
        uint32_t size = ver == 2 ? (uint32_t)fh[3] << 16 | fh[4] << 8 | fh[5] :
                        ver == 4 ? syncsafe(fh + 4) : be32(fh + 4);
        int fflags = ver == 2 ? 0 : fh[9];
        const char *id = (const char *)fh;
        char *dst = 0;
        int max = 0, trk = 0;
        if (ver == 2) {
            if (id[0] == 'T' && id[1] == 'T' && id[2] == '2') { dst = t->title; max = sizeof t->title; }
            else if (id[0] == 'T' && id[1] == 'P' && id[2] == '1') { dst = t->artist; max = sizeof t->artist; }
            else if (id[0] == 'T' && id[1] == 'A' && id[2] == 'L') { dst = t->album; max = sizeof t->album; }
            else if (id[0] == 'T' && id[1] == 'R' && id[2] == 'K') trk = 1;
            else if (id[0] == 'T' && id[1] == 'P' && id[2] == 'A') trk = 3;
        } else {
            if (!__builtin_memcmp(id, "TIT2", 4)) { dst = t->title; max = sizeof t->title; }
            else if (!__builtin_memcmp(id, "TPE1", 4)) { dst = t->artist; max = sizeof t->artist; }
            else if (!__builtin_memcmp(id, "TALB", 4)) { dst = t->album; max = sizeof t->album; }
            else if (!__builtin_memcmp(id, "TRCK", 4)) trk = 1;
            else if (!__builtin_memcmp(id, "TPOS", 4)) trk = 3;
            else if (!__builtin_memcmp(id, "TXXX", 4)) trk = 2;
        }
        /* compressed, encrypted or unsynchronised frames are skipped */
        if ((dst || trk) && size >= 2 && !(fflags & (ver == 4 ? 0x0e : 0xc0))) {
            uint32_t n = size > 1024 ? 1024 : size;
            const uint8_t *d;
            if (!rd_at(base + pos + hl, n, &d)) {
                if (trk == 2)
                    id3_txxx(t, d, n);
                else if (trk) {
                    char v[8];
                    set_text(v, sizeof v, d + 1, n - 1, d[0]);
                    if (trk == 3)
                        t->disc = num(v);
                    else
                        t->track = num(v);
                } else
                    set_text(dst, max, d + 1, n - 1, d[0]);
            }
        }
        pos += hl + size;                       /* cover art and the rest: skipped */
    }
    return end;
}

static void id3v1(struct tags *t)
{
    const uint8_t *p;
    uint32_t sz = rd.f->size;
    if (sz < 128 || sz - 128 >= SCAN_MAX) {
        /* the end of a big file: read it on its own, the window limit does not apply */
        if (sz < 128)
            return;
        if (fat_pread(rd.f, &rd.c, sz - 128, rd.buf, 128) != 128)
            return;
        rd.len = 0;                             /* the cache now holds the tail only */
        p = rd.buf;
    } else if (rd_at(sz - 128, 128, &p))
        return;
    if (p[0] != 'T' || p[1] != 'A' || p[2] != 'G')
        return;
    if (!t->title[0])
        set_text(t->title, sizeof t->title, p + 3, 30, 0);
    if (!t->artist[0])
        set_text(t->artist, sizeof t->artist, p + 33, 30, 0);
    if (!t->album[0])
        set_text(t->album, sizeof t->album, p + 63, 30, 0);
    if (!t->track && !p[125] && p[126])
        t->track = p[126];
}

/* ---- FLAC ---- */
static void flac(struct tags *t)
{
    const uint8_t *p;
    if (rd_at(0, 4, &p) || p[0] != 'f' || p[1] != 'L' || p[2] != 'a' || p[3] != 'C')
        return;
    uint32_t pos = 4;
    for (int last = 0; !last;) {
        if (rd_at(pos, 4, &p))
            return;
        last = p[0] & 0x80;
        int type = p[0] & 0x7f;
        uint32_t len = (uint32_t)p[1] << 16 | p[2] << 8 | p[3], body = pos + 4;
        if (type == 4) {                        /* VORBIS_COMMENT */
            uint32_t q = body;
            if (rd_at(q, 4, &p))
                return;
            q += 4 + le32(p);                   /* vendor */
            if (rd_at(q, 4, &p))
                return;
            uint32_t count = le32(p);
            q += 4;
            for (uint32_t i = 0; i < count && q < body + len; i++) {
                if (rd_at(q, 4, &p))
                    return;
                uint32_t n = le32(p);
                if (n <= 512 && !rd_at(q + 4, n, &p))
                    vorbis_comment(t, p, n);
                q += 4 + n;
            }
            return;
        }
        pos = body + len;                       /* cover art: skipped */
    }
}

/* ---- Ogg: the comment packet, read as a byte stream through the pages ---- */
static struct { uint32_t page, seg_left, data, page_end; int nsegs, seg; uint8_t lace[255]; } og;

static int og_page(uint32_t pos)
{
    const uint8_t *h;
    if (rd_at(pos, 27, &h) || h[0] != 'O' || h[1] != 'g' || h[2] != 'g' || h[3] != 'S')
        return -1;
    og.nsegs = h[26];
    if (rd_at(pos + 27, (uint32_t)og.nsegs, &h))
        return -1;
    for (int i = 0; i < og.nsegs; i++)
        og.lace[i] = h[i];
    og.page = pos;
    og.data = pos + 27 + og.nsegs;
    og.seg = 0;
    uint32_t body = 0;
    for (int i = 0; i < og.nsegs; i++)
        body += og.lace[i];
    og.page_end = og.data + body;
    og.seg_left = 0;
    return 0;
}

/* The next n bytes of the stream (within the current packet's pages) into out (or skipped) */
static int og_read(uint8_t *out, uint32_t n)
{
    while (n) {
        if (og.data >= og.page_end) {
            if (og_page(og.page_end))
                return -1;
            continue;
        }
        uint32_t k = og.page_end - og.data;
        if (k > n)
            k = n;
        if (out) {
            uint32_t m = k > 2048 ? 2048 : k;
            const uint8_t *p;
            if (rd_at(og.data, m, &p))
                return -1;
            for (uint32_t i = 0; i < m; i++)
                out[i] = p[i];
            out += m;
            k = m;
        }
        og.data += k;
        n -= k;
    }
    return 0;
}

static uint32_t og_u32(void)
{
    uint8_t b[4];
    return og_read(b, 4) ? 0xffffffffu : le32(b);
}

/* After the last field: the comment packet ends with the first segment shorter than 255 bytes
 * that ends at or after the current position. Its page and the index of the next segment go to
 * core B, which then skips the whole comment header (cover art) without reading it. */
static void og_packet_end(struct tags *t)
{
    for (int pages = 0; pages < 64; pages++) {
        uint32_t end = og.page + 27 + (uint32_t)og.nsegs;
        for (int s = 0; s < og.nsegs; s++) {
            end += og.lace[s];
            if (end >= og.data && og.lace[s] < 255) {
                t->ogg_end_page = og.page;
                t->ogg_end_seg = (uint32_t)s + 1;
                og.data = end;
                return;
            }
        }
        if (og_page(og.page_end))
            return;
    }
}

static void ogg(struct tags *t)
{
    /* page 1: identification; the comment packet starts on the next page */
    if (og_page(0))
        return;
    if (og_page(og.page_end))
        return;
    uint8_t hd[8];
    if (og_read(hd, 8))
        return;
    int opus = !__builtin_memcmp(hd, "OpusTags", 8);
    if (!opus) {
        if (hd[0] != 3 || __builtin_memcmp(hd + 1, "vorbis", 6))
            return;
        og.data -= 1;                           /* "\3vorbis" is 7 bytes: one back */
    }
    uint32_t vendor = og_u32();
    if (vendor > 4096 || og_read(0, vendor))
        return;
    uint32_t count = og_u32();
    static uint8_t c[512];
    if (count > 4096)
        return;
    for (uint32_t i = 0; i < count; i++) {     /* all of them: the end goes to core B */
        uint32_t n = og_u32();
        if (n == 0xffffffffu)
            return;
        if (n <= sizeof c) {
            if (og_read(c, n))
                return;
            vorbis_comment(t, c, n);
        } else if (og_read(0, n))               /* cover art (METADATA_BLOCK_PICTURE): skipped */
            return;
    }
    og_packet_end(t);
    if (!opus && t->ogg_end_page) {             /* check: the setup header follows */
        uint8_t s[7];
        if (og_read(s, 7) || s[0] != 5 || __builtin_memcmp(s + 1, "vorbis", 6))
            t->ogg_end_page = t->ogg_end_seg = 0;
    }
}

/* ---- WAV: LIST INFO ---- */
/* The tags may follow the samples: the window goes on past them */
static void past_samples(uint32_t end)
{
    rd.lim = end < 0xffffffffu - SCAN_MAX ? end + SCAN_MAX : 0xffffffffu;
}

static void wav(struct tags *t)
{
    const uint8_t *p;
    if (rd_at(0, 12, &p) || __builtin_memcmp(p, "RIFF", 4) || __builtin_memcmp(p + 8, "WAVE", 4))
        return;
    for (uint32_t pos = 12; pos + 8 <= rd.f->size && pos < rd.lim;) {
        if (rd_at(pos, 12, &p))
            return;
        uint32_t len = le32(p + 4), next = pos + 8 + len + (len & 1);
        if (!__builtin_memcmp(p, "LIST", 4) && !__builtin_memcmp(p + 8, "INFO", 4)) {
            for (uint32_t q = pos + 12; q + 8 <= pos + 8 + len;) {
                const uint8_t *s;
                if (rd_at(q, 8, &s))
                    return;
                uint32_t n = le32(s + 4);
                char *dst = 0;
                int max = 0;
                if (!__builtin_memcmp(s, "INAM", 4)) { dst = t->title; max = sizeof t->title; }
                else if (!__builtin_memcmp(s, "IART", 4)) { dst = t->artist; max = sizeof t->artist; }
                else if (!__builtin_memcmp(s, "IPRD", 4)) { dst = t->album; max = sizeof t->album; }
                if (dst && n <= 512 && !rd_at(q + 8, n, &s))
                    set_text(dst, max, s, n, 3);
                q += 8 + n + (n & 1);
            }
        } else if (!__builtin_memcmp(p, "id3 ", 4) || !__builtin_memcmp(p, "ID3 ", 4))
            id3v2(t, pos + 8);
        else if (!__builtin_memcmp(p, "data", 4))
            past_samples(next);
        if (next <= pos)
            return;
        pos = next;
    }
}

/* AIFF and AIFF-C: chunk sizes big-endian; an "ID3 " chunk (iTunes, ffmpeg), else NAME / AUTH */
static void aiff(struct tags *t)
{
    const uint8_t *p;
    if (rd_at(0, 12, &p) || __builtin_memcmp(p, "FORM", 4) ||
        (__builtin_memcmp(p + 8, "AIFF", 4) && __builtin_memcmp(p + 8, "AIFC", 4)))
        return;
    for (uint32_t pos = 12; pos + 8 <= rd.f->size && pos < rd.lim;) {
        if (rd_at(pos, 8, &p))
            return;
        uint32_t len = be32(p + 4), next = pos + 8 + len + (len & 1);
        int name = !__builtin_memcmp(p, "NAME", 4), auth = !__builtin_memcmp(p, "AUTH", 4);
        char *dst = name && !t->title[0] ? t->title : auth && !t->artist[0] ? t->artist : 0;
        if (dst && len <= 512 && !rd_at(pos + 8, len, &p))
            set_text(dst, name ? (int)sizeof t->title : (int)sizeof t->artist, p, len, 0);
        else if (!__builtin_memcmp(p, "ID3 ", 4) || !__builtin_memcmp(p, "id3 ", 4))
            id3v2(t, pos + 8);
        else if (!__builtin_memcmp(p, "SSND", 4))
            past_samples(next);
        if (next <= pos)
            return;
        pos = next;
    }
}

/* MP4 (M4A, 0.75, ETUDE §55): moov/udta/meta/ilst; each item holds a 'data' box (type, locale,
 * then the value): ©nam, ©ART, ©alb, trkn, and ---- items named replaygain_* (beets, foobar2000) */
static int mp4_box(uint32_t pos, uint32_t end, const uint8_t **id, uint32_t *body, uint32_t *next)
{
    const uint8_t *p;
    if (pos + 8 > end || rd_at(pos, 16 < end - pos ? 16 : 8, &p))
        return -1;
    uint32_t size = be32(p);
    *id = p + 4;
    *body = pos + 8;
    if (size == 1) {
        if (end - pos < 16 || be32(p + 8))
            return -1;
        size = be32(p + 12);
        *body = pos + 16;
    } else if (!size)
        size = end - pos;
    if (size < *body - pos || size > end - pos)
        return -1;
    *next = pos + size;
    return 0;
}

static int mp4_find(uint32_t from, uint32_t end, const char *type, uint32_t *body, uint32_t *bend)
{
    const uint8_t *id;
    for (uint32_t pos = from, next; !mp4_box(pos, end, &id, body, &next); pos = next) {
        if (!__builtin_memcmp(id, type, 4)) {
            *bend = next;
            return 0;
        }
        if (!__builtin_memcmp(id, "mdat", 4))
            past_samples(next);                 /* moov after the samples (ffmpeg) */
    }
    return -1;
}

/* FROST: the chapters of an .m4b, Nero's "chpl" box in moov/udta: version 1, flags, 4 bytes,
 * a count, then each chapter: start (u64, 100 ns units), title length (u8), title */
static void mp4_chpl(struct tags *t, uint32_t b, uint32_t e)
{
    const uint8_t *p;
    struct chapters *c = t->ch;
    if (!c || rd_at(b, 9, &p))
        return;
    uint32_t pos = b + (p[0] ? 8 : 4), n;
    if (rd_at(pos, 1, &p))
        return;
    n = p[0];
    pos++;
    for (uint32_t i = 0; i < n && c->n < CH_MAX && pos + 9 <= e; i++) {
        if (rd_at(pos, 9, &p))
            return;
        uint64_t st = (uint64_t)be32(p) << 32 | be32(p + 4);
        uint32_t len = p[8];
        pos += 9;
        if (pos + len > e)
            return;
        c->ms[c->n] = (uint32_t)(st / 10000);
        c->title[c->n][0] = 0;
        if (len && !rd_at(pos, len, &p))
            set_text(c->title[c->n], CH_TITLE, p, len, 3);
        c->n++;
        pos += len;
    }
}

static uint32_t u32_at(uint32_t pos)
{
    const uint8_t *p;
    return rd_at(pos, 4, &p) ? 0 : be32(p);
}

/* A box found down a path of boxes ("mdia", "minf", "stbl"...), from [b, e) */
static int mp4_path(uint32_t b, uint32_t e, const char *const *path, uint32_t *pb, uint32_t *pe)
{
    for (; *path; path++)
        if (mp4_find(b, e, *path, &b, &e))
            return -1;
    *pb = b;
    *pe = e;
    return 0;
}

/* FROST 1.2n: the chapters of an .m4b as a QuickTime chapter track (Apple's tools write only
 * this): the track a tref/chap box names, a text track whose samples are the titles (a 16-bit
 * length, then UTF-8, or UTF-16 after a BOM) and whose sample times are the chapters' starts.
 * First the times and the places of the titles (the sample tables, in moov), then the titles
 * in the order of the file (in mdat, anywhere in the file). */
static void mp4_qtchap(struct tags *t, uint32_t mb, uint32_t me)
{
    struct chapters *c = t->ch;
    const uint8_t *id, *p;
    uint32_t want = 0, b, e, tb, next;
    static const char *const tref_chap[] = { "tref", "chap", 0 };
    for (uint32_t pos = mb; !mp4_box(pos, me, &id, &tb, &next); pos = next)
        if (!__builtin_memcmp(id, "trak", 4) && !mp4_path(tb, next, tref_chap, &b, &e) && e - b >= 4)
            want = u32_at(b);
    for (uint32_t pos = mb; want && !mp4_box(pos, me, &id, &tb, &next); pos = next) {
        if (__builtin_memcmp(id, "trak", 4) || mp4_find(tb, next, "tkhd", &b, &e) || rd_at(b, 1, &p) ||
            u32_at(b + (p[0] ? 20 : 12)) != want)
            continue;
        static const char *const mdhd[] = { "mdia", "mdhd", 0 }, *const stbl[] = { "mdia", "minf", "stbl", 0 };
        uint32_t sb, se, tts, tse, sz, sze, co, coe, sc, sce;
        if (mp4_path(tb, next, mdhd, &b, &e) || rd_at(b, 1, &p))
            return;
        uint32_t scale = u32_at(b + (p[0] ? 20 : 12));
        int wide = 0;
        if (!scale || mp4_path(tb, next, stbl, &sb, &se) || mp4_find(sb, se, "stts", &tts, &tse) ||
            mp4_find(sb, se, "stsz", &sz, &sze) || mp4_find(sb, se, "stsc", &sc, &sce) ||
            (mp4_find(sb, se, "stco", &co, &coe) && (wide = 1, mp4_find(sb, se, "co64", &co, &coe))))
            return;
        uint32_t n = u32_at(sz + 8), fixed = u32_at(sz + 4), nt = u32_at(tts + 4), ns = u32_at(sc + 4),
                 nc = u32_at(co + 4);
        uint32_t at[CH_MAX], ti = 0, tleft = nt ? u32_at(tts + 8) : 0, si = 0, chunk = 1, in_chunk = 0;
        uint64_t time = 0;
        uint32_t off = nc ? u32_at(co + 8 + (wide ? 4 : 0)) : 0;
        for (uint32_t i = 0; i < n && c->n < CH_MAX && nc; i++) {
            c->ms[c->n] = (uint32_t)(time * 1000 / scale);
            at[c->n++] = off;
            off += fixed ? fixed : u32_at(sz + 12 + 4 * i);
            while (!tleft && ++ti < nt)         /* the time of the next sample */
                tleft = u32_at(tts + 8 + 8 * ti);
            if (tleft) {
                tleft--;
                time += u32_at(tts + 12 + 8 * ti);
            }
            if (++in_chunk >= u32_at(sc + 12 + 12 * si)) {
                in_chunk = 0;
                if (++chunk > nc)
                    break;
                off = u32_at(co + 8 + (chunk - 1) * (wide ? 8 : 4) + (wide ? 4 : 0));
                while (si + 1 < ns && u32_at(sc + 8 + 12 * (si + 1)) <= chunk)
                    si++;                       /* the stsc entry of this chunk */
            }
        }
        for (uint32_t i = 0; i < c->n; i++) {   /* the titles */
            c->title[i][0] = 0;
            if (rd_at(at[i], 2, &p))
                continue;
            uint32_t len = be16(p);
            if (len > 4 * CH_TITLE)
                len = 4 * CH_TITLE;
            if (len && !rd_at(at[i] + 2, len, &p))
                set_text(c->title[i], CH_TITLE, p, len, len >= 2 && ((p[0] == 0xfe && p[1] == 0xff) ||
                                                                     (p[0] == 0xff && p[1] == 0xfe)) ? 1 : 3);
        }
        return;
    }
}

static void mp4(struct tags *t)
{
    uint32_t b, e, end = rd.f->size, cb, ce, mb, me;
    if (mp4_find(0, end, "moov", &mb, &me))
        return;
    int ud = mp4_find(mb, me, "udta", &b, &e);
    if (!ud && !mp4_find(b, e, "chpl", &cb, &ce))
        mp4_chpl(t, cb, ce);
    if (t->ch && !t->ch->n) {                   /* 1.2n: no chpl: a QuickTime chapter track */
        uint32_t lim = rd.lim;
        rd.lim = 0xffffffffu;                   /* its titles may lie anywhere in the file */
        mp4_qtchap(t, mb, me);
        rd.lim = lim;
    }
    if (ud || mp4_find(b, e, "meta", &b, &e) || mp4_find(b + 4, e, "ilst", &b, &e))
        return;
    const uint8_t *id, *p;
    for (uint32_t pos = b, ib, next; !mp4_box(pos, e, &id, &ib, &next); pos = next) {
        char *dst = 0;
        int max = 0;
        uint32_t c = be32(id), db, de;
        if (c == 0xa96e616d) { dst = t->title; max = sizeof t->title; }         /* ©nam */
        else if (c == 0xa9415254) { dst = t->artist; max = sizeof t->artist; }  /* ©ART */
        else if (c == 0xa9616c62) { dst = t->album; max = sizeof t->album; }    /* ©alb */
        else if (c != 0x74726b6e && c != 0x2d2d2d2d && c != 0x6469736b)         /* trkn, ----, disk */
            continue;
        char key[32];
        key[0] = 0;
        if (c == 0x2d2d2d2d) {                  /* ----: mean, name, data */
            uint32_t nb, ne;
            if (mp4_find(ib, next, "name", &nb, &ne) || ne - nb <= 4 || ne - nb > 4 + 31 ||
                rd_at(nb + 4, ne - nb - 4, &p) || !rg_key(p, ne - nb - 4, key, sizeof key))
                continue;
        }
        if (mp4_find(ib, next, "data", &db, &de) || de - db < 8 || de - db > 8 + 512 ||
            rd_at(db, de - db, &p))
            continue;
        uint32_t n = de - db - 8;
        if (dst)
            set_text(dst, max, p + 8, n, 3);
        else if (key[0]) {
            char v[32];
            set_text(v, sizeof v, p + 8, n, 3);
            rg_field(t, key, v);
        } else if (n >= 4 && c == 0x6469736b)
            t->disc = be16(p + 10);
        else if (n >= 4)
            t->track = be16(p + 10);
    }
}

/* APEv2 (0.80, ETUDE §61: Musepack; also WavPack, APE): a footer "APETAGEX" in the last 32
 * bytes (or before an ID3v1 tag), the items before it: value length, flags, key, value (UTF-8).
 * Title, Artist, Album, Track ("3/12"), REPLAYGAIN_* */
static void apev2(struct tags *t)
{
    uint32_t sz = rd.f->size;
    const uint8_t *p;
    rd.lim = 0xffffffffu;                       /* at the end of the file */
    for (int pass = 0; pass < 2; pass++) {
        uint32_t end = sz - (pass ? 128 : 0);   /* the footer, or before ID3v1 */
        if (end < 32 || rd_at(end - 32, 32, &p) || __builtin_memcmp(p, "APETAGEX", 8))
            continue;
        uint32_t size = le32(p + 12), n = le32(p + 16);
        if (size < 32 || size > end || size > sizeof rd.buf - 512)
            return;
        uint32_t pos = end - size, stop = end - 32;
        for (uint32_t i = 0; i < n && pos + 8 < stop; i++) {
            if (rd_at(pos, stop - pos, &p))
                return;
            uint32_t vlen = le32(p), k = 8;
            while (pos + k < stop && p[k])
                k++;                            /* the key, up to its 0 */
            if (pos + k + 1 + vlen > stop)
                return;
            const uint8_t *key = p + 8, *v = p + k + 1;
            uint32_t klen = k - 8;
            char kk[32];
            int ok = rg_key(key, klen, kk, sizeof kk);
            if (ok && !__builtin_memcmp(kk, "TITLE", 6))
                set_text(t->title, sizeof t->title, v, vlen, 3);
            else if (ok && !__builtin_memcmp(kk, "ARTIST", 7))
                set_text(t->artist, sizeof t->artist, v, vlen, 3);
            else if (ok && !__builtin_memcmp(kk, "ALBUM", 6))
                set_text(t->album, sizeof t->album, v, vlen, 3);
            else if (ok && !__builtin_memcmp(kk, "TRACK", 6)) {
                char tv[8];
                set_text(tv, sizeof tv, v, vlen, 3);
                t->track = num(tv);
            } else if (ok && !__builtin_memcmp(kk, "DISC", 5)) {
                char tv[8];
                set_text(tv, sizeof tv, v, vlen, 3);
                t->disc = num(tv);
            } else if (ok) {
                char val[32];
                set_text(val, sizeof val, v, vlen, 3);
                rg_field(t, kk, val);
            }
            pos += k + 1 + vlen;
        }
        return;
    }
}

/* FROST: WMA (ASF): the Content Description (title, author) and the Extended Content
 * Description (WM/AlbumTitle, WM/AlbumArtist, WM/TrackNumber, WM/PartOfSet), UTF-16 LE */
static int asf_key(const uint8_t *n, uint32_t len, const char *k)
{
    uint32_t i = 0;
    for (; k[i]; i++)
        if (2 * i + 1 >= len || n[2 * i] != (uint8_t)k[i] || n[2 * i + 1])
            return 0;
    return len == 2 * i || len == 2 * i + 2;
}

static void asf(struct tags *t)
{
    const uint8_t *p;
    if (rd_at(0, 30, &p) || p[0] != 0x30 || p[1] != 0x26 || p[2] != 0xb2 || p[3] != 0x75)
        return;
    uint32_t hsize = le32(p + 16), nobj = le32(p + 24), pos = 30;
    char num_s[16];
    for (uint32_t k = 0; k < nobj && pos + 24 <= hsize; k++) {
        if (rd_at(pos, 26, &p))
            return;
        uint32_t sz = le32(p + 16);
        if (sz < 24)
            return;
        if (p[0] == 0x33 && p[1] == 0x26 && p[2] == 0xb2 && p[3] == 0x75) {
            if (!rd_at(pos + 24, 10, &p)) {
                uint32_t tl = le16(p), al = le16(p + 2);
                if (tl + al < 1024 && !rd_at(pos + 34, tl + al, &p)) {
                    set_text(t->title, sizeof t->title, p, tl, 4);
                    set_text(t->artist, sizeof t->artist, p + tl, al, 4);
                }
            }
        } else if (p[0] == 0x40 && p[1] == 0xa4 && p[2] == 0xd0 && p[3] == 0xd2) {
            uint32_t n = le16(p + 24), q = pos + 26;
            for (uint32_t i = 0; i < n && q < pos + sz; i++) {
                if (rd_at(q, 2, &p))
                    return;
                uint32_t nl = le16(p);
                if (nl > 256 || rd_at(q + 2, nl + 4, &p))
                    return;
                const uint8_t *name = p;
                uint32_t type = le16(p + nl), vl = le16(p + nl + 2), v = q + 2 + nl + 4;
                int which = asf_key(name, nl, "WM/AlbumTitle") ? 1 :
                            asf_key(name, nl, "WM/AlbumArtist") ? 2 :
                            asf_key(name, nl, "WM/TrackNumber") ? 3 :
                            asf_key(name, nl, "WM/PartOfSet") ? 4 : 0;
                if (which && vl < 512 && !rd_at(v, vl, &p)) {
                    if (which == 1)
                        set_text(t->album, sizeof t->album, p, vl, 4);
                    else if (which == 2 && !t->artist[0])
                        set_text(t->artist, sizeof t->artist, p, vl, 4);
                    else if (type == 3 && vl >= 4)
                        *(which == 3 ? &t->track : &t->disc) = (uint16_t)le32(p);
                    else if (type == 0) {
                        set_text(num_s, sizeof num_s, p, vl, 4);
                        *(which == 3 ? &t->track : &t->disc) = num(num_s);
                    }
                }
                q = v + vl;
            }
        }
        pos += sz;
    }
}

void tags_read(const struct fat_file *f, uint32_t codec, struct tags *t)
{
    t->title[0] = t->artist[0] = t->album[0] = 0;
    t->track = t->disc = 0;
    if (t->ch)
        t->ch->n = 0;
    t->rg_gain[0] = t->rg_gain[1] = RG_NONE;
    t->rg_peak[0] = t->rg_peak[1] = 0;
    t->ogg_end_page = t->ogg_end_seg = 0;
    rd.chunk = codec == HP_CODEC_VORBIS || codec == HP_CODEC_OPUS ? sizeof rd.buf : 2048;
    rd.f = f;
    rd.lim = SCAN_MAX;
    rd.c.index = rd.c.cluster = 0;
    rd.pos = rd.len = 0;
    if (codec == HP_CODEC_MP3) {
        id3v2(t, 0);
        if (!t->title[0] || !t->artist[0])
            id3v1(t);
    } else if (codec == HP_CODEC_FLAC)
        flac(t);
    else if (codec == HP_CODEC_VORBIS || codec == HP_CODEC_OPUS)
        ogg(t);
    else if (codec == HP_CODEC_WAV)
        wav(t);
    else if (codec == HP_CODEC_AIFF)
        aiff(t);
    else if (codec == HP_CODEC_AAC || codec == HP_CODEC_ALAC)
        mp4(t);
    else if (codec == HP_CODEC_MPC)
        apev2(t);
    else if (codec == HP_CODEC_APE) {           /* FROST: APEv2 at the end, else ID3v1 */
        apev2(t);
        if (!t->title[0])
            id3v1(t);
    } else if (codec == HP_CODEC_WMA)
        asf(t);
    else if (codec == HP_CODEC_DSD) {           /* FROST: DSF, ID3v2 where its header says */
        uint8_t h[28];
        struct fat_cursor c = { 0, 0 };
        if (f->size >= 28 && fat_pread(f, &c, 0, h, 28) == 28 && h[0] == 'D' && h[1] == 'S' &&
            h[2] == 'D' && h[3] == ' ') {
            uint32_t meta = (uint32_t)h[20] | (uint32_t)h[21] << 8 | (uint32_t)h[22] << 16 |
                            (uint32_t)h[23] << 24;
            if (meta && !h[24] && !h[25] && !h[26] && !h[27] && meta < f->size) {
                rd.lim = f->size;
                id3v2(t, meta);
            }
        }
    }
}

/* FROST: the order of a file by its tags (the browser's "Sort files: by track") */
uint16_t tags_order(const struct fat_file *f, uint32_t codec)
{
    static struct tags kt;                      /* (kt.ch stays 0: no chapters) */
    tags_read(f, codec, &kt);
    if (!kt.track || kt.track > 999)
        return TAGS_NO_ORDER;
    uint32_t disc = kt.disc && kt.disc < 64 ? kt.disc : 1;
    return (uint16_t)(disc * 1000 + kt.track);
}
