/*
 * MSX1 and MSX2 emulator with SDL 3.
 *
 * The Pi's side (window, sound, keyboard, setup screen, web page, console,
 * settings, the data folder) is the shared runtime in ../sdlemu, the
 * machine esp32msx's; this file plugs the MSX into it, as esp32msx's
 * main/main.c does on the boards (and mostly is that file): memory,
 * ROMs, settings, keyboard map, joystick, the drives (two floppy
 * drives, the hard disk, the cartridge), status.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "emu/log.h"
#include "emu/emu.h"
#include "msx.h"
#include "rom_store.h"
#include "settings.h"

static const char *TAG = "main";

/* The MSX2's memory mapper: up to 4 MB, as on the Tab5 */
static const char *const ram_names[] = { "128 KB", "256 KB", "512 KB", "1 MB", "2 MB", "4 MB", "" };
static const uint16_t ram_sizes[] = { 128, 256, 512, 1024, 2048, 4096 };
#define RAM_SIZES   (sizeof(ram_sizes) / sizeof(ram_sizes[0]))
static const char *const ram_names_msx1[] = { "64 KB", "" };

static const char *const model_names[] = { "MSX1", "MSX2", "" };
static const char *const video_names[] = { "50 Hz", "60 Hz", "" };
static const char *const floppy_names[] = { "Off", "On", "" };

static msx_config_t s_cfg;
static uint8_t *s_bios[2], *s_sub, *s_disk, *s_nextor;
static bool s_started;
static char s_rom_text[128];
static uint32_t s_ram_kb;           /* reserved at power-on */

static void *psram_alloc(uint32_t bytes)
{
    return malloc(bytes);
}

/* ---- Memory ----
 *
 * The MSX2's mapper as chosen (an MSX1 uses 64 KB of it), 128 KB of VRAM,
 * the ROMs, the picture. Disk images and cartridges come later. Another
 * size chosen: start() allocates it (the boards restart into it).
 */
static void reserve_memory(void)
{
    settings_load();
    uint32_t kb = settings.ram_kb;
    s_cfg.ram = malloc(kb * 1024);
    s_ram_kb = s_cfg.ram ? kb : 0;
    s_cfg.vram = malloc(128 * 1024);
    s_cfg.frame = calloc(MSX_SCREEN_WIDTH * MSX_SCREEN_HEIGHT, 2);
    s_bios[0] = psram_alloc(rom_store_size(ROM_MSX1));
    s_bios[1] = psram_alloc(rom_store_size(ROM_MSX2));
    s_sub = psram_alloc(rom_store_size(ROM_MSX2_SUB));
    s_disk = psram_alloc(rom_store_size(ROM_DISK));
    s_nextor = psram_alloc(rom_store_size(ROM_NEXTOR));
    s_cfg.alloc = psram_alloc;
    s_cfg.release = free;
}

static void storage(bool sd_card)
{
    emu_set_drive_info(sd_card ? "Disk images, hard disks and cartridges in the data folder"
                               : "No data folder: no disks or cartridges");
}

/* ---- Starting ---- */

static bool start(void)
{
    if (s_cfg.ram == NULL || s_cfg.vram == NULL || s_cfg.frame == NULL || !s_bios[0] || !s_bios[1]) {
        emu_set_message("Not enough memory: see the log.");
        return false;
    }
    bool msx2 = settings.model == MSX_MODEL_MSX2;
    if (msx2 && settings.ram_kb != s_ram_kb) {
        /* Another size chosen: the Pi has it now (the boards restart into it) */
        free(s_cfg.ram);
        s_cfg.ram = malloc((size_t)settings.ram_kb * 1024);
        s_ram_kb = s_cfg.ram ? settings.ram_kb : 0;
        if (s_cfg.ram == NULL) {
            emu_set_message("Not enough memory: see the log.");
            return false;
        }
    }
    static char message[1400];
    if (msx2) {
        if (!rom_store_load(ROM_MSX2, s_bios[1]) || !rom_store_load(ROM_MSX2_SUB, s_sub)) {
            snprintf(message, sizeof(message), "No MSX2 ROMs: copy msx2.rom and msx2ext.rom into %s.",
                     emu_rom_dir());
            emu_set_message(message);
            return false;
        }
    } else if (!rom_store_load(ROM_MSX1, s_bios[0])) {
        snprintf(message, sizeof(message), "No MSX1 ROM: copy msx.rom into %s.", emu_rom_dir());
        emu_set_message(message);
        return false;
    }
    bool disk = settings.floppy && s_disk && rom_store_load(ROM_DISK, s_disk);
    bool nextor = s_nextor && rom_store_load(ROM_NEXTOR, s_nextor);
    s_cfg.model = settings.model;
    s_cfg.ram_kb = msx2 ? settings.ram_kb : 64;
    s_cfg.hz50 = settings.video == 0;
    s_cfg.v9958 = msx2 && settings.v9958 != 0;
    s_cfg.bios = msx2 ? s_bios[1] : s_bios[0];
    s_cfg.sub_rom = msx2 ? s_sub : NULL;
    s_cfg.disk_rom = disk ? s_disk : NULL;
    s_cfg.nextor = nextor ? s_nextor : NULL;
    snprintf(s_rom_text, sizeof(s_rom_text), "%s%s%s%s", msx2 ? "msx2.rom, msx2ext.rom" : "msx.rom",
             disk ? ", disk.rom" : settings.floppy ? " (no disk.rom: no floppies)" : "",
             nextor ? ", nextor.rom" : msx_hd_path() ? " (no nextor.rom: no hard disk)" : "", "");
    msx_cart_mapper(0, settings.mapper);    /* slot 1's: the setup screen's Mapper */
    msx_cart_mapper(1, 0);                  /* slot 2's: guessed */
    if (!msx_init(&s_cfg)) {
        emu_set_message("The MSX could not be set up: see the log.");
        return false;
    }
    s_started = true;
    EMU_LOGI(TAG, "%s, %u KB, %s, %s", model_names[settings.model], (unsigned)s_cfg.ram_kb,
             video_names[settings.video], s_rom_text);
    return true;
}

