/* Shared state and functions of the user interface modules (ETUDE §25, §42):
 *   ui.c         the main loop: keys to the screen shown, drawing, power saving
 *   browser.c    top level, folder listings, path, microSD card, browser screen and keys
 *   queue.c      play queue and play modes
 *   playback.c   tracks from the queue: open, chain, skip, stop, park, volume, ReplayGain, seek
 *   playscreen.c the play screen and its keys
 *   menu.c       main menu, date and time
 *   resume.c     resume state
 *   uidraw.c     drawing helpers */
#ifndef UI_PRIV_H
#define UI_PRIV_H

#include <stdint.h>
#include "audio.h"
#include "board.h"
#include "fat.h"
#include "hifi.h"
#include "hifi_proto.h"
#include "keys.h"
#include "lcd.h"
#include "log.h"
#include "player.h"
#include "rtc.h"
#include "sd.h"
#include "sys.h"
#include "tags.h"
#include "ui.h"
#include "keymap.h"
#include "theme.h"
#include "book.h"

#define TITLE_FG (th->title_fg)
#define DIR_FG   (th->dir_fg)
#define BAR_FG   (th->bar_fg)
#define SK_FG    (th->sk_fg)                    /* the seek target */
#define RG_TRACK_BG (th->rg_bg)                 /* ReplayGain of the track (not the album) */

/* What a key handler asks of the main loop */
#define UI_FULL       1                         /* draw the screen in full */
#define UI_QUICK      2                         /* redraw its bands soon */
#define UI_TO_PLAYING 4                         /* show the play screen */

/* ---- browser.c: listing entries (also the queue's) ----
 * FROST: a folder of up to LIST_MAX entries is held whole and sorted (folders first, natural
 * order). A bigger one has no limit: it is shown in its order on the disk (its folders first),
 * through a window of LIST_MAX entries read again around the place wanted (list_index). The
 * browser and the queue use the same rule on the same count, so their orders always agree. */
#define LIST_MAX  1000
#define DIR_MAX   LIST_MAX
#define F_DIR     0x8000
#define F_SD      0x4000                        /* on the card (else the internal volume) */
#define F_CONTIG  0x2000                        /* exFAT "no FAT chain" */
#define F_VOLROOT 0x1000                        /* the top level: a volume */
#define F_CODEC   0x0fff
#define NAME_KEEP 64                            /* bytes of a name kept (the screen shows ~40);
                                                   LIST_MAX of them fit the 16-bit pool offsets */
struct entry {
    uint32_t cluster, size;
    uint16_t name;              /* offset in the pool */
    uint16_t flags;             /* F_DIR, or the codec; F_SD, F_CONTIG, F_VOLROOT */
};
struct dir_buf {
    struct entry e[DIR_MAX];
    uint16_t order[DIR_MAX];
    uint16_t key[DIR_MAX];                      /* FROST: the order by tags (tags.h) */
    char pool[DIR_MAX * (NAME_KEEP + 1)];
};
/* A folder listing on a buffer of its own: the folder shown (browser.c), the queue's (queue.c) */
struct listing {
    struct entry *e;
    uint16_t *order;                            /* e by the sort order */
    char *pool;
    uint32_t max, pool_size, used;
    int n, full;
    int skip_empty;                             /* empty files left out (the queue; held whole) */
    int quiet;                                  /* no ui_background() while reading: a short
                                                   read from within the playback (the queue) */
    int name_keep;                              /* bytes of each name kept */
    int windowed;                               /* more than max entries: a window of the folder */
    uint32_t base;                              /* the folder's entry at order[0] */
    uint32_t total, dirs;                       /* entries of the folder, of which folders */
    struct fat_dir dir;                         /* the folder listed */
    uint16_t *key;                              /* FROST: e's order by tags, or 0 */
    int by_tag;                                 /* the files sorted by their tags */
};
/* FROST: "Sort files: by track number": the files of a folder of up to TAG_SORT_MAX files
 * sorted by disc and track number from their tags (those without after, by name); the
 * folders, and bigger folders, by name */
