/* This file is part of Snes9x. See LICENSE file. */

/*
 * SPC700 on the helper core ("core1" in the upstream naming), 65816 on the main core.
 * Adapted from fcipaq/snes9x_esp32.
 *
 * Both sides count master cycles on a shared, wrapping 32 bit timeline
 * (line base + Cycles). The main core publishes its time once per 65816
 * instruction; the helper runs the SPC700 until just past it. Before the main
 * core touches $2140-$217F it waits for the SPC700 to catch up, so both sides
 * see the same port state as in lockstep mode.
 */
#ifndef _APU_CORE1_H_
#define _APU_CORE1_H_

#include <stdint.h>

#if APU_ON_CORE1

extern volatile uint32_t S9xAPUTarget;   /* written by the main core */
extern uint32_t S9xCPULineBase;          /* main core: master cycles at the start of the line */

#define S9xCPUAbsTime() (S9xCPULineBase + (uint32_t) CPU.Cycles)
#define S9xAPUPublishCPUTime() (S9xAPUTarget = S9xCPUAbsTime())
#define S9xAPUPortWriteDone() __sync_synchronize()

/* main core */
void S9xAPUSync(void);          /* wait until the APU has caught up with the CPU */
void S9xAPUCore1Attach(void);   /* hand the APU to the helper (helper must be parked) */
void S9xAPUCore1Detach(void);   /* take it back, for reset / save states (helper parked) */
void S9xAPUCore1Stalled(void);  /* weak: the helper did not catch up for 1 s */

/* helper core: run a slice of the APU */
void S9xAPUCore1Run(void);

#endif
#endif
