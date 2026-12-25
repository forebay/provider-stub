#ifndef CONNECTOR_STUB_SERVE_H
#define CONNECTOR_STUB_SERVE_H

#include "stub_connector.h"

#define STUB_CANCELLED_MESSAGE "connector-stub's call was cancelled before it was served"

/** What a stream whose call was cancelled ends in. */
#define STUB_STREAM_CANCELLED_MESSAGE "connector-stub's stream was cancelled before its end"

/**
 * Serves one request on an account the pool hands out into the empty `answer`, whose response, failure and message
 * are freed by stub_serve_release. A stream it answers takes `call`, which the caller ends otherwise. OUT_OF_MEMORY
 * with the answer left empty.
 */
spisor_status stub_serve(const stub_connector *connector, stub_call *call,
                         const forebay_connector_handle_argument *argument, forebay_connector_handle_answer *answer);

/** Answers THROWN with STUB_ENDED_MESSAGE, reaching for nothing of a connector; OUT_OF_MEMORY with the answer empty. */
spisor_status stub_serve_ended(forebay_connector_handle_answer *answer);

/** Frees what stub_serve filled, never the stream, and leaves the answer empty. */
void stub_serve_release(forebay_connector_handle_answer *answer);

#endif
