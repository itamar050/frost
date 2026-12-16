/* User interface (step 6, ETUDE §25): folder browser, now playing, main menu, play queue.
 * Modelled on the behaviour of RECHO's interface (no code of it): folders first, then files,
 * natural order ignoring case; VOL+/VOL- move (held: repeat), PLAY opens or plays, BACK goes up,
 * MENU switches between the browser and now playing, MENU held opens the main menu. Playback
 * runs in the background: the main loop services the player between two key polls. */
#include "ui_priv.h"
#include "bt.h"

/* ---- the loop ---- */
enum { SCR_BROWSER, SCR_PLAYING };

#ifndef PARK_MS
#define PARK_MS     60000u                      /* a pause this long: the track is parked */
#endif
#ifndef AUTO_OFF_MS
#define AUTO_OFF_MS 600000u                     /* nothing played, no key: power off */
#endif

/* Power saving while nothing plays (ETUDE §30): parked after PARK_MS of pause; with the screen
 * off, the clocks on the crystal; AUTO_OFF_MS without a key, off (not with USB power) */
static void power_service(uint32_t key_ms)
{
    uint32_t idle = millis() - key_ms;
    if (q_playing && audio_paused && idle > PARK_MS) {
        parked_ms = player_heard.time_ms;
        play_stop(STOP_NOW);
        hifi_sleep();
        parked = 1;
        log_printf("ui: parked at %u ms after %u s of pause", parked_ms, idle / 1000);
        resume_save();
    }
    static int off_tried;                       /* still powered after an attempt: wait again */
    static uint32_t t_off;
    int quiet = !q_playing && sys_screen_is_off();
    if (quiet && !vbus() && idle > AUTO_OFF_MS && (!off_tried || millis() - t_off > AUTO_OFF_MS)) {
        sys_power_off("no key for 10 min");
        off_tried = 1;
        t_off = millis();
    }
    if (quiet && !clock_is_low && cpu_hz > 24000000 && !vbus()) {     /* not in the fallback */
        log_printf("ui: clocks on the crystal (screen off, nothing playing)");
        log_flush();
        clock_low(1);
    } else if (clock_is_low && (!quiet || vbus())) {
        clock_low(0);
        log_printf("ui: clocks back on the PLL, %u MHz", cpu_hz / 1000000);
    }
}

/* Low battery (ETUDE §43), without USB power: the mean of the last 10 readings (one a second).
 * Under BAT_WARN_MV: a warning (banner; with music, three beeps, then one every 5 min), again
 * only once above BAT_REARM_MV. Under BAT_OFF_MV for BAT_OFF_MS: two low beeps, a pause, the
 * resume state saved, power off. Called from the loop only, never inside a write. */
#define BAT_WARN_MV   3425u           /* about 45 min left (ETUDE §65) */
#define BAT_REARM_MV  3500u
#define BAT_OFF_MV    3300u
#ifndef BAT_OFF_MS                              /* shorter in the emulator tests */
#define BAT_OFF_MS    30000u
#endif
#ifndef BAT_REMIND_MS
#define BAT_REMIND_MS 300000u
#endif
enum { BAT_OK, BAT_WARN, BAT_REDRAW };

static void battery_off(uint32_t mv)
{
    log_printf("battery: empty (%u mV for %u s)", mv, BAT_OFF_MS / 1000);
    if (q_playing && !audio_paused && audio.on) {
        audio_beep(BEEP_OFF);                   /* heard once the ring has played up to it */
        for (uint32_t t0 = millis(); millis() - t0 < 1800;) {
            sys_idle();
            ui_background();
            cpu_wait();
        }
        audio_pause(1);
    }
    sys_screen_set(1);
    lcd_fill(0, 0, LCD_W, LCD_H, BG);
    lcd_text_clip_x(8, 50, "Battery empty", LCD_W, WARN, BG, 2);
    mdelay(2000);
    sys_power_off("battery empty");             /* the resume state: paused where it was */
}                                               /* (returns when the USB cable powers us) */