static void screen_mode(emu_screen_t *mode)
{
    mode->width = MSX_SCREEN_WIDTH;
    mode->height = MSX_SCREEN_HEIGHT;
    mode->hz = msx_screen_hz();
}

static void render_line(int y, uint16_t *dst)
{
    memcpy(dst, msx_line(y), MSX_SCREEN_WIDTH * sizeof(uint16_t));
}

/* ---- Keyboard and joystick ----
 *
 * By position: the international MSX keyboard has the US layout's
 * characters where a PC has them. Ctrl, Shift as themselves, left Alt
 * GRAPH, right Alt CODE, Caps Lock CAPS, the ISO key (or Menu) the dead
 * key; F1-F5 as themselves and F6-F10 as SHIFT with them (as on the MSX),
 * Home CLS/HOME, Insert INS, Delete DEL, End or Pause STOP, Page Up
 * SELECT. The numeric keypad is the joystick (8 4 6 2 and the diagonals,
 * 0 or 5 trigger A, . trigger B) in port 1 (F11 switches to 2); F12 makes
 * the cursor keys the joystick too (Alt: A, AltGr: B). Gamepads (the
 * runtime's): pad 0 is that joystick too, pad 1 the other port's (A
 * trigger A, B trigger B).
 */
enum { J_UP = 1, J_DOWN = 2, J_LEFT = 4, J_RIGHT = 8, J_A = 16, J_B = 32 };

static uint8_t s_joy_pad, s_joy_arrows, s_joy_gamepads[EMU_PADS];
static bool s_arrows_joystick;
static int8_t s_fkey_shift[256];    /* F6-F10 held: SHIFT was added */

/* The keypad's port (settings.joystick) or the other: the keypad, the
 * cursor keys and every gamepad but pad 1 in the first, pad 1 in the other
 */
static uint8_t joystick_bits(bool keypad_port)
{
    uint8_t b = keypad_port ? s_joy_pad | s_joy_arrows : 0;
    for (int i = 0; i < EMU_PADS; i++) {
        b |= (i == 1) != keypad_port ? s_joy_gamepads[i] : 0;
    }
    return b;
}

static void joystick_update(void)
{
    msx_joystick(settings.joystick, joystick_bits(true));
    msx_joystick(3 - settings.joystick, joystick_bits(false));
}

static void gamepad(int pad, const emu_pad_t *p)
{
    s_joy_gamepads[pad] = (uint8_t)((p->buttons & EMU_PAD_UP ? J_UP : 0) | (p->buttons & EMU_PAD_DOWN ? J_DOWN : 0) |
                                    (p->buttons & EMU_PAD_LEFT ? J_LEFT : 0) |
                                    (p->buttons & EMU_PAD_RIGHT ? J_RIGHT : 0) |
                                    (p->buttons & EMU_PAD_FIRE ? J_A : 0) | (p->buttons & EMU_PAD_FIRE2 ? J_B : 0));
    joystick_update();
}

static bool keypad_joystick(uint8_t usage, bool pressed)
{
    static const uint8_t bits[] = {
        J_DOWN | J_LEFT, J_DOWN, J_DOWN | J_RIGHT, J_LEFT, J_A, J_RIGHT,
        J_UP | J_LEFT, J_UP, J_UP | J_RIGHT, J_A, J_B,          /* 1-9, 0, . */
    };
    if (usage < 0x59 || usage > 0x63) {
        return false;
    }
    uint8_t b = bits[usage - 0x59];
    s_joy_pad = pressed ? s_joy_pad | b : s_joy_pad & ~b;
    joystick_update();
    return true;
}

