#ifndef TERMINAL_TEST_SUITE_H
#define TERMINAL_TEST_SUITE_H

#include "core/terminal.h"
#undef NDEBUG
#include <assert.h>

void command(struct terminal *t, const char *line);
void test_config(void);
void test_monitor(void);
void test_modem(void);
void test_platform(void);
void test_ui(void);

#endif