static int battery_service(void)
{
    static uint32_t mv[10], t_read, t_remind, under_ms;
    static int n, warned, beep_due;
    if (millis() - t_read < 1000)
        return BAT_OK;
    t_read = millis();
    if (vbus()) {                               /* charging: the reading means nothing */
        n = warned = beep_due = 0;
        under_ms = 0;
        return BAT_OK;
    }
    for (int i = 9; i > 0; i--)
        mv[i] = mv[i - 1];
    mv[0] = battery_mv();
    if (n < 10 && ++n < 10)
        return BAT_OK;
    uint32_t sum = 0;
    for (int i = 0; i < 10; i++)
        sum += mv[i];
    uint32_t avg = sum / 10;
    int playing = q_playing && !audio_paused && audio.on;
    int r = BAT_OK;
    if (!warned && avg < BAT_WARN_MV) {
        warned = beep_due = 1;
        log_printf("battery: low (%u mV)", avg);
        r = BAT_WARN;
    } else if (warned && avg > BAT_REARM_MV)
        warned = beep_due = 0;
    if (warned && playing && (beep_due || millis() - t_remind > BAT_REMIND_MS)) {
        audio_beep(beep_due ? BEEP_WARN : BEEP_REMIND);
        beep_due = 0;
        t_remind = millis();
    }
    if (avg >= BAT_OFF_MV)
        under_ms = 0;
    else if (!under_ms)
        under_ms = millis() ? millis() : 1;
    else if (millis() - under_ms > BAT_OFF_MS) {
        battery_off(avg);
        under_ms = 0;
        r = BAT_REDRAW;
    }
    return r;
}

/* Drawing times (ETUDE §39): per screen, frames redrawn in full (a new track, a new page) and
 * partial ones (the periodic refresh, keys); logged every minute when something was drawn */
static void draw_stats(int browser, int whole, uint32_t us)
{
    static struct draw_stat { uint32_t n, sum, max; } st[2][2];
    static uint32_t t0;
    struct draw_stat *e = &st[browser][whole];
    e->n++;
    e->sum += us;
    if (us > e->max)
        e->max = us;
    if (millis() - t0 < 60000)
        return;
    t0 = millis();
    for (int b = 0; b < 2; b++) {
        if (!st[b][0].n && !st[b][1].n)
            continue;
        log_printf("ui: draw %s: %u partial, mean %u us, max %u us; %u full, mean %u us, max %u us",
                   b ? "browser" : "play screen", st[b][0].n,
                   st[b][0].n ? st[b][0].sum / st[b][0].n : 0, st[b][0].max, st[b][1].n,
                   st[b][1].n ? st[b][1].sum / st[b][1].n : 0, st[b][1].max);
    }
    __builtin_memset(st, 0, sizeof st);
}

/* ---- FROST: the sleep timer: off, 15, 30, 45, 60, 90 min, the end of the chapter; then the
 * music pauses (and the player powers off 10 min later, as after any pause) ---- */
int sleep_set;
static uint32_t sleep_at, sleep_mark;

static uint32_t chapter_mark(void)
{
    int c = q_book ? chapter_at(tg.ch, now_ms()) : -1;
    return (uint32_t)q_cur << 8 | (uint32_t)(c + 1);
}

void sleep_cycle(void)
{
    static const int steps[] = { 0, 15, 30, 45, 60, 90, SLEEP_CHAPTER };
    unsigned i = 0;
    while (i < sizeof steps / sizeof *steps && steps[i] != sleep_set)
        i++;
    sleep_set = steps[(i + 1) % (sizeof steps / sizeof *steps)];
    sleep_at = sleep_set > 0 ? millis() + (uint32_t)sleep_set * 60000u : 0;
    sleep_mark = chapter_mark();
    log_printf("ui: sleep timer %d", sleep_set);
}

uint32_t sleep_left_min(void)
{
    if (sleep_set <= 0 || !sleep_at)
        return 0;
    int32_t d = (int32_t)(sleep_at - millis());
    return d <= 0 ? 0 : ((uint32_t)d + 59999) / 60000;
}