#define TAG_SORT_MAX 250
extern int sort_by_tag;
int list_load(struct listing *l, const struct fat_dir *d);
/* Entry 'ord' of the folder (folders first): its place in l->order, the window moved there when
 * needed; -1 when it cannot be read */
int list_index(struct listing *l, uint32_t ord);
int list_cached(const struct listing *l, uint32_t ord);   /* the same, never read: -1 */
extern int dir_n;
extern struct listing dir_l;
const char *ent_name(int i);                    /* the i-th entry shown, sorted */
const struct entry *ent(int i);
int dir_load(const struct fat_dir *d);
void dir_of_entry(const struct entry *e, struct fat_dir *d);

#define VOL_TOP   2                             /* fat_dir.vol of the top level */
#define DEPTH_MAX 16
struct path_level {
    struct fat_dir dir;         /* path[0]: the top level (VOL_TOP), path[1]: a volume's root */
    int sel, top;
    char name[64];
};
extern struct path_level path[DEPTH_MAX];
extern int depth;                               /* path[depth] is the folder shown */
void copy_name(char *d, const char *s, int max);
void path_root(int v);                          /* path[1]: the root of a volume */
int sd_open(void);                              /* the card set up and mounted, 0: ready */
void sd_forget(void);                           /* set up again at the next access */
int sd_watch(void);                             /* the detect switch: 1 redraw, 2 playback stopped */

#define ROWS   (lcd_rot ? 18 : 9)                 /* 1.2j: portrait, 18 rows of 16 px */
#define ROW_Y0 18
extern int b_dirty;                             /* the browser page must be drawn again */
void draw_browser(void);
int browser_action(int a, int repeat);     /* FROST: an action (keymap.h) on the browser */
void browser_home(void);
/* FROST 1.2j: the screen as the user holds it (LCD_LANDSCAPE, LCD_PORTRAIT, LCD_PORTRAIT_FLIPPED),
 * kept with the theme; screens not drawn for portrait yet show in landscape meanwhile */
extern int ui_orient;
void ui_set_orient(int rot);                    /* turned at once, the lists' pages fitted */

/* ---- queue.c ---- */
#define Q_DIRS 4000                             /* folders with tracks in the queue (§79) */
extern int q_n, q_cur, q_playing, q_errors;
extern char q_folder[64];                       /* the folder played (its name) */
extern int q_dec;                               /* the track core B decodes; q_cur: the one heard */
enum { MODE_ORDER, MODE_REPEAT_ALL, MODE_REPEAT_ONE, MODE_SHUFFLE, MODE_FOLDERS, MODE_COUNT };
/* FROST: MODE_FOLDERS, "all folders": at the end of the queue, the next folder with tracks (its
 * subfolders first, then the next one beside it, then up; after the last, from the top again) */
int q_next_folder(void);                        /* 0: the queue is now the next folder's */
extern int play_mode;
extern uint32_t rnd;
int q_next_index(int i, int user);              /* the track after i, or -1: end of the queue */
int q_prev_index(int i);                        /* the track before i (BACK), or -1 */
void q_shuffle_new(void);                       /* another shuffled order */
int q_shuffle_first(void);
void q_from_dir(int start);
void q_from_tree(const struct fat_dir *top, const char *name);
void q_clear(void);
/* FROST: the queue's folder (a tree: its top) and how it was built */
extern struct fat_dir q_root;
extern int q_tree;
void q_from_folder(const struct fat_dir *d, const char *name, uint32_t cluster);
void q_resort(void);                            /* FROST: Sort files changed */
int q_on_sd(void);                              /* the queue is on the card */
/* Track i: its entry and name (read again from its folder when needed; 0 / "" if unreadable) */
const struct entry *q_ent(int i);
const char *q_name(int i);
const char *q_full_name(int i);         /* FROST 1.2h: the whole name, for the title */
void q_set_codec(int i, uint32_t codec);

