/* USB mass storage (bulk only transport, SCSI transparent command set): drive 0 the user volume
 * of the eMMC, sectors [base, base + count); 1.2l: drive 1 the whole microSD card, when one is
 * in. Read only or read/write. */
#ifndef MSC_H
#define MSC_H

#include <stdint.h>

struct msc_lun {
    uint32_t base, count;       /* exposed sectors */
    int writable;
    int ejected;                /* START STOP UNIT with eject */
    int sd;                     /* the microSD card (sd.c) */
};

struct msc_state {
    struct msc_lun lun[2];
    int luns;
    uint32_t commands, read_sectors, written_sectors, errors;
    uint8_t last_op;
    int ejected;                /* every drive ejected */
};

extern struct msc_state msc;

int msc_start(uint32_t base, uint32_t count, int writable);  /* <0: write fence refused */
void msc_add_sd(uint32_t count, int writable);  /* 1.2l: the card as a second drive */
void msc_poll(void);            /* one step; call in a loop with usb_service() */

#endif
