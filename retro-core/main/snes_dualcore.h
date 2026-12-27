/* Dual core plumbing for the SNES emulator: helper task, core placement, audio mixing. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SNES_DUALCORE (APU_ON_CORE1 || RENDER_ON_CORE1)

/* Runs emu_task(NULL): on ESP32 core 1 with a helper on core 0 when dual core is
 * enabled, otherwise directly on the calling task. Never returns. */
void snes_dualcore_run(void (*emu_task)(void *arg));

/* Park / unpark the helper around anything that touches emulator state (menu, reset,
 * save states). pause() returns true if the helper was running. */
bool snes_dualcore_pause(void);
void snes_dualcore_resume(void);

#if APU_ON_CORE1
/* Returns the previously mixed frame (its length in *ready) and starts mixing the next
 * one, frames samples long, in the helper */
int16_t *snes_dualcore_mix(bool lowpass, size_t frames, size_t *ready);
#endif