static int sleep_service(void)
{
    if (!sleep_set || !q_playing || audio_paused)
        return 0;
    int due = sleep_set > 0 ? (int32_t)(millis() - sleep_at) >= 0 : chapter_mark() != sleep_mark;
    if (!due)
        return 0;
    log_printf("ui: sleep timer: paused");
    if (sleep_set == SLEEP_CHAPTER) {           /* the new chapter: stopped at its start */
        int c = q_book ? chapter_at(tg.ch, now_ms()) : -1;
        uint32_t at = c >= 0 ? tg.ch->ms[c] : 0;
        play_stop(STOP_NOW);
        parked = 1;
        parked_ms = at;
    } else
        audio_pause(1);
    sleep_set = 0;
    sleep_at = 0;
    resume_save();
    sys_screen_set(0);
    return 1;
}

/* FROST 1.2: "Shuffle all music": the whole card (else the internal storage) as one tree queue,
 * in shuffle mode, from a random track */
static int shuffle_all(void)
{
    int v = sd_open() == 0 ? FAT_VOL_SD : FAT_VOL_INT;
    struct fat_dir d;
    fat_root(v, &d);
    if (q_playing)
        play_stop(STOP_NOW);
    parked = 0;
    rnd ^= ticks();
    q_from_tree(&d, v == FAT_VOL_SD ? "SD card" : "Internal");
    book_set(0);
    if (!q_n)
        return 0;
    play_mode = MODE_SHUFFLE;
    play_index(q_shuffle_first());
    resume_save();
    return 1;
}

/* MENU held: the main menu, then what was chosen in it */
static void menu_screen(int m, int *scr);

/* FROST 1.2j: the screen as held; the pages of the browser's levels keep their selection */
int ui_orient;

void ui_set_orient(int rot)
{
    if (rot < 0 || rot >= LCD_ROTATIONS)
        rot = LCD_LANDSCAPE;
    ui_orient = rot;
    lcd_rotate(rot);
    for (int i = 0; i <= depth && i < DEPTH_MAX; i++)
        if (path[i].sel < path[i].top || path[i].sel >= path[i].top + ROWS)
            path[i].top = path[i].sel >= ROWS / 2 ? path[i].sel - ROWS / 2 : 0;
    b_dirty = 1;
}

static void menu_open(int *scr)
{
    int m = main_menu();
    if (m >= 0 && m != M_FILES && m != M_PLAYING && m != M_SHUFFLE_ALL && lcd_rot)
        lcd_rotate(LCD_LANDSCAPE);              /* 1.2j: not drawn for portrait yet */
    menu_screen(m, scr);
    if (lcd_rot != ui_orient)
        lcd_rotate(ui_orient);                  /* (the caller draws everything again) */
}

static void menu_screen(int m, int *scr)
{
    if (m == M_FILES)
        *scr = SCR_BROWSER;
    else if (m == M_CLOCK)
        clock_screen();
    else if (m == M_BUTTONS)
        buttons_screen();
    else if (m == M_BOOKS) {
        if (books_screen())
            *scr = SCR_PLAYING;
    }
#ifdef FROST_BT
    else if (m == M_BT)
        bt_screen();
#endif
    else if (m == M_ABOUT)
        about_screen();
    else if (m == M_PLAYING)
        *scr = SCR_PLAYING;
    else if (m == M_EQ)
        eq_screen();
    else if (m == M_SHUFFLE_ALL) {             /* FROST 1.2: every track of the volume, mixed */
        if (shuffle_all())
            *scr = SCR_PLAYING;
    }
    else if (m >= M_USB_RW && m <= M_LOADER) {
        play_stop(STOP_NOW);                    /* the rest needs the audio and core B */
        bt_shutdown();                          /* 1.1z: and no Bluetooth module meanwhile */
        if (m == M_USB_RW)
            sys_usb(1);
        else if (m == M_INSTALL)
            sys_install();
        else if (m == M_SYSTEM)
            sys_screen();
        else if (m == M_LOADER)
            sys_loader_usb();
        sd_forget();                            /* the card unwatched meanwhile: maybe changed */
#ifdef FROST_BT
        if (bt_on)
            bt_enable(1);                       /* 1.1z: back after the USB/system session */
#endif
        log_printf("ui: card to be set up again (after the %s)", m == M_SYSTEM ? "debug info" :
                   m == M_INSTALL ? "installer" : "USB session");
        if (m == M_USB_RW || m == M_INSTALL) {
            path_root(FAT_VOL_INT);             /* the volume may have changed */
            dir_load(&path[1].dir);
            q_clear();
        }
    }
}