/* The MSX key at a PC key's place, -1 if none */
static int key_for(uint8_t usage)
{
    static const char us[0x39] = {
        [0x04] = 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r',
        's', 't', 'u', 'v', 'w', 'x', 'y', 'z', '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',
        [0x2D] = '-', '=', '[', ']', '\\', '\\', ';', '\'', '`', ',', '.', '/',
    };
    switch (usage) {
    case 0x28: case 0x58: return MSX_KEY_RETURN;
    case 0x29: return MSX_KEY_ESC;
    case 0x2A: return MSX_KEY_BS;
    case 0x2B: return MSX_KEY_TAB;
    case 0x2C: return MSX_KEY_SPACE;
    case 0x39: return MSX_KEY_CAPS;
    case 0x3A: case 0x3F: return MSX_KEY_F1;
    case 0x3B: case 0x40: return MSX_KEY_F2;
    case 0x3C: case 0x41: return MSX_KEY_F3;
    case 0x3D: case 0x42: return MSX_KEY_F4;
    case 0x3E: case 0x43: return MSX_KEY_F5;
    case 0x4A: return MSX_KEY_HOME;
    case 0x49: return MSX_KEY_INS;
    case 0x4C: return MSX_KEY_DEL;
    case 0x4D: case 0x48: return MSX_KEY_STOP;
    case 0x4B: return MSX_KEY_SELECT;
    case 0x4F: return MSX_KEY_RIGHT;
    case 0x50: return MSX_KEY_LEFT;
    case 0x51: return MSX_KEY_DOWN;
    case 0x52: return MSX_KEY_UP;
#ifdef __APPLE__
    case 0x64: usage = 0x35; break;             /* Apple ISO ` / ~ */
    case 0x65: return 2 * 8 + 5;                /* the dead key */
#else
    case 0x64: case 0x65: return 2 * 8 + 5;         /* the dead key */
#endif
    case 0xE0: case 0xE4: return MSX_KEY_CTRL;
    case 0xE1: case 0xE5: return MSX_KEY_SHIFT;
    case 0xE2: return MSX_KEY_GRAPH;
    case 0xE6: return MSX_KEY_CODE;
    default: break;
    }
    if (usage < sizeof(us) && us[usage]) {
        bool shift;
        return msx_ascii_key(us[usage], &shift);
    }
    return -1;
}

static void hid_key(uint8_t usage, bool pressed)
{
    if (keypad_joystick(usage, pressed)) {
        return;
    }
    if (s_arrows_joystick) {
        static const uint8_t dir[4] = { J_RIGHT, J_LEFT, J_DOWN, J_UP };
        uint8_t b = usage >= 0x4F && usage <= 0x52 ? dir[usage - 0x4F] : usage == 0xE2 ? J_A : usage == 0xE6 ? J_B : 0;
        if (b) {
            s_joy_arrows = pressed ? s_joy_arrows | b : s_joy_arrows & ~b;
            joystick_update();
            return;
        }
    }
    if (pressed && usage == 0x44) {             /* F11: joystick port */
        msx_joystick(settings.joystick, 0);
        settings.joystick = 3 - settings.joystick;
        settings_save();
        joystick_update();
        EMU_LOGI(TAG, "joystick in port %d", settings.joystick);
        return;
    }
    if (pressed && usage == 0x45) {             /* F12: cursor keys <-> joystick */
        s_arrows_joystick = !s_arrows_joystick;
        s_joy_arrows = 0;
        joystick_update();
        return;
    }
    int key = key_for(usage);
    if (key < 0) {
        return;
    }
    if (usage >= 0x3F && usage <= 0x43) {       /* F6-F10: SHIFT F1-F5 */
        if (pressed) {
            msx_key(MSX_KEY_SHIFT, true);
            s_fkey_shift[usage] = 1;
        } else if (s_fkey_shift[usage]) {
            msx_key(MSX_KEY_SHIFT, false);
            s_fkey_shift[usage] = 0;
        }
    }
    msx_key(key, pressed);
}

/* ---- Setup screen ---- */

static int model_get(void)
{
    return settings.model;
}

static void model_set(int i)
{
    if (i >= 0 && i < MSX_MODEL_COUNT) {
        settings.model = i;
        settings_save();
    }
}

static int video_get(void)
{
    return settings.video;
}

static void video_set(int i)
{
    if (i == 0 || i == 1) {
        settings.video = i;
        settings_save();
    }
}

static int floppy_get(void)
{
    return settings.floppy;
}

static void floppy_set(int i)
{
    if (i == 0 || i == 1) {
        settings.floppy = i;
        settings_save();
    }
}

/* Memory: the MSX1's 64 KB as its one button, the MSX2's mapper sizes */
enum { CHOICE_MODEL, CHOICE_MEMORY };

static const char *const *choice_names(int i)
{
    if (i == CHOICE_MEMORY) {
        return settings.model == MSX_MODEL_MSX2 ? ram_names : ram_names_msx1;
    }
    return NULL;
}

static int ram_get(void)
{
    if (settings.model != MSX_MODEL_MSX2) {
        return 0;
    }
    for (unsigned i = 0; i < RAM_SIZES; i++) {
        if (ram_sizes[i] == settings.ram_kb) {
            return i;
        }
    }
    return 2;       /* (512 KB) */
}

static void ram_set(int i)
{
    if (settings.model == MSX_MODEL_MSX2 && i >= 0 && (unsigned)i < RAM_SIZES &&
        ram_sizes[i] != settings.ram_kb) {
        settings.ram_kb = ram_sizes[i];
        settings_save();
    }
}

/* Slot 1's cartridge mapper: guessed from the code, or one of the four
 * (msx_cart_mapper()); applied at the next start */
static const char *const mapper_names[] = { "Auto", "ASCII 8", "ASCII 16", "Konami", "SCC", NULL };

static int mapper_get(void)
{
    return settings.mapper;
}

