#include "shared.h"
#include "snes_diag.h"
#include "snes_dualcore.h"
#include "uart_ctrl.h"

#include <esp_rom_crc.h>
#include <freertos/FreeRTOS.h>
#include <esp_heap_caps.h>

#include <snes9x.h>
#include <driver/uart.h>
#include <math.h>

#include "../components/snes9x/src/render_core1.h"

typedef struct
{
	char name[16];
	struct {
		uint16_t snes9x_mask;
		uint16_t local_mask;
		uint16_t mod_mask;
	} keys[16];
} keymap_t;

static const keymap_t KEYMAPS[] = {
	{"PS1 / Full", {
		{SNES_A_MASK, RG_KEY_A, 0},
		{SNES_B_MASK, RG_KEY_B, 0},
		{SNES_X_MASK, RG_KEY_X, 0},
		{SNES_Y_MASK, RG_KEY_Y, 0},
		{SNES_TL_MASK, RG_KEY_L, 0},
		{SNES_TR_MASK, RG_KEY_R, 0},
		{SNES_START_MASK, RG_KEY_START, 0},
		{SNES_SELECT_MASK, RG_KEY_SELECT, 0},
		{SNES_UP_MASK, RG_KEY_UP, 0},
		{SNES_DOWN_MASK, RG_KEY_DOWN, 0},
		{SNES_LEFT_MASK, RG_KEY_LEFT, 0},
		{SNES_RIGHT_MASK, RG_KEY_RIGHT, 0},
	}},
	{"Type B", {
		{SNES_A_MASK, RG_KEY_START, 0},
		{SNES_B_MASK, RG_KEY_A, 0},
		{SNES_X_MASK, RG_KEY_SELECT, 0},
		{SNES_Y_MASK, RG_KEY_B, 0},
		{SNES_TL_MASK, RG_KEY_B, RG_KEY_MENU},
		{SNES_TR_MASK, RG_KEY_A, RG_KEY_MENU},
		{SNES_START_MASK, RG_KEY_START, RG_KEY_MENU},
		{SNES_SELECT_MASK, RG_KEY_SELECT, RG_KEY_MENU},
		{SNES_UP_MASK, RG_KEY_UP, 0},
		{SNES_DOWN_MASK, RG_KEY_DOWN, 0},
		{SNES_LEFT_MASK, RG_KEY_LEFT, 0},
		{SNES_RIGHT_MASK, RG_KEY_RIGHT, 0},
	}},
};

static const size_t KEYMAPS_COUNT = (sizeof(KEYMAPS) / sizeof(keymap_t));

static const char *SNES_BUTTONS[] = {
	"None", "None", "None", "None", "R", "L", "X", "A", "Right", "Left", "Down", "Up", "Start", "Select", "Y", "B"
};

#define AUDIO_LOW_PASS_RANGE ((60 * 65536) / 100)

static rg_app_t *app;
static rg_surface_t *updates[2];
static rg_surface_t *currentUpdate;
static rg_audio_sample_t *audioBuffer;

static bool apu_enabled = true;
static bool lowpass_filter = false;

static int keymap_id = 0;
static keymap_t keymap;

static const char *SETTING_KEYMAP = "keymap";
static const char *SETTING_APU_EMULATION = "apu";
// --- MAIN

static void update_keymap(int id)
{
    keymap_id = id % KEYMAPS_COUNT;
    keymap = KEYMAPS[keymap_id];
}

static bool screenshot_handler(const char *filename, int width, int height)
{
    return rg_surface_save_image_file(currentUpdate, filename, width, height);
}

static bool save_state_handler(const char *filename)
{
    bool was_running = snes_dualcore_pause();
    bool ok = S9xSaveState(filename);
    if (was_running)
        snes_dualcore_resume();
    return ok;
}

static bool load_state_handler(const char *filename)
{
    bool was_running = snes_dualcore_pause();
    bool ok = S9xLoadState(filename);
    if (was_running)
        snes_dualcore_resume();
    return ok;
}

static bool reset_handler(bool hard)
{
    bool was_running = snes_dualcore_pause();
    S9xReset();
    if (was_running)
        snes_dualcore_resume();
    return true;
}

static void event_handler(int event, void *arg)
{
    if (event == RG_EVENT_REDRAW)
    {
        rg_display_submit(currentUpdate, 0);
    }
}

