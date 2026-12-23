#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "stub_clock.h"

#include <stdint.h>
#include <time.h>

#include "spisor/mutex.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#define MILLISECONDS_PER_SECOND 1000
#define NANOSECONDS_PER_MILLISECOND 1000000L
#define FILETIME_UNITS_PER_MILLISECOND 10000
#define FILETIME_MILLISECONDS_AT_THE_EPOCH 11644473600000.0
#define FRACTION_BITS 53

static spisor_mutex random_lock = SPISOR_MUTEX_INIT;
static uint64_t random_state;

#if defined(_WIN32)

double stub_clock_now(void) {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    uint64_t units = ((uint64_t)now.dwHighDateTime << 32) | now.dwLowDateTime;
    return (double)(units / FILETIME_UNITS_PER_MILLISECOND) - FILETIME_MILLISECONDS_AT_THE_EPOCH;
}

double stub_clock_steady(void) {
    LARGE_INTEGER ticks;
    LARGE_INTEGER ticks_per_second;
    QueryPerformanceCounter(&ticks);
    QueryPerformanceFrequency(&ticks_per_second);
    return (double)ticks.QuadPart * MILLISECONDS_PER_SECOND / (double)ticks_per_second.QuadPart;
}

void stub_clock_pause(unsigned milliseconds) {
    Sleep((DWORD)milliseconds);
}

#else

/** @implNote Not timespec_get, which macOS's headers hide once _POSIX_C_SOURCE asks for POSIX alone. */
static double milliseconds_on(clockid_t clock) {
    struct timespec now = {0, 0};
    clock_gettime(clock, &now);
    return (double)now.tv_sec * MILLISECONDS_PER_SECOND + (double)(now.tv_nsec / NANOSECONDS_PER_MILLISECOND);
}

double stub_clock_now(void) {
    return milliseconds_on(CLOCK_REALTIME);
}

double stub_clock_steady(void) {
    return milliseconds_on(CLOCK_MONOTONIC);
}

void stub_clock_pause(unsigned milliseconds) {
    struct timespec pause = {(time_t)(milliseconds / MILLISECONDS_PER_SECOND),
                             (long)(milliseconds % MILLISECONDS_PER_SECOND) * NANOSECONDS_PER_MILLISECOND};
    nanosleep(&pause, NULL);
}

#endif

/** xorshift64*, seeded from the clock: the dice need no strength, only spread. */
static uint64_t next_random(void) {
    if (random_state == 0) {
        random_state = (uint64_t)stub_clock_now() | 1u;
    }
    random_state ^= random_state >> 12;
    random_state ^= random_state << 25;
    random_state ^= random_state >> 27;
    return random_state * UINT64_C(2685821657736338717);
}

double stub_random_fraction(void) {
    spisor_mutex_lock(&random_lock);
    uint64_t bits = next_random() >> (64 - FRACTION_BITS);
    spisor_mutex_unlock(&random_lock);
    return (double)bits / (double)(UINT64_C(1) << FRACTION_BITS);
}
