#include "stub_calls.h"

#include "spisor/allocation.h"
#include "spisor/mutex.h"
#include "stub_clock.h"

/** How often a wait looks whether its call was cancelled. */
#define WAIT_SLICE_MILLISECONDS 10

struct stub_call {
    uint64_t token;
    int cancelled;
    stub_call *next;
};

struct stub_calls {
    spisor_mutex lock;
    stub_call *newest;
};

stub_calls *stub_calls_create(void) {
    stub_calls *calls = spisor_memory_allocate_zeroed(1, sizeof *calls);
    if (calls != NULL) {
        spisor_mutex unheld = SPISOR_MUTEX_INIT;
        calls->lock = unheld;
    }
    return calls;
}

void stub_calls_free(stub_calls *calls) {
    spisor_memory_release(calls);
}

stub_call *stub_calls_begin(stub_calls *calls, uint64_t token) {
    stub_call *call = spisor_memory_allocate_zeroed(1, sizeof *call);
    if (call == NULL) {
        return NULL;
    }
    call->token = token;
    spisor_mutex_lock(&calls->lock);
    call->next = calls->newest;
    calls->newest = call;
    spisor_mutex_unlock(&calls->lock);
    return call;
}

void stub_calls_end(stub_calls *calls, stub_call *call) {
    spisor_mutex_lock(&calls->lock);
    for (stub_call **link = &calls->newest; *link != NULL; link = &(*link)->next) {
        if (*link == call) {
            *link = call->next;
            break;
        }
    }
    spisor_mutex_unlock(&calls->lock);
    spisor_memory_release(call);
}

void stub_calls_cancel(stub_calls *calls, uint64_t token) {
    spisor_mutex_lock(&calls->lock);
    for (stub_call *call = calls->newest; call != NULL; call = call->next) {
        if (call->token == token) {
            call->cancelled = 1;
            break;
        }
    }
    spisor_mutex_unlock(&calls->lock);
}

int stub_calls_cancelled(stub_calls *calls, const stub_call *call) {
    spisor_mutex_lock(&calls->lock);
    int cancelled = call->cancelled;
    spisor_mutex_unlock(&calls->lock);
    return cancelled;
}

int stub_calls_waited(stub_calls *calls, const stub_call *call, double milliseconds) {
    double until = stub_clock_now() + milliseconds;
    for (double left = milliseconds; left > 0; left = until - stub_clock_now()) {
        if (stub_calls_cancelled(calls, call)) {
            return 0;
        }
        stub_clock_pause(left < WAIT_SLICE_MILLISECONDS ? (unsigned)left + 1 : WAIT_SLICE_MILLISECONDS);
    }
    return !stub_calls_cancelled(calls, call);
}
