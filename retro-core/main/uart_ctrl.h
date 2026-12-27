/* Benchmark / profiling commands over the console UART0 (115200 8N1), protocol of
 * tools/uart_ctl.py. Lines look like ":bench 300"; replies start with '#'. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

void uart_ctrl_init(void);
/* call once per frame; runs any complete command line through handler */
void uart_ctrl_poll(bool (*handler)(const char *line));
/* "#DATA size crc32" followed by the raw bytes */
void uart_ctrl_send(const void *data, size_t size);

/* sampling profiler of both cores */
bool uart_ctrl_prof_start(void);
void uart_ctrl_prof_stop_and_dump(void);
