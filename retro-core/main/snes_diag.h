/* Makes crashes of the standalone "snes9x" app visible on the TFT (no serial cable). */
#pragma once

#include <stddef.h>

/* Call once the ROM is chosen: reports a previous watchdog / brownout reset, then makes
 * the next reset come back here (not the boot menu) until the game has run for a while */
void snes_diag_arm(const char *rom_path);
/* remember what we are about to do */
void snes_diag_stage(const char *stage);
/* call once per emulated frame */
void snes_diag_frame(void);
/* show the reason, then return to the boot menu */
void snes_diag_fail(const char *reason, const char *path, size_t bytes) __attribute__((noreturn));