/* ---- playback.c ---- */
extern struct tags tg;                          /* of the track heard */
extern uint32_t heard_gen;                      /* goes up when the track heard changes */
enum { RG_MODE_ALBUM, RG_MODE_TRACK, RG_MODE_OFF, RG_MODES };
extern const char *const rg_names[RG_MODES];
extern int rg_mode, rg_steps, rg_tag, rg_src;
void rg_apply(void);
extern int parked;
extern uint32_t parked_ms;
enum { STOP_NOW, STOP_SKIP, STOP_DRAIN };
void play_stop(int how);
void play_index(int i);
void play_step(int i, int step);
#define Q_EEMPTY (-60)                          /* an empty file (0 bytes) */
extern char fail_name[64];                      /* nothing could be played: the banner */
extern int fail_code, fail_due;
extern uint32_t fail_why;
void play_failed(const char *name, int code);
/* What went wrong and what to do, for the "Cannot play" screen (code: a player error) */
void fail_text(int code, uint32_t why, const char **what, const char **hint);
void volume(int d);
extern int wired_level;
#define VOL_FLOOR 180                           /* 1.2e: play_level: -90 dB the lowest, */
#define VOL_MUTE  0xfe                          /* then muted (the DACs at -127 dB) */
#ifndef SEEK_IDLE_MS
#define SEEK_IDLE_MS 2000u
#endif
extern int sk_on, sk_cur;
extern uint32_t sk_ms, sk_from, sk_key_ms;
uint32_t now_ms(void);                          /* the position shown */
extern int sk_hold;
void seek_begin(void);
void seek_move(int d, int repeat);
void seek_end(int go);

/* ---- playscreen.c ---- */
void draw_playing(int full);
void marquee_tick(void);
int play_action(int a, int repeat);        /* FROST: an action on the play screen (or a
                                                   playback action from the browser) */
void vu_tick(void);
extern int jack_out;                            /* FROST: 0 none, 1 3.5 mm, 2 4.4 mm */                             /* FROST: the level meters of the play screen */
int seek_key(const struct key_ev *e);

/* ---- menu.c ---- */
#ifdef FROST_BT
#define M_BT_ITEM M_BT,
#else
#define M_BT_ITEM
#endif
enum { M_FILES, M_PLAYING, M_SHUFFLE_ALL, M_BOOKS, M_SPEED, M_EQ, M_BT_ITEM M_SLEEP, M_THEME, M_SCREEN, M_BRIGHT, M_BUTTONS,
       M_SORT, M_CLOCK, M_RG, M_USB_RW, M_INSTALL, M_SYSTEM, M_LOADER, M_ABOUT, M_COUNT };
/* FROST: the sleep timer (ui.c): minutes, SLEEP_CHAPTER at the end of the chapter, 0 off */
#define SLEEP_CHAPTER (-1)
extern int sleep_set;
uint32_t sleep_left_min(void);                  /* minutes left (rounded up), 0: off */
void sleep_cycle(void);
int books_screen(void);                         /* FROST: 1 when a book was started */
int main_menu(void);
void clock_screen(void);
void buttons_screen(void);                      /* FROST: the button map editor */
void about_screen(void);
void bt_screen(void);                           /* FROST: Bluetooth */
void eq_screen(void);                           /* FROST 1.2c: equalizer */
void splash(void);
void splash_boot(void);                         /* 1.2k: animated */

/* ---- resume.c ---- */
void resume_save(void);
void resume_load(void);

/* ---- uidraw.c ---- */
extern int clock_min;
char *fmt_time(char *p, uint32_t ms);
int bar_x(uint32_t pos, uint32_t len);
void progress_bar(int y, int h, uint32_t pos, uint32_t len);
void text_right(int x0, int x1, int y, const char *s, uint16_t fg, uint16_t bg);
void draw_clock(int x0, int x1, int force);

#endif
