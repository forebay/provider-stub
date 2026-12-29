/**
 * @file
 * src/stub_calls.c alone, on clocks of the test's: time passes only as the wait pauses, and the system's time is set
 * while it waits.
 */

#include "stub_check.h"
#include "stub_calls.h"
#include "stub_clock.h"

#define WAIT_MILLISECONDS 200.0
#define HOUR_MILLISECONDS 3600000.0
#define MOST_MILLISECONDS 10000.0

static double passed;
static double set_by;

/** The system's time, set by `set_by` once the wait has begun. */
double stub_clock_now(void) {
    return passed + (passed > 0 ? set_by : 0);
}

double stub_clock_steady(void) {
    return passed;
}

/** Ends a wait that would go on for ever, so a failure is reported and not hung on. */
void stub_clock_pause(unsigned milliseconds) {
    passed += milliseconds;
    if (passed > MOST_MILLISECONDS) {
        set_by = 2 * HOUR_MILLISECONDS;
    }
}

static void waits_as_long_as_asked_when_the_system_time_is_set(double by, const char *label) {
    passed = 0;
    set_by = by;
    stub_calls *calls = stub_calls_create();
    stub_call *call = stub_calls_begin(calls, 1);
    CHECK(stub_calls_waited(calls, call, WAIT_MILLISECONDS) == 1);
    if (passed < WAIT_MILLISECONDS || passed > WAIT_MILLISECONDS + 20) {
        check_fail(label, "a wait of %.0f ms took %.0f ms", WAIT_MILLISECONDS, passed);
    }
    stub_calls_end(calls, call);
    stub_calls_free(calls);
}

int main(void) {
    waits_as_long_as_asked_when_the_system_time_is_set(0, "the time left alone");
    waits_as_long_as_asked_when_the_system_time_is_set(-HOUR_MILLISECONDS, "the time set back");
    waits_as_long_as_asked_when_the_system_time_is_set(HOUR_MILLISECONDS, "the time set forward");
    return check_summary("calls_test");
}