static rg_gui_event_t apu_toggle_cb(rg_gui_option_t *option, rg_gui_event_t event)
{
    if (event == RG_DIALOG_PREV || event == RG_DIALOG_NEXT)
    {
        apu_enabled = !apu_enabled;
        rg_settings_set_number(NS_APP, SETTING_APU_EMULATION, apu_enabled);
    }

    strcpy(option->value, apu_enabled ? _("On") : _("Off"));

    return RG_DIALOG_VOID;
}

static rg_gui_event_t lowpass_filter_cb(rg_gui_option_t *option, rg_gui_event_t event)
{
    if (event == RG_DIALOG_PREV || event == RG_DIALOG_NEXT)
        lowpass_filter = !lowpass_filter;

    strcpy(option->value, lowpass_filter ? _("On") : _("Off"));

    return RG_DIALOG_VOID;
}

static rg_gui_event_t change_keymap_cb(rg_gui_option_t *option, rg_gui_event_t event)
{
    if (event == RG_DIALOG_PREV || event == RG_DIALOG_NEXT)
    {
        if (event == RG_DIALOG_PREV && --keymap_id < 0)
            keymap_id = KEYMAPS_COUNT - 1;
        if (event == RG_DIALOG_NEXT && ++keymap_id > KEYMAPS_COUNT - 1)
            keymap_id = 0;
        update_keymap(keymap_id);
        rg_settings_set_number(NS_APP, SETTING_KEYMAP, keymap_id);
        return RG_DIALOG_REDRAW;
    }

    if (event == RG_DIALOG_ENTER)
    {
        return RG_DIALOG_CANCEL;
    }

    if (option->arg == -1)
    {
        strcat(strcat(strcpy(option->value, "< "), keymap.name), " >");
    }
    else if (option->arg >= 0)
    {
        int local_button = keymap.keys[option->arg].local_mask;
        int mod_button = keymap.keys[option->arg].mod_mask;
        int snes9x_button = log2(keymap.keys[option->arg].snes9x_mask); // convert bitmask to bit number

        if (snes9x_button < 4 || (local_button & (RG_KEY_UP|RG_KEY_DOWN|RG_KEY_LEFT|RG_KEY_RIGHT)))
        {
            option->flags = RG_DIALOG_FLAG_HIDDEN;
            return RG_DIALOG_VOID;
        }

        if (keymap.keys[option->arg].mod_mask)
            sprintf(option->value, "%s + %s", rg_input_get_key_name(mod_button), rg_input_get_key_name(local_button));
        else
            sprintf(option->value, "%s", rg_input_get_key_name(local_button));

        option->label = SNES_BUTTONS[snes9x_button];
        option->flags = RG_DIALOG_FLAG_NORMAL;
    }

    return RG_DIALOG_VOID;
}

