# FROST — custom firmware for the SNOWSKY ECHO MINI (8 GB)

FROST is a fork of [echo-mini-newfw](https://github.com/berettavexee/echo-mini-newfw) 0.95 by
berettavexee: a bare-metal firmware written from scratch for the Rockchip RKNanoD inside the
player. FROST keeps all of newfw (its decoders, gapless playback, ReplayGain, resume, USB disk,
installer) and adds what is listed below.

> **Beta, tested on one player.** Everything below was also built and checked in the
> project's emulator (screens, keys, both storages, the audio that reaches the DAC), and the
> new decoders were also tested on a PC. Keep a stock image on the player and know the recovery
> procedure before installing (see "Installing").

## The hardware (8 GB model)

| Part | What it is |
|---|---|
| SoC | Rockchip RKNanoD: two Cortex-M3 cores. Core A runs the UI and storage, up to 200 MHz. Core B ("HiFi") does the decoding. |
| RAM | On-chip SRAM only, a few hundred KiB |
| Storage | 8 GB eMMC (7456 MB usable) plus a microSD slot (FAT32 or exFAT) |
| Screen | 320 × 170 IPS, ST7789-type controller, 8-bit bus |
| DAC / amp | Two Cirrus CS43131 in dual mono |
| Outputs | 3.5 mm single-ended and 4.4 mm balanced |
| Keys | Power, VOL+, VOL-, PLAY, BACK, MENU (a resistor ladder on an ADC) |
| Clock | Real-time clock on I2C |
| Bluetooth | A separate Bluetooth 5.3 module (SBC) with its own built-in software. The player switches it on (GPIO2_A7) and talks to it over UART1 at 115200 baud |

## What FROST adds

### Fast navigation
- **Hold-to-scroll speeds up.** Holding VOL+ or VOL- moves one row at a time, then 4 rows after
  1.5 s, a page after 3 s, and 1/40 of the folder after 5 s. Held scrolling stops at the ends;
  a single press still wraps around.
- **Quick jump** (VOL+ then VOL-): a large letter appears. VOL+ and VOL- step through the first
  letters in the folder (folders, then files), and PLAY jumps there; with no key for 1.5 s it
  jumps too. In a very large folder it steps through 0 %, 10 % … 90 % of the folder instead.
- **Home** (BACK held): goes to the root of the storage, or from there to Internal / SD card.
- Page up and page down are available as actions you can map to any key.

### Folders and unlimited files
- Folders with up to 1,000 entries are sorted: folders first, then natural order, ignoring
  case.
- **Bigger folders have no limit.** They are read through a window of 1,000 entries that moves
  with you. They are shown in the order they were copied to the card, not sorted, and the
  count at the top is exact. The stock firmware and newfw stop at 1,000 entries.
- Play queue: up to 524,287 tracks per folder (newfw stopped at about 550). "Play all under"
  (PLAY held on a folder) now goes 14 levels deep instead of 7, across up to 4,000 folders
  that contain tracks.

### Formats
| Format | Extension | Notes |
|---|---|---|
| FLAC, WAV, AIFF, ALAC, MP3, AAC (M4A), Ogg Vorbis, Opus, Musepack | many | from newfw, up to 192 kHz |
| **DSD** (new) | .dsf, .dff | DSD64, DSD128 and DSD256, mono or stereo, converted to 88.2 kHz / 24-bit PCM. The two-stage FIR rejects aliasing by more than 90 dB, with +6 dB gain (the SACD reference level). Compressed DST is not supported. |
| **Monkey's Audio** (new) | .ape | File versions 3.97–3.99 at every level, 8, 16 or 24 bits. Output is bit-exact on the PC test. Seeking lands at the start of an APE frame, which can be up to about 7 s early (up to about 27 s at Insane). |

| **WMA** (new, 1.1x) | .wma | WMA 1 and WMA 2 (the common "Windows Media Audio" of old rips), any bitrate, mono or stereo. Tags are read: title, artist, album, album artist, track and disc. Decoded with Rockbox's fixed-point libwma: 42.7 dB SNR against ffmpeg's floating-point decoder on the test file. Seeking goes to the ASF packet at the same fraction of the file. |

**Not supported:** WMA Pro, WMA Lossless, WMA Voice, DRM-protected WMA (these show up in
the browser and say why they can't play), DST-compressed DSD, and multichannel files. Formats a dedicated audio
player doesn't use, such as video files and lossy 5.1, are not included either.

### Screen and power
- **Portrait** (Main menu → Screen, 1.2j): landscape, portrait, or portrait the other way round
  (pick the one that puts the buttons where you like them). The screen turns at once and stays
  so after a restart. In portrait the browser shows 18 rows, the main menu too, and the play
  screen is a tape deck: on top the cassette in the deck's door (its label: A for the internal
  memory or B for the card, and the album or the book's chapter; between its turning reels the
  place in the queue; on its notch the format, "FLAC 24/96"), under it the deck's display (title,
  artist, the date and time and the 3.5 / 4.4 jack, elapsed time, volume and length, the tape's
  progress, BT, EQ and ReplayGain), the level meters, the transport keys (the one of the state
  is down: play, pause or stop) and the next track. The status strip keeps the state, the play
  mode, the sleep timer and the battery. Every theme works upright (Elvis: gold piping and a row
  of stones; Elvis '68: stitching and a row of bulbs). The format is split: on the notch the codec
  and the rate ("MP3 44.1", "DSD64→88.2"), a lossy file's bitrate on the display's last line.
  Upright, the VOL key pointing up moves up through lists and turns the volume up (seeking:
  forward), the one pointing down the other way, whichever way round the player is held (the
  custom button map follows); in landscape the keys do what they say. Not drawn upright yet (shown in
  landscape while open): the equalizer, Bluetooth, buttons, date and time, audiobooks, About,
  the USB disk, the installer and the charging screen.
- **Only Power switches the screen on.** With the screen off, the other keys keep working
  (volume, play / pause, next, previous, seek...) and the screen stays off: the player can be
  used blind, and a press doesn't light the screen up. The charging screen is the exception:
  there, only Power wakes it.
- **Brightness** (Main menu → Brightness): 10 levels, from the stock firmware's backlight PWM at
  10 kHz. PLAY makes it brighter (after 10 it wraps to 1); PLAY held makes it dimmer. It is
  kept with the settings.
- **Power off:** hold Power for 2 s. A "Power off" screen shows while the state is saved, then
  the picture folds into a line and a dot like an old television, and the player goes off:
  about 3 s in all. With the USB cable in, the charging screen
  appears instead.
- **Lists:** VOL- moves up and VOL+ moves down, in the browser and in every menu. Swap
  `vol_up` and `vol_down` in Buttons (browser) to reverse it; the menus follow the browser.
- **Format line:**
  - The sample rate shows as written: 44.1, 22.05, 11.025 kHz.
  - Lossless files show their bit depth.
  - Lossy files (MP3, AAC, Vorbis, Opus, Musepack) show their average bitrate in kbps; the
    "16 bit" newfw showed was only the decoder's output.
  - DSD shows its own rate and what it is converted to ("DSD64 2.8 MHz → 88.2 kHz").

### Fun UI
- **26 colour themes**: Classic, Snow (light), Neon, Cassette, Matrix, Sakura, Elvis (the white Aloha '73 eagle suit: pearl shell, gold piping, red, blue and gold stones), Sega (90s blue, white and black), Terminator (red and black, a touch of chrome), Virtual Boy (red on black only), Turtles (sewer green with the four bandana colours), Dark Mode (terminal greys), Miku (teal and pink), EVA Shinji (Unit-01 purple and green), EVA Asuka (Unit-02 red and orange), EVA Rei (Unit-00 blue and white, red eyes), Groot (bark and leaves), Rocket (orange jumpsuit, gunmetal), Star-Lord (red leather, orange Walkman), Gamora (green, magenta tips), Drax (blue-grey, red marks), Green Hill (sky, grass, checkered earth, gold rings), Optimus Prime (red body, blue and chrome), Soundwave (G1 navy, silver, gold deck, red visor), Elvis '68 (the Comeback Special: black leather, stitching, red marquee bulbs) and Chrome '84 (an 80s chrome logo: night navy, chrome stripes, the cassette's window a starry sky over a magenta laser grid). Change them
  in Main menu → Theme; the change shows at once. The choice is kept when you power off.
- **The play screen is a cassette.** The whole screen is drawn as a tape, with screws in the
  corners and the colours of the theme you picked.
  - **The label** carries the status line: play state, song number (e.g. 6/12), play mode, date
    and time, the jack in use, and the battery icon and percentage.
  - **Anti-aliased drawing:** every edge is smoothed. The tape packs are shaded and banded,
    the white hubs have six teeth that turn smoothly in 10° steps, the glass has a
    reflection, the shell is lit from above, and the screws and bottom holes are rounded.
  - **The window:** two reels turn while music plays. The tape winds from the left reel onto the
    right one with its area kept, so the left reel empties down to its bare hub by the end of
    the song while the right one fills. The tape leaves each reel on its outer side (the left
    reel's left, the right reel's right), goes down to the guides in the window's lower
    corners, and runs along the bottom between them. Their tape packs shrink on the left and
    grow on the right as the track goes on. Between the reels you see the title, artist, album
    (long lines scroll) and the time.
  - **Under the window:** the progress bar, the format and the volume.
  - **The bottom of the shell** shows the level meters and the next track.
- **Level meters**: two LED-style bars (L/R) with a peak hold, taken from the audio the DAC is
  playing at that moment.
- **Status line**: play/pause/stop icon, song number (e.g. 6/12), play-mode icon, date and time
  (once the clock is set), the output jack in use (3.5 / 4.4), a coloured battery icon and the
  battery percentage.
- An "up next" line, a coloured dot for each file showing its format, an accent bar on the
  selected row, and an animated boot splash in the theme (the snowflake grows, a shine passes
  over the title).

### Resume where you stopped
- **What is kept at power off:** the track and the exact place in it, the whole play queue
  (one folder, or everything under a folder), volume, play mode, theme and settings. This
  applies however the player goes off: Power held, auto-off, or a flat battery.
- **What happens at power on:** the same queue is rebuilt from its own folder, even if you were
  browsing somewhere else, and the play screen opens. Music starts 2 s before where it stopped
  (5 s for an audiobook). If it was paused, PLAY continues from the exact point.
- **Sudden power loss:** while playing, the place is also saved every 15 s, so at most a few
  seconds are lost if the battery is pulled.
- **Where it's kept:** in a spare area at the end of the firmware's own space on the internal
  memory, after the 2 MB image (on the 8 GB model that space is 27 MB per copy). No file is
  needed, and the state survives firmware updates.
  - If a player ever lacks that room, `NEWFWLOG.TXT` in the root is used instead (included in
    the package), and the boot screen says when neither is available.
  - An older state kept in `NEWFWLOG.TXT` is read once and carried over.

### USB disk: the microSD card too
- Main menu → **USB disk**: with a microSD card in, the computer sees two drives, the internal
  memory and the card ("ECHO MINI SD"). Read only or read/write, as the entry says. The card
  must be in before the entry is chosen; taken out meanwhile, its drive says "no medium".
  Eject both on the computer (or press BACK) to leave.

### Audiobooks
- **What counts as a book:** any folder whose name, or the name of a folder above it, contains
  "audiobook", "book", "podcast", "ספרי שמע", "ספר שמע", "ספרים" or "פודקאסט". Any .m4b file
  is also a book. Simplest: put your books in a folder called **Audiobooks**, one folder per
  book.
- **Bookmark per book:** up to 31 books each remember their chapter and the place in it.
  - Opening the book folder puts the cursor on that chapter.
  - Playing it, or PLAY held on the folder, continues 5 s before the bookmark.
  - Main menu → **Audiobooks** lists them, most recent first, with chapter and time. PLAY
    continues one; BACK held forgets it.
- **Speed:** Main menu → **Book speed**: 1x, 1.25x, 1.5x, 1.75x or 2x (PLAY steps through them).
  Voices keep their pitch (time stretching, no chipmunk). It applies to books only, up to
  48 kHz, is heard within a second, and the badge says it ("BOOK 1.5x"). Times and bookmarks stay
  in the book's own time.
- **Chapters:** the files of the book. Inside an .m4b, its own chapters with their titles from
  the "chpl" chapter list or, since 1.2n, the QuickTime chapter track (shown as "ch 2/12 ·
  Title"); up to 80 chapters per file.
- **HE-AAC** (1.2o): .m4b and .m4a books in HE-AAC (SBR) and HE-AAC v2 (SBR + parametric
  stereo), the usual low-bitrate audiobook formats, play at their full rate and stereo, when the
  file's set-up says HE-AAC (Apple, fdkaac, ffmpeg with libfdk_aac and most tools do). The
  decoder works about 1.5x (HE-AAC) to 2.5x (v2) harder than for AAC-LC, still well within core
  B.
- **The play screen of a book** has a BOOK badge and the chapter line, plays in order (no
  shuffle or repeat), and has its own keys (Main menu → Buttons → audiobook, or `[audiobook]`
  in KEYMAP.TXT):

  | Key | Audiobook |
  |---|---|
  | PLAY | play / pause (5 s back after a pause over a minute) |
  | PLAY held | forward 30 s; kept held: on and on, faster (30 s, 1 min, 2 min, then 5 min steps) until let go |
  | BACK | start of the chapter, or the one before |
  | BACK held | back 30 s; kept held: the same, backwards |
  | VOL+ then VOL- | next chapter |
  | VOL+ / VOL- | volume |

- **Sleep timer** (Main menu → Sleep timer): 15, 30, 45, 60 or 90 min, or **end of chapter**.
  The music pauses (end of chapter: stopped at the start of the next one) and the screen goes
  off. A moon and the minutes left show in the status line.
- **Not supported:** Audible files (.aa/.aax), which are DRM-protected.

### Play modes
**Shuffle all music** (1.2b, main menu, third line): every track of the microSD card (or of the
internal storage when there is no card) in one queue, all its folders, played in shuffle from a
random track. The status line shows "mix".

BACK held on the play screen cycles through the modes. The status line shows each one's sign
and a word:

| Mode | What it does |
|---|---|
| in order | the queue once, then stop |
| ⟳ all | the queue again and again |
| ① one | the same track |
| ⇄ mix | every track once in a random order, then another order |
| ⇉ folders | at the end of the folder, on to the next folder that has tracks, without a gap |

How "folders" picks the next folder:
- the current folder's subfolders come first, then the next folder beside it, then up a level;
- after the last folder of the storage it starts from the top again;
- folders without tracks are skipped;
- PLAY held on the last track jumps to the next folder at once;
- the bottom line shows "⇉ the next folder" when it is about to move on.

### Tags and order
- **Tags read:** title, artist, album, track and disc number, and ReplayGain.
  - MP3: ID3v2.2–2.4, falling back to ID3v1.
  - FLAC, Ogg and Opus: Vorbis comments.
  - M4A: iTunes tags.
  - MPC and APE: APEv2.
  - DSF: its ID3 tag.
- **Hebrew in old tags** (automatic). Many Israeli MP3s store Hebrew in Windows-1255 while the
  tag says Latin-1, which shows as "ùéø". An 8-bit text is read as Hebrew when it holds at least
  three Hebrew-range letters, or two with no Latin letters. Accented Latin titles such as "Café
  crème" stay as they are. Hebrew vowel points (niqqud) are dropped. (The "Tag text" menu entry
  was removed in 1.2b; the automatic choice stays.)
- **Sort files** (Main menu → Sort files: by name / by track number). With "by track number",
  the files of a folder of up to 250 files are ordered by disc, then track, from their tags.
  - Files without a track number come after, by name; folders stay first, by name.
  - The play queue follows the same order.
  - Bigger folders keep the name order: reading every tag takes time, and the queue reads
    its folder again while music plays.
- **FAT Sorter:** for folders of up to 1,000 entries, FROST sorts by itself, so FAT Sorter
  changes nothing there. For bigger folders, which are shown in the order on the card, run
  FAT Sorter with natural order and ignore case (`fatsort -n -c`) so the order matches.

### Hebrew and right-to-left text
- Hebrew letters were added to the font (all 22 letters and the 5 final forms, plus geresh,
  gershayim and maqaf).
- Lines with Hebrew are put in visual order before they are drawn. Hebrew runs are reversed,
  numbers and Latin keep their order, and brackets are mirrored. This applies to file names,
  folder names and tags.

### 3.5 mm / 4.4 mm
- Both jacks are driven by the same two CS43131 DACs, which are wired in dual mono, so there is
  nothing to switch. FROST shows which jack is in use in the status line.
- **Unplugging the headphones pauses the music.**
- The 4.4 mm output keeps newfw's DAC settings, which are the same as the stock firmware's.
  newfw lists checking the balanced output by ear on a real player as still to do.

### Equalizer (1.2c)
**Main menu → Equalizer.** Ten bands, 31 Hz to 16 kHz, each from −12 to +12 dB, with presets:
Flat, Rock, Pop, Jazz, Classical, Bass boost, Vocal, Treble, and **Custom** (your own curve).

- VOL keys move between the lines and the bands. PLAY switches the EQ on or off, steps through
  the presets, or picks up a band; then the VOL keys raise or lower it by 1 dB, and PLAY or
  BACK puts it down. Moving a band makes the curve "Custom", starting from the preset you were
  on. The status line shows **EQ** while it is on.
- The sound changes while the music plays, after about half a second (what is already queued
  for the DACs).
- The filtering runs on the second processor, in 24-bit precision, with a preamp of minus the
  largest boost so it never clips. On the test tone the measured change matched the computed
  response to 0.01 dB.
- **Off (or Flat), nothing touches the samples:** the playback stays bit-perfect.

### Volume (1.2e)
- The volume goes from 0 dB down to **-90 dB**, in 1 dB steps; one more step down **mutes**
  ("Mute" on the play screen), and one step up comes back to -90 dB. (Before: down to -127 dB,
  inaudible well before the end.) 0 dB shows without a minus sign.
- **Bluetooth headphones start at -40 dB** when they connect (1.2d started them at 0 dB: the
  module takes the DACs' full line level). Bluetooth keeps a volume of its own, remembered until
  the player is switched off; the wired volume is the one saved.

### Bluetooth (working since 1.2d)
- **1.2g:** the remembered headphones connect by themselves when they are switched on after the
  player: asked for every 6 s while connecting, and again 5 s after a try gives up, for 10
  rounds (about 8 minutes; every third round restarts the module first). Not while the
  Bluetooth screen is open. The module is also held off from the first moment of boot, and its
  UART's registers are no longer touched while the UART's clock is off: the first switch-on
  after boot did that, which can hang the chip's bus (a suspect of the freezes).
- **1.2f:** headphones that connect while a track plays got no sound (connecting first, then
  PLAY, worked). The player now pauses for 2 s when they connect during the music and plays on,
  the same order. Freezes when the module was switched on (at boot or from the menu): the UART's
  interrupt is guarded (its cause cleared; after 2000 empty calls in a row it is switched off
  and the module is polled, logged as "bt: UART interrupt storm"), and the module is powered
  before its interrupt is enabled, in EchoPod's order. Not yet confirmed as the cause.
**Confirmed on the player (2026-11-01): music plays through Bluetooth headphones** with the
sound route at its default (1 of 4, as stock). 1.2c had left Bluetooth out of the build: pairing
worked but no sound reached the headphones. 1.2d
builds it again with what the EchoPod firmware (github.com/BasilSkyWalk/echopod, GPL v3; its
`docs/hardware.md`) found on 2026-10-29, when its Bluetooth started playing. FROST's code was
written anew from those notes; none of EchoPod's code is copied.
- **The stock firmware's start-up settings**, applied when a device connects: clocks 0x11,
  0x14, 0x17 and 0x81 off, I2S0 and SPI0/1 held in reset, GRF INTER_CON0 bit 0 cleared, the
  GPIO0_13 and GPIO2_8 pulls as stock and GPIO2_9 low. EchoPod was silent without them and played
  with them; which of them matters is not yet known. FROST's own audio uses I2S1 and other clocks.
- **Short commands are 5 bytes** ('C', the letter, two characters and a 0), as stock's
  (FROST sent 4).
- **The play state:** `CY0 00` at once on connecting; then a change is announced with `C86`
  (play) or `C87` (pause), and `CY0 1E` / `CY0 00` follows 100 ms later. FROST had the two
  notices the other way round, and sent them only to one module variant.
- The routing stays as stock: GPIO2_0 high (the DACs' output muted) and GPIO2_14 low while
  connected.
- To make room, the play queue keeps file names to 36 characters (40 before); files are opened
  by their place on the disk, not by name.

What was learned before, up to 1.2b, follows.

### Bluetooth notes (test versions up to 1.2b)
**Main menu → Bluetooth.**

1. Set **Bluetooth: on**.
2. Put your headphones in pairing mode.
3. Choose **Search for headphones**. Up to six devices show up within a few seconds.
4. Choose your headphones with PLAY.

Once connected:

- The status line shows **BT**.
- The music goes to the headphones and the wired output is muted.
- The headphones' play, pause, next and previous buttons work.
- FROST remembers the device and reconnects to it each time the player starts with Bluetooth
  on. **Forget …** drops it.
- If the connection is lost, the music stops at its place. Press PLAY to carry on through the
  wired output.

How it works, all read from the stock firmware V4.0:

- The module gets short commands over a serial link: search, connect, status, play/stop.
- It takes the same digital audio signal (I2S) that feeds the DACs.
- The headphone amplifier is switched off while a device is connected, as the stock firmware
  does.

**1.2a:** the stock firmware has a separate "BT Volume" and sets it in the DACs. That only
makes sense if the module takes the DACs' analog output, not the digital stream. So while
connected FROST now:

- drives the DACs at 0 dB (VOL+/VOL- change that Bluetooth level; the wired volume comes back
  when the headphones disconnect, and is the one saved);
- uses the stock firmware's output setting (HP_OUT_CTL_1 = 31 instead of 10).

The headphones' buttons arrive as CPOK, CCOK, CAOK and CBOK and now work.

**1.1z, from your device log:** the stock firmware always sends the music to the module as
32-bit samples. FROST sent 16-bit files (MP3, WMA, CD FLAC) as 16-bit, which the DACs take
but, it seems, the module does not. With Bluetooth on, every track now goes out in 32-bit
frames (sample << 16, bit-exact), and a track playing when the headphones connect starts again
at the same place in that format. Pairing follows the module's own sequence: CH (pair), then
CL (link), and a "linking" status no longer counts as a lost connection. The module is
switched off during USB disk, system and install sessions.

**Sound route test (1.1w).** While connected, the Bluetooth screen has a third line,
**Sound route test: 1 of 4**. PLAY on it steps through four settings of the two output pins
the stock firmware switches when Bluetooth connects. 1 is what the stock firmware does. With
music playing, try each one for a few seconds and note which one gives sound in the
headphones.

The bottom line of the Bluetooth screen shows the last thing the module said. If something
does not work, a photo of that screen, plus the `bt:` lines in NEWFWLOG.TXT, says why.

**Not yet confirmed on a real player:**

- that sound reaches the headphones at every sample rate (the module may want 44.1/48 kHz);
- the volume behaviour;
- the exact meaning of a few replies.

### SD card
microSD with FAT32 or exFAT, cards of any size, mounted on first use, with insertion and
removal detected (from newfw). Everything above works on the card too: big folders, Hebrew
and all formats.

## Button mapping

Each screen (browser and play screen) has nine slots: PLAY, PLAY held, BACK, BACK held, MENU,
MENU held, VOL+, VOL- and "VOL+ then VOL-". Any action can go in any slot.

**On the player:** Main menu → Buttons.
- VOL+ and VOL- choose a slot.
- PLAY gives it the next action (PLAY held gives the previous one).
- MENU switches between the browser and the play screen.
- BACK held restores the defaults.
- BACK saves and leaves.

**With a file:** put `KEYMAP.TXT` in the root of the internal memory (see `KEYMAP.example.txt`).
When this file is present it replaces the map at every boot. Delete it to go back to the map
edited on the player.

If no slot opens the main menu, MENU held always does, so you cannot lock yourself out. The
menus and the seek mode keep their fixed keys.

| Action words for KEYMAP.TXT |
|---|
| `up` `down` `page_up` `page_down` `open` `play_all` `parent` `home` `jump` |
| `play_pause` `next` `prev` `vol_up` `vol_down` `seek` `forward` `rewind` `mode` `shuffle` |
| `switch` `menu` `theme` `screen_off` `none` |

Slot words: `play` `play_hold` `back` `back_hold` `menu` `menu_hold` `vol_up` `vol_down` `chord`.

### Default keys
| Key | Browser | Play screen |
|---|---|---|
| PLAY | open folder / play file | play / pause |
| PLAY held | play everything under the folder | next track |
| BACK | folder up | previous track (or restart) |
| BACK held | home | play mode |
| MENU | to the play screen | to the browser |
| MENU held | main menu | main menu |
| VOL- / VOL+ | up / down (faster when held) | volume |
| VOL+ then VOL- | quick jump | seek mode |

## Installing

1. **Back up first.** Copy the stock firmware image (for example `HIFIEC39.IMG` from FiiO /
   SNOWSKY) to your PC.
2. **From the stock firmware:** copy `HIFIEC70.IMG` alone to the root of the internal memory,
   eject the player, and restart it. The stock updater installs it, the same way newfw is
   installed.
   **From FROST 1.2i on:** copy `HIFIEC70.IMG` to the root and restart the player: it checks
   the file, installs it after a 3-second countdown (BACK: not now), deletes it and restarts.
   Already installed: the file is only deleted. Not a valid image, or the battery under 3.6 V
   without the cable: a message, and the file stays.
   **From newfw, an older FROST, or any other name:** copy the image, for example
   `FROST10B.IMG`, then go to Main menu → Install a firmware.
3. Keep a stock image on the player under a name that neither firmware installs on its own,
   such as `STOCK39.IMG`. Going back to stock is then an install from the menu.
4. **Recovery** if the player doesn't start: hold VOL- while you plug in the USB cable on the
   switched-off player. This enters the loader's USB mode, and `rkdeveloptool` can write the
   stock image (see `fw/README.md` and the SNOWSKY recovery kit).

## Building

    cd fw && make            # arm-none-eabi-gcc, Python 3 (numpy and scipy only to regenerate
                             # the DSD filters: tools/mkdsdfir.py)
    make check               # warnings as errors, memory limits, host tests, lint

## Licences

- newfw's own code has no licence of its own stated in its repository; all rights stay with its
  author. FROST's changes are offered to him and are meant for personal use. **Ask the newfw
  author before redistributing images built from this tree.**
- libdemac (`third_party/libdemac`, from Rockbox) is GPL v2 or later. An image that includes
  the APE decoder is therefore under the GPL as a whole.
- libwma and the parts of Rockbox's codec library it uses (`third_party/libwma`) are GPL v2 or
  later. FROST changed four things to fit core B's RAM: the noise table is const, the
  quantized coefficients and init_vlc's code list share the IMDCT scratch buffer, and the VLC
  builder's size check follows from that.
- The other third-party parts keep their licences (see README.newfw.md).
- The Hebrew glyphs and the DSD converter were written for FROST.
