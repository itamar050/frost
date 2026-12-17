/* AAC-LC for our core B runtime (ETUDE §55), with the PacketVideo decoder of AOSP
 * (third_party/pvaacdec, Apache-2.0; since FROST 1.2o with AAC+: SBR and parametric stereo).
 * Core A reads the MP4 container and its tables and feeds a packet stream (hifi_proto.h): a
 * header, the AudioSpecificConfig, then each AAC frame with its length. The decoder gives 1024
 * frames of 16-bit interleaved stereo per AAC frame, 2048 at twice the core's rate with SBR (an
 * AAC core at 24 kHz or less: HE-AAC, or upsampled); it duplicates mono itself (desiredChannels
 * 2). Core A counts the track at that output rate (h.rate); the frames the header says to skip
 * (the encoder delay, or what comes before a seek target) and those past the length (the
 * padding) are dropped. */
#include <stdbool.h>
#include <string.h>
#include "rt.h"
#include "aacfft.c"
#include "pvmp4audiodecoder_api.h"

#define MEM_SIZE    (112 * 1024)        /* PVMP4AudioDecoderGetMemRequirements(): 105.7 KiB with AAC+ (48.7 without); 108.1 KiB on a 64-bit host */
#define FRAME_MAX   4096                /* an AAC frame: at most 6144 bits per channel */

const uint32_t codec_id = HP_CODEC_AAC;

static uint8_t mem[MEM_SIZE] __attribute__((aligned(8)));
static int16_t pcm[2048 * 2] __attribute__((aligned(4)));   /* 2048 frames with SBR */
static uint8_t frame[FRAME_MAX];
static tPVMP4AudioDecoderExternal ext;
static uint32_t per;                    /* frames per AAC frame: 1024, 2048 with SBR */
static uint32_t skip, left;             /* frames still to drop, to write (0xffffffff: all) */

int codec_open(void)
{
    struct hp_pkt_header h;
    /* The configuration (64 bytes at most) and zeros after it: the decoder's bit reader is not
     * bounded, and a program config element can read some 600 bytes (ETUDE §63) */
    static uint8_t cfg[64 + 1024];
    memset(cfg, 0, sizeof cfg);
    if (in_read_wait(&h, sizeof h) < sizeof h || h.magic != HP_PKT_MAGIC)
        return -HP_ERR_FORMAT;
    if (h.config_len > 64 || in_read_wait(cfg, h.config_len) < h.config_len)
        return -HP_ERR_FORMAT;
    if (PVMP4AudioDecoderGetMemRequirements() > sizeof mem || !h.rate || h.channels < 1 ||
        h.channels > 2)
        return REFUSE(HP_ERR_UNSUPPORTED, HP_WHY_CHANNELS);
    /* FROST 1.2o: first with AAC+; kept when the decoder doubles the rate to the one core A
     * counted (SBR signalled in the configuration, mp4.c). Otherwise set up again without it:
     * AAC-LC decoded exactly as before (with AAC+, the decoder would also double any AAC-LC at
     * 24 kHz or less, and wrongly without SBR data) */
    for (int plus = 1; plus >= 0; plus--) {
        memset(&ext, 0, sizeof ext);
        ext.outputFormat = OUTPUTFORMAT_16PCM_INTERLEAVED;
        ext.desiredChannels = 2;
        ext.aacPlusEnabled = plus;
        if (PVMP4AudioDecoderInitLibrary(&ext, mem))
            return REFUSE(HP_ERR_UNSUPPORTED, HP_WHY_MEMORY);
        ext.pInputBuffer = cfg;
        ext.inputBufferCurrentLength = (Int)h.config_len;
        ext.inputBufferMaxLength = 0;
        if (PVMP4AudioDecoderConfig(&ext, mem))
            return REFUSE(HP_ERR_UNSUPPORTED, HP_WHY_AAC_TYPE);   /* not AAC-LC, or refused */
        per = plus && ext.aacPlusEnabled && ext.aacPlusUpsamplingFactor == 2 ? 2048 : 1024;
        if (per == 2048 && (uint32_t)ext.samplingRate == h.rate)
            break;
    }
    if ((uint32_t)ext.samplingRate != h.rate)  /* core A counted another rate (SBR) */
        return REFUSE(HP_ERR_UNSUPPORTED, HP_WHY_HEAAC);
    skip = h.skip;
    left = h.length == 0xffffffffu ? 0xffffffffu :
           h.length > h.start_frame ? h.length - h.start_frame : 0;
    ctl->rate = h.rate;
    ctl->channels = h.channels;
    ctl->bits = 16;
    ctl->frame_bytes = 4;
    ctl->total_frames = h.length == 0xffffffffu ? 0 : h.length;
    ctl->start_frame = h.start_frame;
#if !defined(ECHO_NO_HWFFT) || defined(ECHO_HWTEST)
    ctl->fft_blocks = ctl->fft_soft = 0;
#endif
#if defined(ECHO_HWTEST) || defined(ECHO_FFTCMP)
    for (uint32_t i = 0; i < sizeof ctl->hwf / 4; i++)
        ((volatile uint32_t *)&ctl->hwf)[i] = 0;
#endif
    return 0;
}

int codec_run(void)
{
    uint8_t lb[2];
    if (!left || in_read_wait(lb, 2) < 2)
        return 2;
    uint32_t n = lb[0] | lb[1] << 8, got = in_read_wait(frame, n < FRAME_MAX ? n : FRAME_MAX);
    if (n > FRAME_MAX)
        in_skip(n - FRAME_MAX);                 /* not a frame: decoded as silence below */
    int err = n > FRAME_MAX || got < n;
    if (!err) {
        ext.pInputBuffer = frame;
        ext.inputBufferCurrentLength = (Int)n;
        ext.inputBufferMaxLength = 0;
        ext.inputBufferUsedLength = 0;
        ext.remainderBits = 0;
        ext.pOutputBuffer = pcm;
        ext.pOutputBuffer_plus = &pcm[2048];
        ext.repositionFlag = false;
        err = PVMP4AudioDecodeFrame(&ext, mem) != MP4AUDEC_SUCCESS;
    }
    if (err) {                                  /* damage: a frame of silence, the timing kept */
        memset(pcm, 0, per * 4);
        ctl->error_info++;
    }
    if (got < n)
        return 2;                               /* the stream ended inside a frame */
    uint32_t k = per, s = skip < k ? skip : k;
    skip -= s;
    k -= s;
    if (k > left)
        k = left;
    if (left != 0xffffffffu)
        left -= k;
    while (out_space() < k * 4)
        rt_wait();
    out_write((const uint32_t *)pcm + s, k);
    out_done(k);
    return 1;
}