static void mapper_set(int i)
{
    if (i >= 0 && i <= 4) {
        settings.mapper = i;
        settings_save();
    }
}

static const char *const vdp_names[] = { "V9938 (MSX2)", "V9958 (MSX2+)", "" };

static int vdp_get(void)
{
    return settings.v9958 ? 1 : 0;
}

static void vdp_set(int i)
{
    if (i == 0 || i == 1) {
        settings.v9958 = (uint8_t)i;
        settings_save();
    }
}

static const emu_choice_t choices[] = {
    { "Model", model_names, model_get, model_set, false },
    { "Memory", ram_names, ram_get, ram_set, false },
    { "Video", video_names, video_get, video_set, false },
    { "VDP", vdp_names, vdp_get, vdp_set, false },
    { "Floppy", floppy_names, floppy_get, floppy_set, false },
    { "Mapper", mapper_names, mapper_get, mapper_set, false },
};

/* ---- Drives: two floppies, the hard disk, the cartridge ----
 *
 * The floppies are A: and B: in BASIC and DOS; with a hard disk Nextor runs
 * first and its disk is A:, the floppies B: and C:. Hence "Floppy 1" and
 * "Floppy 2" here.
 */

enum { DRIVE_A, DRIVE_B, DRIVE_HD, DRIVE_CART, DRIVE_CART2, DRIVE_CAS, DRIVES };

#define FLOPPY_720K     737280
#define FLOPPY_360K     368640
#define HD_32M          (32u * 1024 * 1024)
#define HD_128M         (128u * 1024 * 1024)

static const char *const extensions[] = { ".dsk", ".hdd", ".img", ".rom", ".mx1", ".mx2", ".cas", NULL };
static const char *const cart_extensions[] = { ".rom", ".mx1", ".mx2", NULL };     /* in msx/roms */
static const char *const drive_names[] = { "Floppy 1", "Floppy 2", "Hard disk", "Cartridge", "Cartridge 2", "Cassette" };
static const disks_size_t sizes[] = {
    { FLOPPY_720K, "720 KB double-sided disk" },
    { FLOPPY_360K, "360 KB single-sided disk" },
    { HD_32M, "32 MB hard disk" },
    { HD_128M, "128 MB hard disk" },
};

static bool has_ext(const char *name, const char *ext)
{
    size_t n = strlen(name), e = strlen(ext);
    return n > e && strcasecmp(name + n - e, ext) == 0;
}

/* A cartridge in msx/roms, not one of the machine's ROMs there */
static bool is_cart(const char *name)
{
    const char *base = strrchr(name, '/');
    return (has_ext(name, ".rom") || has_ext(name, ".mx1") || has_ext(name, ".mx2")) &&
           !rom_store_is_rom(base ? base + 1 : name);
}

static bool accepts(int drive, const char *name)
{
    switch (drive) {
    case DRIVE_HD: return has_ext(name, ".hdd") || has_ext(name, ".img");
    case DRIVE_CART: case DRIVE_CART2: return is_cart(name);
    case DRIVE_CAS: return has_ext(name, ".cas");
    default: return has_ext(name, ".dsk");
    }
}

static bool takes_blank(int drive)
{
    return drive < DRIVE_CART;
}

static uint32_t default_size(int drive)
{
    return drive == DRIVE_HD ? HD_32M : FLOPPY_720K;
}

static const char *extension_for(uint32_t bytes)
{
    return bytes >= HD_32M ? ".hdd" : ".dsk";
}

static bool create(const char *path, uint32_t bytes)
{
    return bytes >= HD_32M ? msx_hd_create(path, bytes) : msx_floppy_create(path, bytes);
}

/* The hard disk and the cartridge are part of the machine: it starts again */
static void restart_if_started(void)
{
    if (s_started) {
        msx_reset();
    }
}

/* ---- Free space, for the web page ----
 *
 * A disk's FAT is counted at insert (the emulation is paused then) and once
 * every_second() has put its writes into the file: on the emulation task,
 * before its next frame (the images are its own; the stats task's stack
 * is small for the reading).
 */
typedef struct {
    volatile bool known;
    volatile uint64_t free, size;
    uint32_t writes;                /* the drive's write count when counted */
} space_t;

static space_t s_space[DRIVE_HD + 1];
static volatile bool s_space_due;   /* flushed: count the drives written since */

static uint32_t drive_writes(int drive)
{
    msx_status_t s;
    msx_get_status(&s);
    return drive == DRIVE_HD ? s.hd_writes : s.floppy_writes[drive];
}

static void space_count(int drive)
{
    uint64_t f = 0, size = 0;
    bool known = drive == DRIVE_HD ? msx_hd_space(&f, &size) : msx_floppy_space(drive, &f, &size);
    s_space[drive].writes = drive_writes(drive);
    s_space[drive].known = false;
    s_space[drive].free = f;
    s_space[drive].size = size;
    s_space[drive].known = known;
}

/* The figures for the web page: the size, 0 if not known */
static uint64_t space_get(int drive, uint64_t *free_bytes)
{
    *free_bytes = s_space[drive].free;
    uint64_t size = s_space[drive].size;
    return s_space[drive].known ? size : 0;
}

