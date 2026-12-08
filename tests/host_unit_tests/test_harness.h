// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/* Minimal dependency-free unit test harness for host-built lib_xua tests. */
#ifndef TEST_HARNESS_H
#define TEST_HARNESS_H

#include <stdio.h>
#include <stdlib.h>

extern int th_failures;
extern int th_checks;
extern const char *th_current;

#define CHECK(cond) do { th_checks++; if (!(cond)) { th_failures++; \
    printf("  FAIL %s:%d [%s]: %s\n", __FILE__, __LINE__, th_current, #cond); } } while (0)

#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); th_checks++; \
    if (_a != _b) { th_failures++; \
    printf("  FAIL %s:%d [%s]: %s == %s (%lld != %lld)\n", __FILE__, __LINE__, th_current, #a, #b, _a, _b); } } while (0)

#define RUN(test) do { th_current = #test; int _f = th_failures; test(); \
    printf("%s %s\n", (th_failures == _f) ? "PASS" : "FAIL", #test); } while (0)

#endif
