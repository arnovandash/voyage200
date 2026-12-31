/* Loading and running V2X programs (format in tools/mkv2x.py, interface in api.h). */
#pragma once
#include <stdint.h>

/* Errors from exec_load / exec_run (V2L statuses and link errors pass through unchanged). */
enum { EXEC_EFORMAT = -100, EXEC_EBIG = -101, EXEC_EABORT = -103 };

extern volatile uint8_t exec_running;

/* Loads NAME into the program area. Returns 0, an exec error, or a file error. */
int exec_load(const char *name);

/* Runs the last loaded program; returns its exit code. */
int exec_run(const char *arg);

const char *exec_error(int e);

/* The free RAM programs are loaded into, for `about` and the tests. */
uint32_t exec_area_start(void);
uint32_t exec_area_end(void);