static void run_frame(void)
{
    if (s_space_due) {
        s_space_due = false;
        for (int d = 0; d <= DRIVE_HD; d++) {
            if (drive_writes(d) != s_space[d].writes) {
                space_count(d);
            }
        }
    }
    msx_run_frame();
}

static bool insert(int drive, const char *path)
{
    if (!accepts(drive, path)) {
        return false;
    }
    switch (drive) {
    case DRIVE_HD:
        if (msx_cart_path(1)) {
            emu_set_message("Slot 2 holds Cartridge 2: eject it before the hard disk (its Sunrise IDE goes there).");
            return false;
        }
        if (!msx_hd_insert(path)) {
            return false;
        }
        space_count(DRIVE_HD);
        restart_if_started();
        return true;
    case DRIVE_CART:
    case DRIVE_CART2:
        if (drive == DRIVE_CART2 && msx_hd_path()) {
            emu_set_message("Slot 2 holds the hard disk's Sunrise IDE: eject the hard disk first.");
            return false;
        }
        if (!msx_cart_insert(drive - DRIVE_CART, path)) {
            emu_set_message("Not a cartridge image: 8 KB to 4 MB.");
            return false;
        }
        restart_if_started();
        return true;
    case DRIVE_CAS:
        return msx_cas_insert(path);
    default:
        if (!msx_floppy_insert(drive, path)) {
            return false;
        }
        space_count(drive);
        return true;
    }
}

static void eject(int drive)
{
    if (drive <= DRIVE_HD) {
        s_space[drive].known = false;
    }
    switch (drive) {
    case DRIVE_HD:
        msx_hd_eject();
        restart_if_started();
        break;
    case DRIVE_CART:
    case DRIVE_CART2:
        msx_cart_eject(drive - DRIVE_CART);
        restart_if_started();
        break;
    case DRIVE_CAS:
        msx_cas_eject();
        break;
    default:
        msx_floppy_eject(drive);
        break;
    }
}

static const char *path(int drive)
{
    switch (drive) {
    case DRIVE_HD: return msx_hd_path();
    case DRIVE_CART: case DRIVE_CART2: return msx_cart_path(drive - DRIVE_CART);
    case DRIVE_CAS: return msx_cas_path();
    default: return msx_floppy_path(drive);
    }
}

static bool write_protected(int drive)
{
    return drive >= DRIVE_CART || (drive < DRIVE_HD && msx_floppy_write_protected(drive));
}

static const disks_config_t disks = {
    .folder = "msx",
    .extensions = extensions,
    .cart_extensions = cart_extensions,
    .description = "Images (.DSK .HDD .ROM)",
    .title = "Drives and cartridges",
    .button = "Disks",
    .nvs_namespace = "msxdisks",
    .drives = DRIVES,
    .drive_names = drive_names,
    .new_prefix = "BLANK",
    .new_extension = ".dsk",
    .sizes = sizes,
    .size_count = sizeof(sizes) / sizeof(sizes[0]),
    .max_upload = 1024ull * 1024 * 1024,
    .insert = insert,
    .eject = eject,
    .path = path,
    .write_protected = write_protected,
    .create = create,
    .accepts = accepts,
    .takes_blank = takes_blank,
    .default_size = default_size,
    .extension_for = extension_for,
};

static void flush(void *arg)
{
    msx_floppy_flush();
    msx_hd_flush();
    s_space_due = true;
}

static void shutdown(void)
{
    msx_floppy_flush();
    msx_hd_flush();
    s_space_due = true;
}

static void every_second(void)
{
    static int count;
    msx_status_t s;
    msx_get_status(&s);
    static uint32_t writes;
    uint32_t w = s.floppy_writes[0] + s.floppy_writes[1] + s.hd_writes;
    /* Written to two seconds ago and not since: into the files */
    if (w != writes) {
        writes = w;
        count = 2;
    } else if (count > 0 && --count == 0) {
        emu_paused(flush, NULL);
    }
}

/* ---- Status ---- */

/* The web page's machine card: the state now, a short line a row. The
 * whole /api/status reply has 4 KB (esp32emu's STATUS_SIZE), these rows
 * at most ~1.8 KB of it: keep them short (an & goes out as &amp;).
 */

static size_t swatch(char *text, size_t size, uint32_t rgb)
{
    int n = snprintf(text, size, "<b style=\"background:#%06lx\">&nbsp;&nbsp;&nbsp;</b> ",
                     (unsigned long)(rgb & 0xFFFFFF));
    return n < 0 ? 0 : (size_t)n < size ? (size_t)n : size - 1;
}

