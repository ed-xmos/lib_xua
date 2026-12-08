// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include "test_harness.h"

int th_failures = 0;
int th_checks = 0;
const char *th_current = "";

void run_pkt_fifo_tests(void);
void run_stream_tests(void);
void run_feedback_tests(void);
void run_threaded_tests(void);
void run_feedback_tests2(void);
void run_feedback_tests3(void);
void run_descriptor_tests(void);
void run_volume_tests(void);
void run_descriptor_tests2(void);
void run_uac1_tests(void);

int main(void)
{
    run_pkt_fifo_tests();
    run_stream_tests();
    run_feedback_tests();
    run_feedback_tests2();
    run_feedback_tests3();
    run_descriptor_tests();
    run_volume_tests();
    run_descriptor_tests2();
    run_uac1_tests();
    run_threaded_tests();
    printf("\n%d checks, %d failures\n", th_checks, th_failures);
    return th_failures ? 1 : 0;
}
