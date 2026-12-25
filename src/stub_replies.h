#ifndef CONNECTOR_STUB_REPLIES_H
#define CONNECTOR_STUB_REPLIES_H

#include <stdint.h>

#include "forebay/connector.h"
#include "stub_calls.h"

/** A failure's wait, present when `known` is 1. */
typedef struct stub_retry {
    int known;
    double milliseconds;
} stub_retry;

/** The canned reply as a whole response, freed with stub_response_release; NULL out of memory. */
forebay_ir_response *stub_canned_response(const char *model, const char *response_text);

void stub_response_release(const forebay_ir_response *response);

/** The canned reply as the six events of a streamed text message, freed with stub_stream_release; NULL out of memory. */
forebay_connector_stream *stub_canned_stream(const char *model, const char *response_text);

/** Hands the stream its call, which it ends at its release, and the wait before each of its events. */
void stub_stream_belongs_to(forebay_connector_stream *stream, stub_calls *calls, stub_call *call,
                            double milliseconds);

/**
 * Waits for the stream's next event, NULL once every event was read; `*cancelled` is 1, and the event NULL, as soon as
 * the stream's call was cancelled while events were left.
 */
const forebay_ir_event *stub_stream_next(forebay_connector_stream *stream, int *cancelled);

/** Frees the stream and ends its call. NULL does nothing. */
void stub_stream_release(forebay_connector_stream *stream);

/**
 * A failure of `status` whose JSON body names forebay's `reply_kind` (a forebay_reply_kind, by its name in
 * forebay/reply.h) and `message`, with a `retry-after` header in whole seconds when the wait is known. Freed with
 * stub_failure_release; NULL out of memory.
 */
forebay_ir_failure *stub_failure(uint32_t status, uint32_t reply_kind, const char *message, stub_retry retry);

void stub_failure_release(const forebay_ir_failure *failure);

#endif