/* What's in page p (0-3) now: the slots as msx.h lists them */
static void page_text(char *text, size_t size, const msx_status_t *s, int p)
{
    int primary = (s->slots >> (p * 2)) & 3;
    int secondary = (s->subslots[primary] >> (p * 2)) & 3;
    char slot[8], what[32];
    if (s->expanded & (1u << primary)) {
        snprintf(slot, sizeof(slot), "%d-%d", primary, secondary);
    } else {
        snprintf(slot, sizeof(slot), "%d", primary);
        secondary = 0;
    }
    if (s->empty & (1u << p)) {
        snprintf(what, sizeof(what), "nothing");
    } else if (primary == 0) {
        snprintf(what, sizeof(what), p == 0 ? "BIOS" : "BASIC");
    } else if (primary == 1) {
        if (s->cart_bank_kb == 16 && (p == 1 || p == 2)) {
            snprintf(what, sizeof(what), "cartridge bank %u", s->cart_banks[p - 1]);
        } else if (s->cart_bank_kb == 8 && (p == 1 || p == 2)) {
            snprintf(what, sizeof(what), "cartridge banks %u, %u", s->cart_banks[(p - 1) * 2],
                     s->cart_banks[(p - 1) * 2 + 1]);
        } else {
            snprintf(what, sizeof(what), "cartridge");
        }
    } else if (primary == 2) {
        snprintf(what, sizeof(what), "Nextor");
    } else if (secondary == 0) {
        if (s->segments > 4) {
            snprintf(what, sizeof(what), "RAM segment %u", s->mapper[p]);
        } else {
            snprintf(what, sizeof(what), "RAM");
        }
    } else {
        snprintf(what, sizeof(what), secondary == 1 ? "SUB-ROM" : "disk ROM");
    }
    snprintf(text, size, "%s (%s)", what, slot);
}

/* The AY's channels (its clock 1.79 MHz) and the SCC's as they sound now */
static void sound_text(char *text, size_t size)
{
    msx_sound_t snd;
    msx_get_sound(&snd);
    const uint8_t *r = snd.ay;
    const uint32_t clock = MSX_CLOCK_HZ / 2;
    size_t n = 0;
    bool envelope = false;
    for (int c = 0; c < 3 && n < size; c++) {
        bool tone = !(r[7] & (1 << c)), noise = !(r[7] & (8 << c));
        unsigned volume = r[8 + c] & 31;
        if (volume == 0) {
            continue;
        }
        unsigned period = r[c * 2] | ((r[c * 2 + 1] & 15) << 8);
        char what[40];
        if (tone) {
            snprintf(what, sizeof(what), "%lu Hz%s", (unsigned long)(clock / (16 * (period ? period : 1))),
                     noise ? " + noise" : "");
        } else {
            snprintf(what, sizeof(what), noise ? "noise" : "a fixed level");
        }
        char level[16];
        snprintf(level, sizeof(level), "volume %u", volume);
        n += snprintf(text + n, size - n, "%s%c %s, %s", n ? "; " : "AY: ", 'A' + c, what,
                      (volume & 16) ? "envelope" : level);
        envelope |= volume & 16;
    }
    if (n == 0) {
        n = snprintf(text, size, "AY silent");
    }
    if (envelope && n < size) {
        /* one sweep of the envelope: 256 x its period in AY cycles */
        unsigned period = r[11] | (r[12] << 8);
        uint64_t ms = (256ull * (period ? period : 1) * 1000 + clock / 2) / clock;
        n += snprintf(text + n, size - n, "; envelope shape %u, %lu ms", r[13] & 15, (unsigned long)ms);
    }
    if (!snd.scc) {
        return;
    }
    /* the SCC: a 32-step waveform each, the clock / (32 x (period + 1)); below 9 silent */
    bool any = false;
    for (int c = 0; c < 5 && n < size; c++) {
        if ((snd.scc_on & (1 << c)) && snd.scc_volume[c] && snd.scc_freq[c] >= 9) {
            n += snprintf(text + n, size - n, "%s%d %lu Hz", any ? ", " : "; SCC: ", c + 1,
                          (unsigned long)(MSX_CLOCK_HZ / (32ul * (snd.scc_freq[c] + 1))));
            any = true;
        }
    }
    if (!any && n < size) {
        snprintf(text + n, size - n, "; SCC silent");
    }
}

