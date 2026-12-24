#ifndef CONNECTOR_STUB_CALLS_H
#define CONNECTOR_STUB_CALLS_H

#include <stdint.h>

/** What a call that comes after stub_calls_close is told. */
#define STUB_ENDED_MESSAGE "connector-stub was deactivated and serves no more calls"

/** One call under the token its handle argument carried, until it answered or the stream it answered is released. */
typedef struct stub_call stub_call;

/**
 * How many calls run in the plugin now, so a deactivation can wait for them, and the calls by token, so `cancel` can
 * end the one it names from any thread. The most recent call registered under a token is the one a cancellation of it
 * reaches.
 */
typedef struct stub_calls stub_calls;

/** An empty table; NULL out of memory. */
stub_calls *stub_calls_create(void);

/** Frees the table once nobody can enter it any more; every call must have left. NULL does nothing. */
void stub_calls_free(stub_calls *calls);

/**
 * Lets a call in, before it reaches for anything a deactivation frees: 1, and stub_calls_leave ends it; 0 once the
 * table is closed, and the call answers STUB_ENDED_MESSAGE at once.
 */
int stub_calls_enter(stub_calls *calls);

/** The call that entered reaches for nothing a deactivation frees from here on. */
void stub_calls_leave(stub_calls *calls);

/** Lets no further call in, cancels every one that has not answered and returns once each has left. */
void stub_calls_close(stub_calls *calls);

/** Registers a call that entered under `token`, cancelled already once the table is closed; NULL out of memory. */
stub_call *stub_calls_begin(stub_calls *calls, uint64_t token);

/** Notes that the call answered with a stream, which a deactivation leaves whole and only a cancellation ends. */
void stub_calls_streams(stub_calls *calls, stub_call *call);

/** Forgets a call and frees it, once it answered, or once its stream is released. */
void stub_calls_end(stub_calls *calls, stub_call *call);

/** Marks the most recent call under `token` cancelled; a token no call carries does nothing. */
void stub_calls_cancel(stub_calls *calls, uint64_t token);

/** Whether the call was cancelled. */
int stub_calls_cancelled(stub_calls *calls, const stub_call *call);

/** Waits `milliseconds`, answering 0 as soon as the call is cancelled and 1 once the wait ran out. */
int stub_calls_waited(stub_calls *calls, const stub_call *call, double milliseconds);

#endif
