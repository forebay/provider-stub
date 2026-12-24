#include "stub_calls.h"

#include <stddef.h>

#include "spisor/allocation.h"
#include "spisor/mutex.h"
#include "stub_clock.h"

/** How often a wait looks whether what it waits for came. */
#define WAIT_SLICE_MILLISECONDS 10

struct stub_call {
    uint64_t token;
    int cancelled;
    int streams;
    stub_call *next;
};

struct stub_calls {
    spisor_mutex lock;
    stub_call *newest;
    size_t running;
    int closed;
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

int stub_calls_enter(stub_calls *calls) {
    spisor_mutex_lock(&calls->lock);
    int entered = !calls->closed;
    calls->running += (size_t)entered;
    spisor_mutex_unlock(&calls->lock);
    return entered;
}

void stub_calls_leave(stub_calls *calls) {
    spisor_mutex_lock(&calls->lock);
    calls->running--;
    spisor_mutex_unlock(&calls->lock);
}

static void refuse_and_cancel_all(stub_calls *calls) {
    spisor_mutex_lock(&calls->lock);
    calls->closed = 1;
    for (stub_call *call = calls->newest; call != NULL; call = call->next) {
        call->cancelled = call->cancelled || !call->streams;
    }
    spisor_mutex_unlock(&calls->lock);
}

static int any_running(stub_calls *calls) {
    spisor_mutex_lock(&calls->lock);
    int running = calls->running > 0;
    spisor_mutex_unlock(&calls->lock);
    return running;
}

/** @implNote The wait has no bound, as the host's own for an idle connector: a call left behind reads freed memory. */
void stub_calls_close(stub_calls *calls) {
    refuse_and_cancel_all(calls);
    while (any_running(calls)) {
        stub_clock_pause(WAIT_SLICE_MILLISECONDS);
    }
}

stub_call *stub_calls_begin(stub_calls *calls, uint64_t token) {
    stub_call *call = spisor_memory_allocate_zeroed(1, sizeof *call);
    if (call == NULL) {
        return NULL;
    }
    call->token = token;
    spisor_mutex_lock(&calls->lock);
    call->cancelled = calls->closed;
    call->next = calls->newest;
    calls->newest = call;
    spisor_mutex_unlock(&calls->lock);
    return call;
}

void stub_calls_streams(stub_calls *calls, stub_call *call) {
    spisor_mutex_lock(&calls->lock);
    call->streams = 1;
    spisor_mutex_unlock(&calls->lock);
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
    double until = stub_clock_steady() + milliseconds;
    for (double left = milliseconds; left > 0; left = until - stub_clock_steady()) {
        if (stub_calls_cancelled(calls, call)) {
            return 0;
        }
        stub_clock_pause(left < WAIT_SLICE_MILLISECONDS ? (unsigned)left + 1 : WAIT_SLICE_MILLISECONDS);
    }
    return !stub_calls_cancelled(calls, call);
}