static void status(emu_json_t *j, int section)
{
    char text[300];
    msx_status_t s;
    msx_get_status(&s);
    if (section == EMU_STATUS_ROWS) {
        bool msx2 = s_cfg.model == MSX_MODEL_MSX2;
        msx_video_t v;
        msx_get_video(&v);
        int hz = v.lines == 313 ? 50 : 60;
        char memory[24];
        snprintf(memory, sizeof(memory), msx2 ? "a %u KB memory mapper" : "%u KB RAM", (unsigned)s_cfg.ram_kb);
        snprintf(text, sizeof(text), "%s: a Z80A at 3.58 MHz (IM %u, interrupts %s), %s, %s; %d Hz",
                 msx2 ? "MSX2" : "MSX1", s.im, s.ei ? "on" : "off", memory,
                 msx2 ? "a V9938, 128 KB VRAM" : hz == 50 ? "a TMS9929A" : "a TMS9918A", hz);
        emu_json_row(j, "System", text);
        emu_json_row(j, "ROM", s_rom_text);

        /* the four pages of 16 KB: the slot each is in, and what's there */
        size_t n = (size_t)snprintf(text, sizeof(text), "Pages 0-3: ");
        for (int p = 0; p < 4 && n < sizeof(text); p++) {
            n += snprintf(text + n, sizeof(text) - n, "%s", p ? ", " : "");
            page_text(text + n, sizeof(text) - n, &s, p);
            n += strlen(text + n);
        }
        emu_json_row(j, "Memory", text);

        /* the VDP: its mode (M1-M5) is the BASIC's SCREEN */
        static const struct {
            uint8_t mode, screen;
            const char *text;
        } screens[] = {
            { 0x01, 0, "Text 1: 40 × 24 characters, 2 colours" },
            { 0x09, 0, "Text 2: 80 × 24 characters, 2 colours" },
            { 0x00, 1, "Graphic 1: 32 × 24 characters, 16 colours" },
            { 0x04, 2, "Graphic 2: 256 × 192, 16 colours" },
            { 0x02, 3, "Multicolour: 64 × 48 blocks, 16 colours" },
            { 0x08, 4, "Graphic 3: 256 × 192, 16 colours" },
            { 0x0C, 5, "Graphic 4: 256 × %d, 16 of 512 colours" },
            { 0x10, 6, "Graphic 5: 512 × %d, 4 of 512 colours" },
            { 0x14, 7, "Graphic 6: 512 × %d, 16 of 512 colours" },
            { 0x1C, 8, "Graphic 7: 256 × %d, 256 colours" },
        };
        int k = -1;
        for (unsigned i = 0; i < sizeof(screens) / sizeof(screens[0]); i++) {
            k = screens[i].mode == v.mode ? (int)i : k;
        }
        bool text_mode = v.mode == 0x01 || v.mode == 0x09, bitmap = v.mode >= 0x0C;
        int lines = v.v9938 && (v.reg[9] & 0x80) ? 212 : 192;
        char what[80], where[40], border[32];
        if (k < 0) {
            snprintf(what, sizeof(what), "Mode %02X (not a SCREEN)", v.mode);
        } else {
            char mode[64];
            snprintf(mode, sizeof(mode), screens[k].text, lines);
            snprintf(what, sizeof(what), "SCREEN %u (%s)", screens[k].screen, mode);
        }
        if (bitmap) {
            snprintf(where, sizeof(where), "page %d", v.mode >= 0x14 ? (v.reg[2] >> 5) & 1 : (v.reg[2] >> 5) & 3);
        } else {
            unsigned table = (v.reg[2] & (v.mode == 0x09 ? 0x7C : v.v9938 ? 0x7F : 0x0F)) << 10;
            snprintf(where, sizeof(where), "names at &amp;H%04X", table);
        }
        if (text_mode) {
            snprintf(border, sizeof(border), "text %u on %u", v.reg[7] >> 4, v.reg[7] & 15);
        } else {
            snprintf(border, sizeof(border), "border %u", v.mode == 0x1C ? v.reg[7] : v.reg[7] & 15);
        }
        char sprites[40] = "";
        if (!text_mode) {
            snprintf(sprites, sizeof(sprites), "; sprites %s", v.v9938 && (v.reg[8] & 0x02) ? "off" :
                     (v.reg[1] & 2) ? ((v.reg[1] & 1) ? "16 × 16, magnified" : "16 × 16") :
                     (v.reg[1] & 1) ? "8 × 8, magnified" : "8 × 8");
        }
        char extra[64] = "";
        n = 0;
        if (!(v.reg[1] & 0x40)) {
            n += snprintf(extra + n, sizeof(extra) - n, "; display off");
        }
        if (v.v9938 && (v.reg[0] & 0x10) && n < sizeof(extra)) {
            n += snprintf(extra + n, sizeof(extra) - n, "; line interrupt at %u", v.reg[19]);
        }
        if (v.v9938 && (v.reg[9] & 0x08) && n < sizeof(extra)) {
            snprintf(extra + n, sizeof(extra) - n, "; interlaced");
        }
        snprintf(text, sizeof(text), "%s; %s; %s%s%s", what, where, border, sprites, extra);
        emu_json_row(j, "Screen", text);

        /* the 16 colours (SCREEN 8's 256 are fixed) */
        static char swatches[1000];
        if (v.mode == 0x1C) {
            snprintf(swatches, sizeof(swatches), "SCREEN 8: 256 fixed colours (green 3 bits, red 3, blue 2)");
        } else {
            n = (size_t)snprintf(swatches, sizeof(swatches), "%s0-15: ", v.v9938 ? "" : "Fixed, ");
            for (int i = 0; i < 16; i++) {
                n += swatch(swatches + n, sizeof(swatches) - n, v.palette[i]);
            }
        }
        emu_json_row(j, "Palette", swatches);

        sound_text(text, sizeof(text));
        emu_json_row(j, "Sound", text);
        snprintf(text, sizeof(text), "By position; left Alt GRAPH, right Alt CODE, F6-F10 SHIFT F1-F5, End STOP, "
                 "Page Up SELECT, the ISO key the dead key; CAPS lamp %s", (s.ppi_c & 0x40) ? "off" : "on");
        emu_json_row(j, "Keyboard", text);
        snprintf(text, sizeof(text), "Port %d: the keypad%s, gamepad 0; port %d: gamepad 1; F11 swaps; F12 %s",
                 settings.joystick, s_arrows_joystick ? ", cursor keys (0, 5, Alt A; ., AltGr B)" : " (0, 5 A; . B)",
                 3 - settings.joystick, s_arrows_joystick ? "off" : "the cursor keys too");
        emu_json_row(j, "Joystick", text);
        snprintf(text, sizeof(text), "%s; Sunrise IDE, Nextor: the hard disk A:",
                 s_cfg.disk_rom ? "WD2793, two drives: .DSK (360, 720 KB)" : "No floppy drives (Floppy Off)");
        emu_json_row(j, "Disks", text);
        return;
    }
    for (int d = 0; d < DRIVES; d++) {
        const char *name = disks_name(d);
        uint32_t reads = 0, writes = 0;
        bool light = false;
        const char *detail = NULL;
        if (d < DRIVE_HD) {
            reads = s.floppy_reads[d];
            writes = s.floppy_writes[d];
            light = s.floppy_busy[d];
            snprintf(text, sizeof(text), "track %d", s.floppy_track[d]);
            detail = name ? text : NULL;
        } else if (d == DRIVE_HD) {
            reads = s.hd_reads;
            writes = s.hd_writes;
            light = s.hd_busy;
        } else if ((d == DRIVE_CART || d == DRIVE_CART2) && name) {
            int n = d - DRIVE_CART;
            snprintf(text, sizeof(text), "%s (%s)", msx_cart_type(n) ? msx_cart_type(n) : "?",
                     msx_cart_chosen(n) ? "chosen" : "guessed");
            detail = text;
        }
        uint64_t free_bytes = 0, size = d <= DRIVE_HD ? space_get(d, &free_bytes) : 0;
        emu_json_drive_space(j, drive_names[d], name, write_protected(d), light, reads, writes, detail, free_bytes,
                             size);
    }
}

