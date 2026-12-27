/* This file is part of Snes9x. See LICENSE file. */

/* SPC700 on the helper core. See apu_core1.h. Adapted from fcipaq/snes9x_esp32. */

#include "snes9x.h"
#include "apu_core1.h"

#if APU_ON_CORE1

#ifdef USE_BLARGG_APU
#error "APU_ON_CORE1 does not support the blargg APU, build with -DAPU_ON_CORE1=0"
#endif

#include <esp_timer.h>
#include "apu.h"
#include "cpuexec.h"
#include "render_core1.h"

/* instructions per S9xAPUCore1Run() call, so the helper can mix audio in between */
#define APU_SLICE 256

#ifndef S9X_CPU_RELAX        /* host test hook */
#define S9X_CPU_RELAX()
#endif

volatile uint32_t S9xAPUTarget;
uint32_t S9xCPULineBase;

static volatile uint32_t apu_now;    /* helper: APU position on the shared timeline */
static uint32_t apu_line_base;
static uint32_t apu_line_count;
static volatile bool active;

void S9xAPUSync(void)
{
   uint32_t now, t0;

   if (!active)
      return;

   now = S9xCPUAbsTime();
   S9xAPUTarget = now;
   if ((int32_t) (apu_now - now) <= 0)
   {
      t0 = (uint32_t) esp_timer_get_time();
      while ((int32_t) (apu_now - now) <= 0)
      {
         S9X_CPU_RELAX();
         if ((uint32_t) esp_timer_get_time() - t0 > 1000000)
         {
            S9xAPUCore1Stalled();
            t0 = (uint32_t) esp_timer_get_time();
         }
      }
   }
   __sync_synchronize();
}

void __attribute__((weak)) S9xAPUCore1Stalled(void)
{
   printf("SNES: APU core is not catching up\n");
}

void S9xAPUCore1Attach(void)
{
   if (active)
      return;

   /* APU.Cycles is relative to the CPU's current line here */
   apu_line_base = S9xCPULineBase;
   apu_now = apu_line_base + (uint32_t) APU.Cycles;
   S9xAPUTarget = S9xCPUAbsTime();
   __sync_synchronize();
   active = true;
}

void S9xAPUCore1Detach(void)
{
   if (!active)
      return;

   __sync_synchronize();
   active = false;

   /* express APU.Cycles relative to the CPU's line again, as save states expect */
   APU.Cycles = (int32_t) (apu_line_base + (uint32_t) APU.Cycles - S9xCPULineBase);
   apu_line_base = S9xCPULineBase;

   /* what S9xMainLoop does at the end of a frame in lockstep mode */
   IAPU.Registers.PC = IAPU.PC - IAPU.RAM;
   S9xAPUPackStatus();
}

static void apu_timer(int i, uint32_t address)
{
   IAPU.RAM[address] = (IAPU.RAM[address] + 1) & 0xf;
   IAPU.WaitCounter++;
   IAPU.APUExecuting = true;
}

/* SPC700 timers, once per scanline (S9xDoHBlankProcessing does this in lockstep mode) */
static void apu_new_line(void)
{
   APU.Cycles -= Settings.H_Max;
   apu_line_base += Settings.H_Max;
   apu_line_count++;

   if (APU.TimerEnabled[2])
   {
      APU.Timer[2] += 4;
      while (APU.Timer[2] >= APU.TimerTarget[2])
      {
         apu_timer(2, 0xff);
         APU.Timer[2] -= APU.TimerTarget[2];
      }
   }
   if (apu_line_count & 1)
   {
      for (int i = 0; i < 2; i++)
      {
         if (APU.TimerEnabled[i] && ++APU.Timer[i] >= APU.TimerTarget[i])
         {
            apu_timer(i, 0xfd + i);
            APU.Timer[i] = 0;
         }
      }
   }
}

void S9xAPUCore1Run(void)
{
   if (!active)
      return;

   uint32_t target = S9xAPUTarget;
   int n = 0;

   while ((int32_t) (apu_line_base + (uint32_t) APU.Cycles - target) <= 0 && n < APU_SLICE)
   {
#if RENDER_ON_CORE1
      /* the main core waits for its render job: hand over at once */
      if (S9xRenderJobState == RENDER_JOB_POSTED)
         break;
#endif
      if (*(volatile bool *) &IAPU.APUExecuting)
      {
         APU_EXECUTE1();
      }
      else
      {
         /* SPC700 idle: jump to the CPU time, but stop at the next line so the
          * timers that wake it up are still clocked */
         int32_t rel = (int32_t) (target - apu_line_base) + 1;
         APU.Cycles = rel > (int32_t) Settings.H_Max ? (int32_t) Settings.H_Max : rel;
      }
      n++;

      if (APU.Cycles >= (int32_t) Settings.H_Max)
         apu_new_line();
   }

   __sync_synchronize();
   apu_now = apu_line_base + (uint32_t) APU.Cycles;
}

#endif
