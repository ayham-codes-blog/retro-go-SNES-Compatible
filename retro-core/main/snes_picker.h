/* ROM browser with sub folders for the standalone SNES app */
#pragma once

/* returns a malloc'd full path, or NULL if the user backed out of the ROM folder */
char *snes_pick_rom(void);
