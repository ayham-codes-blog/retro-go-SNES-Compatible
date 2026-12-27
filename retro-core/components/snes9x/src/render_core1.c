/* This file is part of Snes9x. See LICENSE file. */

/*
 * Second copy of the renderer for the helper core (see render_core1.h): gfx.c and
 * tile.c compiled again with their own GFX / TBG state and static variables, and
 * every global function renamed to c1_*. Adapted from fcipaq/snes9x_esp32.
 */
#if RENDER_ON_CORE1

#define RENDER_CORE1_COPY 1

/* per core render state */
#define GFX  GFX1
#define TBG  TBG1

/* global functions of gfx.c and tile.c */
#define DrawClippedTile16                c1_DrawClippedTile16
#define DrawClippedTile16Add             c1_DrawClippedTile16Add
#define DrawClippedTile16Add1_2          c1_DrawClippedTile16Add1_2
#define DrawClippedTile16FixedAdd1_2     c1_DrawClippedTile16FixedAdd1_2
#define DrawClippedTile16FixedSub1_2     c1_DrawClippedTile16FixedSub1_2
#define DrawClippedTile16HalfWidth       c1_DrawClippedTile16HalfWidth
#define DrawClippedTile16Sub             c1_DrawClippedTile16Sub
#define DrawClippedTile16Sub1_2          c1_DrawClippedTile16Sub1_2
#define DrawClippedTile16x2              c1_DrawClippedTile16x2
#define DrawClippedTile16x2x2            c1_DrawClippedTile16x2x2
#define DrawLargePixel16                 c1_DrawLargePixel16
#define DrawLargePixel16Add              c1_DrawLargePixel16Add
#define DrawLargePixel16Add1_2           c1_DrawLargePixel16Add1_2
#define DrawLargePixel16HalfWidth        c1_DrawLargePixel16HalfWidth
#define DrawLargePixel16Sub              c1_DrawLargePixel16Sub
#define DrawLargePixel16Sub1_2           c1_DrawLargePixel16Sub1_2
#define DrawTile16                       c1_DrawTile16
#define DrawTile16Add                    c1_DrawTile16Add
#define DrawTile16Add1_2                 c1_DrawTile16Add1_2
#define DrawTile16FixedAdd1_2            c1_DrawTile16FixedAdd1_2
#define DrawTile16FixedSub1_2            c1_DrawTile16FixedSub1_2
#define DrawTile16HalfWidth              c1_DrawTile16HalfWidth
#define DrawTile16Sub                    c1_DrawTile16Sub
#define DrawTile16Sub1_2                 c1_DrawTile16Sub1_2
#define DrawTile16x2                     c1_DrawTile16x2
#define DrawTile16x2x2                   c1_DrawTile16x2x2
#define RenderLine                       c1_RenderLine
#define S9xDeinitGFX                     c1_S9xDeinitGFX
#define S9xEndScreenRefresh              c1_S9xEndScreenRefresh
#define S9xInitGFX                       c1_S9xInitGFX
#define S9xRenderLines                   c1_S9xRenderLines
#define S9xSetupOBJ                      c1_S9xSetupOBJ
#define S9xStartScreenRefresh            c1_S9xStartScreenRefresh
#define S9xUpdateScreen                  c1_S9xUpdateScreen

#include "snes9x.h"
#include "gfx.h"

SGFX GFX1;
SBG  TBG1;

#include "gfx.c"
#include "tile.c"

#endif /* RENDER_ON_CORE1 */
