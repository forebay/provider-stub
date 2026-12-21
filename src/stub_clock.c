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
#define FRACTION_BITS 53

static spisor_mutex random_lock = SPISOR_MUTEX_INIT;
static uint64_t random_state;

double stub_clock_now(void) {
    struct timespec now;
    if (timespec_get(&now, TIME_UTC) != TIME_UTC) {
        return (double)time(NULL) * MILLISECONDS_PER_SECOND;
    }
    return (double)now.tv_sec * MILLISECONDS_PER_SECOND + (double)(now.tv_nsec / NANOSECONDS_PER_MILLISECOND);
}

void stub_clock_pause(unsigned milliseconds) {
#if defined(_WIN32)
    Sleep((DWORD)milliseconds);
#else
    struct timespec pause = {(time_t)(milliseconds / MILLISECONDS_PER_SECOND),
                             (long)(milliseconds % MILLISECONDS_PER_SECOND) * NANOSECONDS_PER_MILLISECOND};
    nanosleep(&pause, NULL);
#endif
}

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
