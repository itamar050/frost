/* FROST 1.2k: an audiobook's speed, x1.25 to x2, at the same pitch (no chipmunk): core B's PCM is
 * time-stretched on its way into the DAC ring (stretch.c). At x1, outside a book or above 48 kHz
 * nothing changes: player.c copies the PCM as before. */
#ifndef STRETCH_H
#define STRETCH_H

#include <stdint.h>

#define SPEEDS 5
extern int book_speed;                          /* 0..4: x1, x1.25, x1.5, x1.75, x2 */
extern const char *const speed_names[SPEEDS];   /* "1x", "1.25x" ... */

int stretch_on(void);                           /* a book, sped up, at 48 kHz or less */
/* Core B's output ring from offset rd (avail bytes there; end: no more will come) into the DAC
 * ring, faster; returns the new read offset */
uint32_t stretch_copy(uint32_t rd, uint32_t avail, int end);
int32_t stretch_src(int32_t dac_bytes);         /* bytes of the DAC ring as bytes of the source */

#endif
