#include "shared.h"
#include "snes_diag.h"
#include "snes_picker.h"

#include <esp_ota_ops.h>

/* Booted from its own "snes9x" partition (no launcher in front of it): pick a ROM and
 * run the SNES core. Does nothing when running from any other partition. */
static void snes_standalone(rg_app_t *app)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!running || strcmp(running->label, "snes9x") != 0)
        return;

    char *rom = snes_pick_rom();
    if (!rom)
        rg_system_switch_app("boot-menu", NULL, NULL, 0); // cancelled or no ROMs

    app->configNs = "snes";
    app->romPath = rom;
    app->bootArgs = rom;
    app->bootFlags = 0; // ignore flags left over from another emulator
    app->saveSlot = 0;

    snes_diag_arm(rom);
}


void app_main(void)
{
    rg_app_t *app = rg_system_init(AUDIO_SAMPLE_RATE, NULL, NULL);

    snes_standalone(app);

    RG_LOGI("configNs=%s", app->configNs);

    if (strcmp(app->configNs, "gbc") == 0 || strcmp(app->configNs, "gb") == 0)
        gbc_main();
    else if (strcmp(app->configNs, "nes") == 0)
        nes_main();
    else if (strcmp(app->configNs, "pce") == 0)
        pce_main();
    else if (strcmp(app->configNs, "sms") == 0)
        sms_main();
    else if (strcmp(app->configNs, "gg") == 0)
        sms_main();
    else if (strcmp(app->configNs, "col") == 0)
        sms_main();
    else if (strcmp(app->configNs, "gw") == 0)
        gw_main();
    else if (strcmp(app->configNs, "snes") == 0)
        snes_main();
#ifndef __TINYC__
    else if (strcmp(app->configNs, "lnx") == 0)
        lynx_main();
#endif
    else
        launcher_main();

    RG_PANIC("Never reached");
}
