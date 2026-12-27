/* See uart_ctrl.h. Adapted from the emumgr component of fcipaq/snes9x_esp32. */
#include "uart_ctrl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <driver/uart.h>
#include <driver/gptimer.h>
#include <esp_heap_caps.h>
#include <esp_rom_crc.h>

#define PORT          UART_NUM_0
#define LINE_MAX_LEN  160
#define PROF_SAMPLES  16384
#define PROF_PERIOD   997   /* us, prime so it does not lock to the frame */

static char line[LINE_MAX_LEN];
static size_t line_len;
static bool ready;

typedef struct
{
    gptimer_handle_t timer;
    uint32_t *pc;
    volatile uint32_t count;
    volatile bool setup_done;
} prof_core_t;

static prof_core_t prof[2];

void uart_ctrl_init(void)
{
    if (!uart_is_driver_installed(PORT))
        ready = uart_driver_install(PORT, 1024, 0, 0, NULL, 0) == ESP_OK;
    else
        ready = true;
}

void uart_ctrl_poll(bool (*handler)(const char *line))
{
    uint8_t c;

    while (ready && uart_read_bytes(PORT, &c, 1, 0) == 1)
    {
        if (c == '\r' || c == '\n')
        {
            if (!line_len)
                continue;
            line[line_len] = 0;
            line_len = 0;
            const char *cmd = line[0] == ':' ? line + 1 : line;
            if (!handler(cmd))
                printf("#ERR unknown command: %s\n", cmd);
            fflush(stdout);
        }
        else if (line_len < LINE_MAX_LEN - 1)
            line[line_len++] = c;
    }
}

void uart_ctrl_send(const void *data, size_t size)
{
    printf("#DATA %u %08lx\n", (unsigned)size, (unsigned long)esp_rom_crc32_le(0, data, size));
    fflush(stdout);
    uart_wait_tx_done(PORT, pdMS_TO_TICKS(1000));
    uart_write_bytes(PORT, data, size);
    uart_wait_tx_done(PORT, pdMS_TO_TICKS(10000));
}

static bool prof_sample(gptimer_handle_t timer, const gptimer_alarm_event_data_t *edata, void *arg)
{
    prof_core_t *p = arg;
    /* on interrupt entry the Xtensa port stores the frame pointer in the first TCB field;
     * the interrupted PC is the second word of that frame (XT_STK_PC) */
    const uint32_t *frame = *(const uint32_t *const *)xTaskGetCurrentTaskHandle();
    if (p->count < PROF_SAMPLES)
        p->pc[p->count++] = frame[1];
    return false;
}

/* the timer interrupt is allocated on the core that registers the callback */
static void prof_setup_task(void *arg)
{
    prof_core_t *p = arg;
    const gptimer_config_t config = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000,
    };
    const gptimer_alarm_config_t alarm = {
        .alarm_count = PROF_PERIOD,
        .flags.auto_reload_on_alarm = true,
    };
    const gptimer_event_callbacks_t callbacks = {.on_alarm = prof_sample};

    if (gptimer_new_timer(&config, &p->timer) == ESP_OK)
    {
        gptimer_register_event_callbacks(p->timer, &callbacks, p);
        gptimer_set_alarm_action(p->timer, &alarm);
        gptimer_enable(p->timer);
        gptimer_start(p->timer);
    }
    p->setup_done = true;
    vTaskDelete(NULL);
}

bool uart_ctrl_prof_start(void)
{
    for (int core = 0; core < 2; core++)
    {
        prof_core_t *p = &prof[core];
        if (p->timer)
            return false;
        if (!p->pc)
            p->pc = heap_caps_malloc(PROF_SAMPLES * 4, MALLOC_CAP_SPIRAM);
        if (!p->pc)
            return false;
        p->count = 0;
        p->setup_done = false;
        /* above the polling helper task so it gets to run on core 0 */
        if (xTaskCreatePinnedToCore(prof_setup_task, "prof_setup", 3072, p, 10, NULL, core) != pdPASS)
            return false;
        while (!p->setup_done)
            vTaskDelay(1);
    }
    return prof[0].timer && prof[1].timer;
}

void uart_ctrl_prof_stop_and_dump(void)
{
    for (int core = 0; core < 2; core++)
    {
        prof_core_t *p = &prof[core];
        if (p->timer)
        {
            gptimer_stop(p->timer);
            gptimer_disable(p->timer);
            gptimer_del_timer(p->timer);
            p->timer = NULL;
        }
        uart_ctrl_send(p->pc, p->pc ? p->count * 4 : 0);
    }
}