/* ---- Console ---- */

static void console_info(char *buf, size_t len)
{
    msx_status_t s;
    msx_get_status(&s);
    snprintf(buf, len, "frames %lu PC $%04X slots $%02X VDP mode $%02X", (unsigned long)s.frames, s.pc, s.slots,
             s.vdp_mode);
}

/*   k <n>              tap a key (row * 8 + column: 63 RETURN, 64 SPACE)
 *   K <n> <0|1>        key down (1) or up (0); 48 SHIFT, 49 CTRL, 60 STOP
 *   T <text>           type text (\n is RETURN)
 *   j <port> <bits>    joystick (1 up 2 down 4 left 8 right 16 A 32 B)
 *   R <model> [hz] [KB]  restart as 0 MSX1, 1 MSX2; 50 or 60 Hz; the MSX2's
 *                      mapper in KB (128 ... 4096)
 */
static bool console_command(const char *line)
{
    switch (line[0]) {
    case 'k': {
        int key = atoi(line + 1);
        msx_key(key, true);
        usleep((100) * 1000);
        msx_key(key, false);
        return true;
    }
    case 'K': {
        int key = 0, down = 0;
        if (sscanf(line + 1, "%d %d", &key, &down) == 2) {
            msx_key(key, down);
        }
        return true;
    }
    case 'T': {
        char text[256];
        const char *s = line + 1;
        while (*s == ' ') {
            s++;
        }
        size_t n = 0;
        for (; *s && n < sizeof(text) - 1; s++) {
            if (s[0] == '\\' && s[1] == 'n') {
                text[n++] = '\n';
                s++;
            } else {
                text[n++] = *s;
            }
        }
        text[n] = 0;
        msx_type(text);
        return true;
    }
    case 'j': {
        int port = 1;
        unsigned bits = 0;
        sscanf(line + 1, "%d %u", &port, &bits);
        msx_joystick(port, bits);
        return true;
    }
    case 'R': {
        int model = 0, hz = settings.video ? 60 : 50, kb = settings.ram_kb;
        int n = sscanf(line + 1, "%d %d %d", &model, &hz, &kb);
        bool size_ok = false;
        for (unsigned i = 0; i < RAM_SIZES; i++) {
            size_ok |= ram_sizes[i] == kb;
        }
        if (n >= 1 && model >= 0 && model < MSX_MODEL_COUNT && (hz == 50 || hz == 60) && size_ok) {
            settings.model = model;
            settings.video = hz == 60;
            settings.ram_kb = kb;
            settings_save();
            emu_restart();
        }
        return true;
    }
    default:
        return false;
    }
}

/* ---- The machine ---- */

static const emu_machine_t machine = {
    .name = "MSX",
    .short_name = "MSX",
    .view_width = 800,          /* 576 x 240: 800 x 600, a 4:3 picture; 960 x 720 on the Tab5 */
    .scale = EMU_SCALE_NEAREST,
    .reserve_memory = reserve_memory,
    .storage = storage,
    .start = start,
    .reset = msx_reset,
    .run_frame = run_frame,
    .screen_mode = screen_mode,
    .screen_signature = msx_screen_signature,
    .render_line = render_line,
    .audio_hz = MSX_AUDIO_HZ,
    .audio_enable = msx_audio_enable,
    .audio_render = msx_audio_render,
    .audio_pending = msx_audio_pending,
    .hid_key = hid_key,
    .gamepad = gamepad,
    .choices = choices,
    .choice_names = choice_names,
    .choice_count = sizeof(choices) / sizeof(choices[0]),
    .disks = &disks,
    .status = status,
    .console_info = console_info,
    .console_command = console_command,
    .typing = msx_typing,
    .every_second = every_second,
    .shutdown = shutdown,
};

int main(int argc, char **argv)
{
    return emu_main(&machine, argc, argv);
}