void ui_main(void)
{
    int scr = SCR_BROWSER, full = 1, quick = 0, drawn_cur = -2, drawn_playing = -1, was_off = 0;
    uint32_t drawn_gen = 0;
    int lvl_key = play_level;                   /* the volume before a VOL key: undone by a chord */
    uint32_t t_draw = 0, t_key = ticks(), t_save = millis(), key_ms = millis();
    uint32_t banner_ms = 0;                     /* a banner is shown (low battery, cannot play) */
    splash_boot();                              /* FROST: while the state is read */
    if (!state_saved_anywhere())
        mdelay(2500);                           /* the warning on it read */
    jack_out = key_plug(SRC_JACK44) ? 2 : key_plug(SRC_JACK35) ? 1 : 0;
    depth = 0;
    fat_root(VOL_TOP, &path[0].dir);
    copy_name(path[0].name, "Storage", sizeof path[0].name);
    path[0].sel = path[0].top = 0;
    resume_load();
    if (!depth && !dir_n) {                     /* nothing saved: the internal volume */
        path_root(FAT_VOL_INT);
        dir_load(&path[1].dir);
    }
    if (q_playing || parked)                    /* FROST: resumed: the play screen */
        scr = SCR_PLAYING;
    for (;;) {
        sys_idle();
        ui_background();
        audio_power_service();
        power_service(key_ms);
        int bat = battery_service();
        if (bat == BAT_REDRAW)
            full = b_dirty = 1;
        if (bat == BAT_WARN) {                  /* the banner, 3 s, screen on */
            banner_ms = millis() ? millis() : 1;
            sys_screen_set(1);
            t_key = ticks();
            lcd_fill(0, 0, LCD_W, LCD_H, BG);
            lcd_text_clip_x(8, 50, "Low battery", LCD_W, WARN, BG, 2);
            lcd_text(8, 100, "plug the USB cable", DIM, BG);
        }
        if (fail_due) {                         /* nothing could be played: why, 3 s, then the */
            fail_due = 0;                       /* browser */
            banner_ms = millis() ? millis() : 1;
            sys_screen_set(1);
            t_key = ticks();
            lcd_fill(0, 0, LCD_W, LCD_H, BG);
            const char *what, *hint;
            fail_text(fail_code, fail_why, &what, &hint);
            lcd_text_clip_x(8, 20, "Cannot play", LCD_W, WARN, BG, 2);
            lcd_text_clip(8, 62, fail_name, LCD_W - 8, FG, BG);
            lcd_text_clip(8, 92, what, LCD_W - 8, FG, BG);
            lcd_text_clip(8, 118, hint, LCD_W - 8, DIM, BG);
            scr = SCR_BROWSER;
        }
        if (banner_ms && millis() - banner_ms > 3000) {
            banner_ms = 0;
            full = b_dirty = 1;
        }
        if (sleep_service())
            full = 1;
#ifdef FROST_BT                                 /* (1.2c: Bluetooth hidden, not built) */
        if (bt_dropped() && q_playing) {        /* FROST: Bluetooth lost: stopped where it was */
            uint32_t at = now_ms();             /* (PLAY goes on, the DACs set up again) */
            play_stop(STOP_NOW);
            parked = 1;
            parked_ms = at;
            resume_save();
            full = 1;
        }
        if (bt_save_due) {
            bt_save_due = 0;
            resume_save();
        }
        static int bt_was;                      /* 1.1z: connected while a 16-bit track */
        if (bt_linked() && !bt_was && q_playing && audio.on && audio.bits16) {  /* plays: the */
            uint32_t at = now_ms();             /* track again from there, in 32-bit frames */
            int was_paused = audio_paused;
            play_stop(STOP_NOW);
            player_seek_hint(at);
            play_index(q_cur);
            if (was_paused)
                audio_pause(1);
            log_printf("ui: Bluetooth: the track again at %u ms in 32-bit frames", at);
            full = 1;
        }
        static int bt_hold;                     /* 1.2f: connected during the music: paused */
        static uint32_t bt_hold_t;              /* 2 s, then on (as headphones connected */
        if (bt_linked() && !bt_was && q_playing && !audio_paused)   /* first, then PLAY) */
            bt_hold = 1;
        if (bt_hold == 1 && audio.on && !audio_paused) {
            audio_pause(1);
            bt_hold = 2;
            bt_hold_t = millis();
            log_printf("ui: Bluetooth: paused 2 s for the headphones");
        } else if (bt_hold == 2 && millis() - bt_hold_t > 2000) {
            bt_hold = 0;
            if (bt_linked() && audio.on && audio_paused)
                audio_pause(0);
            full = 1;
        }
        if (bt_linked() != bt_was) {            /* 1.2a: a volume of its own while connected: */
            static int other = 80;              /* the module takes the DACs' line level: */
            int t = play_level;                 /* 1.2e: -40 dB to start with, not 0 dB */
            play_level = other;
            other = t;
            wired_level = bt_linked() ? other : -1;     /* (saved instead of the BT one) */
            volume(0);
        }
        bt_was = bt_linked();
        int btk = bt_take_key();                /* FROST: the headphones' buttons */
        if ((btk == BTK_PLAY && (!q_playing || audio_paused)) ||
            (btk == BTK_PAUSE && q_playing && !audio_paused))
            btk = A_PLAYPAUSE;
        else
            btk = btk == BTK_NEXT ? A_NEXT : btk == BTK_PREV ? A_PREV : A_NONE;
        if (btk) {
            play_action(btk, 0);
            full = 1;
        }
#endif
        int sw = sd_watch();
        if (sw)
            full = 1;
        if (sw == 2)
            scr = SCR_BROWSER;
        if (q_playing && !audio_paused && millis() - t_save > 15000) {     /* FROST: 15 s */
            t_save = millis();                  /* the position, for a resume after a cut */
            resume_save();
        }
        if (sys_screen_is_off())
            was_off = 1;
        else if (was_off) {                     /* on again (a key, or Power): a fresh delay */
            was_off = 0;
            full = b_dirty = 1;
            t_key = ticks();
        }
        if (!key_held())
            lvl_key = play_level;
        struct key_ev e;
        int ev = key_poll(&e), k = e.key;
        if (ev == EV_PLUG || ev == EV_UNPLUG) {
            /* FROST: the jack in use shown; headphones pulled out: the music paused */
            if (k == SRC_JACK35 || k == SRC_JACK44) {
                int was = jack_out;
                jack_out = key_plug(SRC_JACK44) ? 2 : key_plug(SRC_JACK35) ? 1 : 0;
                log_printf("ui: output %s", jack_out == 2 ? "4.4 mm balanced" :
                           jack_out == 1 ? "3.5 mm" : "none");
                if (ev == EV_UNPLUG && was && !jack_out && q_playing && !audio_paused) {
                    audio_pause(1);
                    resume_save();
                    log_printf("ui: headphones out: paused");
                }
                full = 1;
            }
            ev = EV_NONE;
        }
        if ((int32_t)(key_last_us - t_key) > 0)
            t_key = key_last_us;                /* FROST: keys of the menus count (no black */
                                                /* screen on the way back from them) */
        if (ev != EV_NONE) {
            /* FROST: only Power switches the screen on; with it off, the keys still work
             * (volume, pause, next...) and the screen stays off */
            t_key = ticks();
            key_ms = millis();
            if (sys_screen_is_off() && clock_is_low)
                clock_low(0);                   /* the PLL back before acting (core B, audio) */
        } else if (!sys_screen_is_off() && ticks() - t_key > SCREEN_TIMEOUT_US)
            sys_screen_set(0);
        if (sk_on && sk_hold) {                 /* 1.2n: forward / back with the key held */
            if (!key_held()) {
                seek_end(1);                    /* let go: there */
                full = 1;
            } else if (millis() - sk_key_ms >= 300) {
                seek_move(sk_hold, 1);
                quick = 1;
            }
        }
        if (sk_on && (millis() - sk_key_ms > SEEK_IDLE_MS || sk_cur != q_cur ||
                      (!q_playing && !parked))) {
            seek_end(1);                        /* no key for a while: go there (or the track */
            full = 1;                           /* changed meanwhile: nothing) */
        }
        int r = 0;
        if (ev != EV_NONE && sk_on && scr == SCR_PLAYING && ev != EV_CHORD &&
            !(k == KEY_MENU && ev == EV_LONG))
            r = seek_key(&e);                   /* the seek mode keeps its own keys */
        else if (ev != EV_NONE) {
            /* FROST: the event to an action of the map (keymap.h) */
            int rep, a = keymap_action(scr == SCR_BROWSER ? KM_BROWSER : q_book ? KM_BOOK : KM_PLAYING,
                                       &e, &rep);
            if (sk_on && a != A_SEEK)
                seek_end(0);
            if (a == A_MENU) {
                menu_open(&scr);
                r = UI_FULL;
                b_dirty = 1;
            } else if (a == A_SWITCH) {
                scr = scr == SCR_BROWSER ? SCR_PLAYING : SCR_BROWSER;
                r = UI_FULL;
                b_dirty = 1;
            } else if (a == A_SEEK) {
                if (ev == EV_CHORD) {           /* the steps of a VOL key held before it undone */
                    play_level = lvl_key;
                    volume(0);
                }
                if (!sk_on && (q_playing || parked)) {
                    scr = SCR_PLAYING;
                    seek_begin();
                }
                r = UI_FULL;
            } else if (a == A_THEME) {
                theme_set((theme_index + 1) % THEME_COUNT);
                resume_save();
                r = UI_FULL;
                b_dirty = 1;
            } else if (a == A_SCREEN_OFF) {
                sys_screen_set(0);
            } else if (a != A_NONE)
                r = scr == SCR_BROWSER ? browser_action(a, rep) : play_action(a, rep);
        }
        if (r & UI_FULL)
            full = 1;
        if (r & UI_QUICK)
            quick = 1;
        if (r & UI_TO_PLAYING)
            scr = SCR_PLAYING;
        if (q_cur != drawn_cur || q_playing != drawn_playing || heard_gen != drawn_gen) {
            drawn_cur = q_cur;                  /* another track (the queue moved on) */
            drawn_playing = q_playing;
            drawn_gen = heard_gen;
            full = b_dirty = 1;
        }
        /* Drawing: at most one frame every 33 ms (30/s, key repeat included), the periodic
         * refresh 4/s (play screen) or 2/s, nothing while the screen is off */
        if (!sys_screen_is_off() && !banner_ms) {
            uint32_t since = ticks() - t_draw;
            if (((full || quick) && since >= 33000) || since > (scr == SCR_PLAYING ? 250000u : 500000u)) {
                t_draw = ticks();
                int whole = scr == SCR_BROWSER ? b_dirty : full;
                if (scr == SCR_BROWSER) {
                    draw_browser();             /* b_dirty set where the page changes */
                } else
                    draw_playing(full);
                draw_stats(scr == SCR_BROWSER, whole, ticks() - t_draw);
                full = quick = 0;
            } else if (scr == SCR_PLAYING) {
                marquee_tick();
                if (!sk_on)
                    vu_tick();
            }
        }
        cpu_wait();                             /* until the next 1 ms tick */
    }
}
