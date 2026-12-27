/* See snes_diag.h */
#include "snes_diag.h"
#include "snes_dualcore.h"
#include "shared.h"

#include <freertos/FreeRTOS.h>
#include <esp_attr.h>
#include <esp_system.h>
#include <esp_ota_ops.h>
#include <esp_heap_caps.h>
#include <esp_debug_helpers.h>

#define MAGIC          0x534E4553u /* "SNES" */
#define DISARM_FRAMES  600
#define BT_DEPTH       10

typedef struct
{
    uint32_t magic;
    char stage[32];
    char rom[128];
    uint32_t free_int, block_int, free_psram, block_psram;
    uint32_t crashed, core, cause, vaddr;
    uint32_t bt[BT_DEPTH];
} record_t;

static RTC_NOINIT_ATTR record_t record;
static bool armed;
static int frames;

/* ------------------------- runs inside the panic handler ------------------------- */

void __real_xt_unhandled_exception(void *frame);

/* linked with --wrap (main/CMakeLists.txt): note where the CPU was, then panic as usual */
void IRAM_ATTR __wrap_xt_unhandled_exception(void *frame)
{
    const uint32_t *f = frame; /* XtExcFrame: exit pc ps a0 a1 .. a15 sar exccause excvaddr */

    if (record.magic == MAGIC && !record.crashed)
    {
        record.crashed = 1;
        record.core = xPortGetCoreID();
        record.cause = f[20];
        record.vaddr = f[21];

        esp_backtrace_frame_t bt = {.pc = f[1], .sp = f[4], .next_pc = f[3], .exc_frame = frame};
        for (int i = 0; i < BT_DEPTH; i++)
        {
            /* strip the window bits of return addresses */
            record.bt[i] = (bt.pc & 0x3fffffff) | 0x40000000;
            if (!bt.next_pc || !esp_backtrace_get_next_frame(&bt))
                break;
        }
    }
    __real_xt_unhandled_exception(frame);
}

/* ------------------------- reporting ------------------------- */

static void describe(char *out, size_t size)
{
    size_t n = snprintf(out, size, "\nStep: %s\n%.40s\nint %uk/%uk psram %uk/%uk", record.stage,
                        rg_basename(record.rom), (unsigned)(record.free_int / 1024),
                        (unsigned)(record.block_int / 1024), (unsigned)(record.free_psram / 1024),
                        (unsigned)(record.block_psram / 1024));

    if (record.crashed && n < size)
    {
        n += snprintf(out + n, size - n, "\ncore %u cause %u addr %08x", (unsigned)record.core,
                      (unsigned)record.cause, (unsigned)record.vaddr);
        for (int i = 0; i < BT_DEPTH && record.bt[i] && n < size; i++)
            n += snprintf(out + n, size - n, "%c%08x", i % 3 ? ' ' : '\n', (unsigned)record.bt[i]);
    }
}

static void save_report(const char *text)
{
    FILE *fp = fopen(RG_STORAGE_ROOT "/snes_crash.txt", "a");
    if (fp)
    {
        fprintf(fp, "%s\nROM: %s\n\n", text, record.rom);
        fclose(fp);
    }
}

/* called by rg_system.c while it shows its "System Panic!" box */
void rg_app_crash_details(char *buffer, size_t size)
{
    if (record.magic != MAGIC)
        return;

    size_t len = strlen(buffer);
    if (len + 1 < size)
    {
        describe(buffer + len, size - len);
        save_report(buffer);
    }
    record.magic = 0;
}

/* ------------------------- normal flow ------------------------- */

static void set_next_boot(const esp_partition_t *partition)
{
    if (partition && esp_ota_set_boot_partition(partition) != ESP_OK)
        RG_LOGE("Could not set the boot partition");
}

void snes_diag_stage(const char *stage)
{
    if (record.magic != MAGIC)
        return;
    strlcpy(record.stage, stage, sizeof(record.stage));
    record.free_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    record.block_int = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    record.free_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    record.block_psram = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    RG_LOGI("SNES step: %s", stage);
}

void snes_diag_arm(const char *rom_path)
{
    esp_reset_reason_t reason = esp_reset_reason();

    /* panics are reported by rg_system_init; these resets are not */
    if (record.magic == MAGIC && (reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT ||
                                  reason == ESP_RST_WDT || reason == ESP_RST_BROWNOUT))
    {
        char text[400];
        snprintf(text, sizeof(text), "Reset reason %d", (int)reason);
        rg_app_crash_details(text, sizeof(text));
        rg_gui_alert("Last run crashed", text);
    }

    memset(&record, 0, sizeof(record));
    record.magic = MAGIC;
    strlcpy(record.rom, rom_path, sizeof(record.rom));

    set_next_boot(esp_ota_get_running_partition());
    armed = true;
    snes_diag_stage("starting");
}

void snes_diag_frame(void)
{
    if (!armed)
        return;

    if (++frames == 1)
        snes_diag_stage("running");
    else if (frames >= DISARM_FRAMES)
    {
        /* all good: resets lead to the boot menu again */
        bool was_running = snes_dualcore_pause();
        set_next_boot(esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, "boot-menu"));
        if (was_running)
            snes_dualcore_resume();
        record.magic = 0;
        armed = false;
    }
}

void snes_diag_fail(const char *reason, const char *path, size_t bytes)
{
    if (!armed)
        RG_PANIC(reason);

    char text[400];
    size_t n = snprintf(text, sizeof(text), "%s\nBytes: %u", reason, (unsigned)bytes);
    if (path && n < sizeof(text))
        strlcpy(record.rom, path, sizeof(record.rom));
    if (n < sizeof(text))
        describe(text + n, sizeof(text) - n);
    save_report(text);
    record.magic = 0;
    rg_gui_alert("SNES failed to start", text);
    rg_system_switch_app("boot-menu", NULL, NULL, 0);
}
