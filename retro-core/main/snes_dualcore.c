#include "snes_dualcore.h"
#include "shared.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <snes9x.h>

#include "../components/snes9x/src/apu_core1.h"
#include "../components/snes9x/src/render_core1.h"

#if SNES_DUALCORE

#define EMU_STACK     (20 * 1024)
#define HELPER_STACK  (12 * 1024)

static volatile TaskHandle_t helper_handle;
static volatile bool want_run;
static volatile uint32_t park_request, park_ack;
static bool running;    /* emulation task's view */

#if APU_ON_CORE1
#define MIX_SAMPLES   (AUDIO_BUFFER_LENGTH * 2)
#define MIX_CHUNK     128
#define LOW_PASS      ((60 * 65536) / 100)

static int16_t mix_buffer[2][MIX_SAMPLES];
static int mix_index;
static int mix_pos;
static int mix_total[2];
static bool mix_lowpass;
static volatile bool mix_pending;

/* helper: mix a small chunk so the SPC700 is never held up for long. DSP writes also
 * happen on this task, so they cannot race with the mixer. */
static void mix_step(void)
{
    int total = mix_total[mix_index];
    int count = total - mix_pos;
    if (count > MIX_CHUNK)
        count = MIX_CHUNK;

    int16_t *out = &mix_buffer[mix_index][mix_pos];
    if (mix_lowpass)
        S9xMixSamplesLowPass(out, count, LOW_PASS);
    else
        S9xMixSamples(out, count);

    mix_pos += count;
    if (mix_pos >= total)
        __atomic_store_n(&mix_pending, false, __ATOMIC_RELEASE);
}

static void mix_wait(void)
{
    while (__atomic_load_n(&mix_pending, __ATOMIC_ACQUIRE))
        ;
}

int16_t *snes_dualcore_mix(bool lowpass, size_t frames, size_t *ready)
{
    mix_wait();
    int16_t *done = mix_buffer[mix_index];
    *ready = mix_total[mix_index] / 2; /* 0 on the very first call */
    mix_index ^= 1;
    mix_total[mix_index] = frames > AUDIO_BUFFER_LENGTH ? MIX_SAMPLES : (int)frames * 2;
    mix_pos = 0;
    mix_lowpass = lowpass;
    __atomic_store_n(&mix_pending, true, __ATOMIC_RELEASE);
    return done;
}
#endif

/* Polls, so it has the lowest priority above idle on core 0 */
static void helper_task(void *arg)
{
    helper_handle = xTaskGetCurrentTaskHandle();

    for (;;)
    {
        uint32_t request = __atomic_load_n(&park_request, __ATOMIC_ACQUIRE);
        if (!__atomic_load_n(&want_run, __ATOMIC_ACQUIRE))
        {
            __atomic_store_n(&park_ack, request, __ATOMIC_RELEASE);
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
#if RENDER_ON_CORE1
        if (S9xRenderCore1Poll())
            continue;
#endif
#if APU_ON_CORE1
        S9xAPUCore1Run();
        if (__atomic_load_n(&mix_pending, __ATOMIC_ACQUIRE))
            mix_step();
#endif
    }
}

bool snes_dualcore_pause(void)
{
    if (!running)
        return false;

#if APU_ON_CORE1
    mix_wait();
#endif
    __atomic_store_n(&want_run, false, __ATOMIC_RELEASE);
    uint32_t request = __atomic_add_fetch(&park_request, 1, __ATOMIC_ACQ_REL);
    xTaskNotifyGive(helper_handle);
    while (__atomic_load_n(&park_ack, __ATOMIC_ACQUIRE) != request)
        vTaskDelay(1);
#if APU_ON_CORE1
    S9xAPUCore1Detach();
#endif
    running = false;
    return true;
}

void snes_dualcore_resume(void)
{
    if (running || !helper_handle)
        return;

#if APU_ON_CORE1
    S9xAPUCore1Attach();
#endif
    __atomic_store_n(&want_run, true, __ATOMIC_RELEASE);
    xTaskNotifyGive(helper_handle);
    running = true;
}

void snes_dualcore_run(void (*emu_task)(void *arg))
{
    if (!rg_task_create("snes_helper", &helper_task, NULL, HELPER_STACK, 1, 0))
        RG_PANIC("SNES helper task failed!");

    while (!helper_handle)
        vTaskDelay(1);

    /* below the display, SPI and input tasks which also live on core 1 */
    if (!rg_task_create("snes_emu", emu_task, NULL, EMU_STACK, 2, 1))
        RG_PANIC("SNES emulation task failed!");

    for (;;)
        vTaskSuspend(NULL);
}

#else /* single core */

void snes_dualcore_run(void (*emu_task)(void *arg))
{
    emu_task(NULL);
}

bool snes_dualcore_pause(void)
{
    return false;
}

void snes_dualcore_resume(void)
{
}

#endif