static rg_gui_event_t menu_keymap_cb(rg_gui_option_t *option, rg_gui_event_t event)
{
    if (event == RG_DIALOG_ENTER)
    {
        const rg_gui_option_t options[] = {
            {-1, _("Profile"), "-", RG_DIALOG_FLAG_NORMAL, &change_keymap_cb},
            {-2, "", NULL, RG_DIALOG_FLAG_MESSAGE, NULL},
            {-3, "snes9x  ", "handheld", RG_DIALOG_FLAG_MESSAGE, NULL},
            {0, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {1, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {2, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {3, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {4, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {5, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {6, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {7, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {8, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {9, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {10, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {11, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {12, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {13, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {14, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            {15, "-", "-", RG_DIALOG_FLAG_HIDDEN, &change_keymap_cb},
            RG_DIALOG_END,
        };
        rg_gui_dialog(option->label, options, 0);
        return RG_DIALOG_REDRAW;
    }

    strcpy(option->value, keymap.name);
    return RG_DIALOG_VOID;
}

/* Hi-res modes draw 512 pixels per line and interlace doubles the line count */
#define RENDER_LINES (SNES_HEIGHT_EXTENDED * 2 + 2)
#define RENDER_BYTES (SNES_WIDTH * 2 * RENDER_LINES)

bool S9xInitDisplay(void)
{
    GFX.Pitch = SNES_WIDTH * 2;
    GFX.ZPitch = SNES_WIDTH;
    GFX.Screen = currentUpdate->data;
    GFX.SubScreen = calloc(1, RENDER_BYTES);
    GFX.ZBuffer = calloc(1, RENDER_BYTES);
    GFX.SubZBuffer = calloc(1, RENDER_BYTES);
    return GFX.Screen && GFX.SubScreen && GFX.ZBuffer && GFX.SubZBuffer;
}

void S9xDeinitDisplay(void)
{
}

uint32_t S9xReadJoypad(int32_t port)
{
    if (port != 0)
        return 0;

    uint32_t joystick = rg_input_read_gamepad();
    uint32_t joypad = 0;

    for (int i = 0; i < RG_COUNT(keymap.keys); ++i)
    {
        uint32_t bitmask = keymap.keys[i].local_mask | keymap.keys[i].mod_mask;
        if (bitmask && bitmask == (joystick & bitmask))
        {
            joypad |= keymap.keys[i].snes9x_mask;
        }
    }

    return joypad;
}

bool S9xReadMousePosition(int32_t which1, int32_t *x, int32_t *y, uint32_t *buttons)
{
    return false;
}

bool S9xReadSuperScopePosition(int32_t *x, int32_t *y, uint32_t *buttons)
{
    return false;
}

bool JustifierOffscreen(void)
{
    return true;
}

void JustifierButtons(uint32_t *justifiers)
{
    (void)justifiers;
}

#ifdef USE_BLARGG_APU
static void S9xAudioCallback(void)
{
    S9xFinalizeSamples();
    size_t available_samples = S9xGetSampleCount();
    S9xMixSamples((void *)audioBuffer, available_samples);
    rg_audio_submit(audioBuffer, available_samples >> 1);
}
#endif

static void options_handler(rg_gui_option_t *dest)
{
    *dest++ = (rg_gui_option_t){0, _("Audio enable"), "-", RG_DIALOG_FLAG_NORMAL, &apu_toggle_cb};
    *dest++ = (rg_gui_option_t){0, _("Audio filter"), "-", RG_DIALOG_FLAG_NORMAL, &lowpass_filter_cb};
    *dest++ = (rg_gui_option_t){0, _("Controls"),     "-", RG_DIALOG_FLAG_NORMAL, &menu_keymap_cb};
    *dest++ = (rg_gui_option_t)RG_DIALOG_END;
}

/* ------------------------- UART benchmark commands ------------------------- */

/* samples for one emulated frame at the ROM's frame rate (533 or 534 NTSC, 640 PAL) */
static size_t audio_frame_samples(void)
{
    static uint32_t rest;
    uint32_t fps = Memory.ROMFramesPerSecond;
    if (fps < 50)
        fps = 60;
    rest += AUDIO_SAMPLE_RATE;
    size_t n = rest / fps;
    rest %= fps;
    return n;
}

/* Mixes one frame of audio and returns the block to submit (*count samples) */
static void *mix_audio(size_t *count)
{
    *count = 0;
    if (!apu_enabled)
        return NULL;
    size_t n = audio_frame_samples();
#if APU_ON_CORE1
    return snes_dualcore_mix(lowpass_filter, n, count); // the helper mixes, one frame behind
#else
    if (lowpass_filter)
        S9xMixSamplesLowPass((void *)audioBuffer, n << 1, AUDIO_LOW_PASS_RANGE);
    else
        S9xMixSamples((void *)audioBuffer, n << 1);
    *count = n;
    return audioBuffer;
#endif
}

/* Frames as fast as possible: every frame rendered and mixed, no LCD and no audio
 * output, so it measures emulation only. crc covers every picture. */
static void bench(int frames, bool checksum)
{
    int64_t total = 0, worst = 0;
    int slow = 0;
    uint32_t crc = 0;

    if (frames < 1)
        frames = 1;

    for (int i = 0; i < frames; i++)
    {
        IPPU.RenderThisFrame = true;
        GFX.Screen = currentUpdate->data;
        int64_t t = rg_system_timer();
        S9xMainLoop();
        size_t samples;
        mix_audio(&samples);
        t = rg_system_timer() - t;
        total += t;
        if (t > worst)
            worst = t;
        if (t > app->frameTime)
            slow++;

        if (checksum)
            for (int y = 0; y < SNES_HEIGHT; y++)
                crc = esp_rom_crc32_le(crc, (const uint8_t *)GFX.Screen + y * SNES_WIDTH * 2, SNES_WIDTH * 2);

        if ((i & 15) == 15)
            rg_task_delay(1); // let the other tasks breathe (not timed)
    }
    printf("#OK bench frames %d avg_us %d worst_us %d over_budget %d crc %08lx\n", frames,
           (int)(total / frames), (int)worst, slow, (unsigned long)crc);
}

static bool uart_command(const char *line)
{
    int n;

    if (sscanf(line, "bench %d", &n) == 1)
        bench(n, false);
    else if (sscanf(line, "benchcrc %d", &n) == 1)
        bench(n, true);
    else if (!strncmp(line, "save ", 5))
        printf(save_state_handler(line + 5) ? "#OK\n" : "#ERR save failed\n");
    else if (!strncmp(line, "load ", 5))
        printf(load_state_handler(line + 5) ? "#OK\n" : "#ERR load failed\n");
    else if (!strcmp(line, "heap"))
        printf("#OK heap internal %u psram %u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    else if (sscanf(line, "baud %d", &n) == 1)
    {
        printf("#OK\n");
        fflush(stdout);
        uart_wait_tx_done(UART_NUM_0, pdMS_TO_TICKS(100));
        uart_set_baudrate(UART_NUM_0, n);
    }
    else if (!strcmp(line, "prof start"))
        printf(uart_ctrl_prof_start() ? "#OK\n" : "#ERR profiler failed\n");
    else if (!strcmp(line, "prof stop"))
    {
        uart_ctrl_prof_stop_and_dump();
        printf("#OK\n");
    }
#if RENDER_ON_CORE1
    else if (!strcmp(line, "split"))
    {
        render_split_stats_t *st = &S9xRenderSplitStats;
        printf("#OK split %lu single %lu taken_back %lu share %lu/256 min_us %lu\n", (unsigned long)st->batches,
               (unsigned long)st->single, (unsigned long)st->taken_back, (unsigned long)st->share,
               (unsigned long)st->min_us);
        st->batches = st->single = st->taken_back = 0;
    }
#endif
    else
        return false;

    return true;
}

static void emulation_loop(void *arg);

void snes_main(void)
{
    const rg_handlers_t handlers = {
        .loadState = &load_state_handler,
        .saveState = &save_state_handler,
        .reset = &reset_handler,
        .screenshot = &screenshot_handler,
        .event = &event_handler,
        .options = &options_handler,
    };
    app = rg_system_reinit(AUDIO_SAMPLE_RATE, &handlers, NULL);

    apu_enabled = rg_settings_get_number(NS_APP, SETTING_APU_EMULATION, 1);

    snes_diag_stage("screen buffer");
    updates[0] = rg_surface_create(SNES_WIDTH, RENDER_LINES, RG_PIXEL_565_LE, 0);
    if (!updates[0])
        snes_diag_fail("No memory: screen buffer", NULL, RENDER_BYTES);
    updates[0]->height = SNES_HEIGHT;
    currentUpdate = updates[0];

    audioBuffer = (rg_audio_sample_t *)malloc(AUDIO_BUFFER_LENGTH * 4);
    if (!audioBuffer)
        snes_diag_fail("No memory: audio buffer", NULL, AUDIO_BUFFER_LENGTH * 4);

    update_keymap(rg_settings_get_number(NS_APP, SETTING_KEYMAP, 0));

     Settings.CyclesPercentage = 100;
     Settings.H_Max = SNES_CYCLES_PER_SCANLINE;
     Settings.FrameTimePAL = 20000;
     Settings.FrameTimeNTSC = 16667;
     Settings.ControllerOption = SNES_JOYPAD;
     Settings.HBlankStart = (256 * Settings.H_Max) / SNES_HCOUNTER_MAX;
     Settings.SoundPlaybackRate = AUDIO_SAMPLE_RATE;
     Settings.SoundInputRate = AUDIO_SAMPLE_RATE;
     Settings.DisableSoundEcho = true;
     Settings.InterpolatedSound = false;

    snes_diag_stage("display buffers");
    if (!S9xInitDisplay())
        snes_diag_fail("Display init failed", NULL, RENDER_BYTES);

    snes_diag_stage("memory init (ROM buffer)");
    if (!S9xInitMemory())
        snes_diag_fail("Memory init failed", NULL, 0x80000 + 0x10200); // smallest ROM buffer tried

    snes_diag_stage("APU init");
    if (!S9xInitAPU())
        snes_diag_fail("APU init failed", NULL, 0x10000);

    snes_diag_stage("sound init");
    if (!S9xInitSound(0, 0))
        snes_diag_fail("Sound init failed", NULL, 0);

    snes_diag_stage("graphics init");
    if (!S9xInitGFX())
        snes_diag_fail("Graphics init failed", NULL, 0);

    const char *filename = app->romPath;
    size_t rom_size = rg_storage_stat(filename).size;

    /* Shrink the ROM buffer to what this file needs, leaving PSRAM for everything else */
    bool zip = rg_extension_match(filename, "zip");
    if (zip || rom_size <= 0x400000)
    {
        size_t room = (!zip && rom_size <= 0x200000) ? 0x200000 : 0x400000;
        free(Memory.ROM);
        Memory.ROM_AllocSize = room + 0x10200;
        Memory.ROM = malloc(Memory.ROM_AllocSize);
        if (!Memory.ROM)
            snes_diag_fail("No memory: ROM buffer", filename, Memory.ROM_AllocSize);
    }

    snes_diag_stage("reading ROM");

    if (rg_extension_match(filename, "zip"))
    {
        if (!rg_storage_unzip_file(filename, NULL, (void **)&Memory.ROM, &Memory.ROM_AllocSize, RG_FILE_USER_BUFFER))
            snes_diag_fail("Unzip failed (bytes = zip size)", app->romPath, rom_size);
        filename = NULL;
    }

    if (!LoadROM(filename))
        snes_diag_fail("ROM loading failed", app->romPath, rom_size);

    snes_diag_stage("ROM loaded");

#ifdef USE_BLARGG_APU
    S9xSetSamplesAvailableCallback(S9xAudioCallback);
#else
    S9xSetPlaybackRate(Settings.SoundPlaybackRate);
#endif

    if (app->bootFlags & RG_BOOT_RESUME)
    {
        rg_emu_load_state(app->saveSlot);
    }

    rg_system_set_tick_rate(Memory.ROMFramesPerSecond);
     app->frameskip = 2;

    snes_diag_stage("UART init");
    uart_ctrl_init();

    snes_diag_stage("starting tasks");
    snes_dualcore_run(&emulation_loop);
}

static void emulation_loop(void *arg)
{
    bool menuCancelled = false;
    bool menuPressed = false;
    int skipFrames = 0;

    snes_diag_stage("starting APU/helper");
    snes_dualcore_resume(); // first start
    snes_diag_stage("first frame");

    while (1)
    {
        uart_ctrl_poll(&uart_command);

        uint32_t joystick = rg_input_read_gamepad();

        if (menuPressed && !(joystick & RG_KEY_MENU))
        {
            if (!menuCancelled)
            {
                rg_task_delay(50);
                snes_dualcore_pause();
                rg_gui_game_menu();
                snes_dualcore_resume();
            }
            menuCancelled = false;
        }
        else if (joystick & RG_KEY_OPTION)
        {
            snes_dualcore_pause();
            rg_gui_options_menu();
            snes_dualcore_resume();
        }

        menuPressed = joystick & RG_KEY_MENU;

        if (menuPressed && joystick & ~RG_KEY_MENU)
        {
            menuCancelled = true;
        }

        int64_t startTime = rg_system_timer();
        bool drawFrame = (skipFrames == 0);
        bool slowFrame = false;

        IPPU.RenderThisFrame = drawFrame;
        GFX.Screen = currentUpdate->data;

        S9xMainLoop();
        snes_diag_frame();

        if (drawFrame)
        {
            slowFrame = !rg_display_sync(false);
            rg_display_submit(currentUpdate, 0);
        }

        size_t samples;
        void *mixed = mix_audio(&samples);

        rg_system_tick(rg_system_timer() - startTime);

        if (mixed && samples)
            rg_audio_submit(mixed, samples);

        if (skipFrames == 0)
        {
            int elapsed = rg_system_timer() - startTime;
            if (app->frameskip > 0)
                skipFrames = app->frameskip;
            else if (elapsed > app->frameTime + 1500) // Allow some jitter
                skipFrames = 1; // (elapsed / frameTime)
            else if (drawFrame && slowFrame)
                skipFrames = 1;
        }
        else if (skipFrames > 0)
        {
            skipFrames--;
        }
    }
}
