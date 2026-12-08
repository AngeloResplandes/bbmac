// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
/* Spin-then-wait, QoS and environment helpers of host/bbgpu_shared.h, and the fault record's push
 * time. Built for both architectures (build_macos.sh --test).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "host/bbgpu_shared.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

static uint32_t *word; /* in a shared mapping: the helpers wait with OS_SYNC_WAIT_ON_ADDRESS_SHARED */

static void *changer(void *unused) {
    (void)unused;
    const struct timespec t = {0, 2000000}; /* 2 ms */
    nanosleep(&t, NULL);
    __atomic_store_n(word, 1, __ATOMIC_RELEASE);
    bbgpu_wake_word(word);
    return NULL;
}

int main(void) {
    word = mmap(NULL, 16384, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    assert(word != MAP_FAILED);
    /* Changed already: 0 at once, with or without a spin. */
    *word = 5;
    assert(bbgpu_wait_word_spin(word, 4, 1000000, 0) == 0);
    assert(bbgpu_wait_word_spin(word, 4, 1000000, 50000) == 0);
    /* Unchanged: -1 once the spin (1 ms) and the timeout (3 ms) have passed. */
    *word = 0;
    const uint64_t t0 = bbgpu_now_ns();
    assert(bbgpu_wait_word_spin(word, 0, 3000000, 1000000) == -1);
    assert(bbgpu_now_ns() - t0 >= 3000000);
    /* Changed by another thread after the spin: woken, 0. */
    pthread_t thread;
    pthread_create(&thread, NULL, changer, NULL);
    assert(bbgpu_wait_word_spin(word, 0, UINT64_C(1000000000), 100000) == 0);
    pthread_join(thread, NULL);
    assert(*word == 1);
    /* QoS names. */
    assert(bbgpu_qos_parse(NULL, QOS_CLASS_BACKGROUND) == QOS_CLASS_BACKGROUND);
    assert(bbgpu_qos_parse("utility", QOS_CLASS_BACKGROUND) == QOS_CLASS_UTILITY);
    assert(bbgpu_qos_parse("initiated", QOS_CLASS_BACKGROUND) == QOS_CLASS_USER_INITIATED);
    assert(bbgpu_qos_parse("interactive", QOS_CLASS_UNSPECIFIED) == QOS_CLASS_USER_INTERACTIVE);
    assert(bbgpu_qos_parse("background", QOS_CLASS_UNSPECIFIED) == QOS_CLASS_BACKGROUND);
    assert(bbgpu_qos_parse("fast", QOS_CLASS_UTILITY) == QOS_CLASS_UTILITY);
    bbgpu_qos_apply_env("BB_TEST_QOS_UNSET", QOS_CLASS_UNSPECIFIED); /* leaves the thread alone */
    setenv("BB_TEST_QOS", "utility", 1);
    bbgpu_qos_apply_env("BB_TEST_QOS", QOS_CLASS_UNSPECIFIED);
    assert(qos_class_self() == QOS_CLASS_UTILITY);
    /* Microseconds from the environment. */
    setenv("BB_TEST_US", "25", 1);
    assert(bbgpu_env_us_ns("BB_TEST_US") == 25000);
    setenv("BB_TEST_US", "-3", 1);
    assert(bbgpu_env_us_ns("BB_TEST_US") == 0);
    unsetenv("BB_TEST_US");
    assert(bbgpu_env_us_ns("BB_TEST_US") == 0);
    /* The fault record carries its push time and stays 8-byte sized. */
    const BbGpuFault fault = {{BBGPU_REC_FAULT, sizeof(BbGpuFault)}, UINT64_C(0x7000001000), 3, 1, 123};
    assert(fault.pushed_ns == 123 && sizeof(BbGpuFault) % 8 == 0);
    puts("PASS: fault wait helpers");
    return 0;
}
