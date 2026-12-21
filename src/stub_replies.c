#include "stub_replies.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "forebay/reply.h"
#include "spisor/allocation.h"

#define CANNED_MESSAGE_ID "msg_stub_0001"
#define CANNED_STOP_REASON "end_turn"
#define BLANK_RESPONSE_TEXT "stub response"
#define INPUT_TOKENS 1
#define OUTPUT_TOKENS 12
#define EVENT_COUNT 6
#define RETRY_AFTER_BYTES 32
#define MILLISECONDS_PER_SECOND 1000.0

typedef struct canned_response {
    forebay_ir_response response;
    forebay_ir_block block;
    forebay_ir_usage usage;
    char *model;
    char *text;
} canned_response;

struct forebay_provider_stream {
    forebay_ir_event events[EVENT_COUNT];
    forebay_ir_usage start_usage;
    forebay_ir_usage delta_usage;
    size_t next;
    char *model;
    char *text;
};

typedef struct stub_failure_block {
    forebay_ir_failure failure;
    forebay_pair headers[2];
    char retry_after[RETRY_AFTER_BYTES];
    char *body;
} stub_failure_block;

static forebay_ir_usage usage_of(uint64_t output_tokens) {
    forebay_ir_usage usage;
    memset(&usage, 0, sizeof usage);
    usage.has_input_tokens = 1;
    usage.input_tokens = INPUT_TOKENS;
    usage.has_output_tokens = 1;
    usage.output_tokens = output_tokens;
    return usage;
}

static int is_blank(const char *text) {
    for (; *text != '\0'; text++) {
        if (!isspace((unsigned char)*text)) {
            return 0;
        }
    }
    return 1;
}

/** "<text> (served by <model>)", a blank text read as BLANK_RESPONSE_TEXT; NULL out of memory. */
static char *served_text(const char *model, const char *response_text) {
    const char *text = is_blank(response_text) ? BLANK_RESPONSE_TEXT : response_text;
    size_t capacity = strlen(text) + strlen(model) + sizeof " (served by )";
    char *served = spisor_memory_allocate(capacity);
    if (served != NULL) {
        snprintf(served, capacity, "%s (served by %s)", text, model);
    }
    return served;
}

forebay_ir_response *stub_canned_response(const char *model, const char *response_text) {
    canned_response *canned = spisor_memory_allocate_zeroed(1, sizeof *canned);
    if (canned == NULL) {
        return NULL;
    }
    canned->model = spisor_memory_duplicate_text(model);
    canned->text = served_text(model, response_text);
    if (canned->model == NULL || canned->text == NULL) {
        stub_response_release(&canned->response);
        return NULL;
    }
    canned->block.kind = FOREBAY_IR_BLOCK_TEXT;
    canned->block.text = canned->text;
    canned->usage = usage_of(OUTPUT_TOKENS);
    canned->response.size = (uint32_t)sizeof canned->response;
    canned->response.id = CANNED_MESSAGE_ID;
    canned->response.model = canned->model;
    canned->response.stop_reason = CANNED_STOP_REASON;
    canned->response.content = &canned->block;
    canned->response.content_count = 1;
    canned->response.usage = &canned->usage;
    return &canned->response;
}

void stub_response_release(const forebay_ir_response *response) {
    canned_response *canned = (canned_response *)response;
    if (canned != NULL) {
        spisor_memory_release(canned->model);
        spisor_memory_release(canned->text);
        spisor_memory_release(canned);
    }
}

static void fill_events(forebay_provider_stream *stream) {
    forebay_ir_event *events = stream->events;
    stream->start_usage = usage_of(0);
    stream->delta_usage = usage_of(OUTPUT_TOKENS);
    events[0].kind = FOREBAY_IR_EVENT_MESSAGE_START;
    events[0].id = CANNED_MESSAGE_ID;
    events[0].model = stream->model;
    events[0].role = "assistant";
    events[0].usage = &stream->start_usage;
    events[1].kind = FOREBAY_IR_EVENT_CONTENT_BLOCK_START;
    events[1].block_kind = FOREBAY_IR_BLOCK_TEXT;
    events[2].kind = FOREBAY_IR_EVENT_TEXT_DELTA;
    events[2].text = stream->text;
    events[3].kind = FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP;
    events[4].kind = FOREBAY_IR_EVENT_MESSAGE_DELTA;
    events[4].stop_reason = CANNED_STOP_REASON;
    events[4].usage = &stream->delta_usage;
    events[5].kind = FOREBAY_IR_EVENT_MESSAGE_STOP;
}

forebay_provider_stream *stub_canned_stream(const char *model, const char *response_text) {
    forebay_provider_stream *stream = spisor_memory_allocate_zeroed(1, sizeof *stream);
    if (stream == NULL) {
        return NULL;
    }
    stream->model = spisor_memory_duplicate_text(model);
    stream->text = served_text(model, response_text);
    if (stream->model == NULL || stream->text == NULL) {
        stub_stream_release(stream);
        return NULL;
    }
    fill_events(stream);
    return stream;
}

const forebay_ir_event *stub_stream_next(forebay_provider_stream *stream) {
    return stream->next < EVENT_COUNT ? &stream->events[stream->next++] : NULL;
}

void stub_stream_release(forebay_provider_stream *stream) {
    if (stream != NULL) {
        spisor_memory_release(stream->model);
        spisor_memory_release(stream->text);
        spisor_memory_release(stream);
    }
}

static const char *reply_kind_name(uint32_t reply_kind) {
    switch (reply_kind) {
    case FOREBAY_REPLY_PROXY_ERROR:
        return "FOREBAY_REPLY_PROXY_ERROR";
    case FOREBAY_REPLY_API_ERROR:
        return "FOREBAY_REPLY_API_ERROR";
    case FOREBAY_REPLY_RATE_LIMITED:
        return "FOREBAY_REPLY_RATE_LIMITED";
    case FOREBAY_REPLY_INVALID_REQUEST:
        return "FOREBAY_REPLY_INVALID_REQUEST";
    default:
        return "FOREBAY_REPLY_PROVIDER_FAILURE";
    }
}

/** `{"reply_kind": <name>, "message": <message>}`, freed with cJSON_free; NULL out of memory. */
static char *body_of(uint32_t reply_kind, const char *message) {
    cJSON *body = cJSON_CreateObject();
    char *text = NULL;
    if (body != NULL && cJSON_AddStringToObject(body, "reply_kind", reply_kind_name(reply_kind)) != NULL &&
        cJSON_AddStringToObject(body, "message", message) != NULL) {
        text = cJSON_PrintUnformatted(body);
    }
    cJSON_Delete(body);
    return text;
}

/** HTTP's `retry-after` takes whole seconds, so a wait is rounded up and a reset is never announced early. */
static void add_retry_after(stub_failure_block *block, double milliseconds) {
    snprintf(block->retry_after, sizeof block->retry_after, "%.0f", ceil(milliseconds / MILLISECONDS_PER_SECOND));
    block->headers[1].name = "retry-after";
    block->headers[1].value = block->retry_after;
    block->failure.header_count = 2;
    block->failure.has_retry_after = 1;
    block->failure.retry_after_milliseconds = milliseconds;
}

forebay_ir_failure *stub_failure(uint32_t status, uint32_t reply_kind, const char *message, stub_retry retry) {
    stub_failure_block *block = spisor_memory_allocate_zeroed(1, sizeof *block);
    if (block == NULL) {
        return NULL;
    }
    block->body = body_of(reply_kind, message);
    if (block->body == NULL) {
        spisor_memory_release(block);
        return NULL;
    }
    block->headers[0].name = "content-type";
    block->headers[0].value = "application/json";
    block->failure.size = (uint32_t)sizeof block->failure;
    block->failure.status = status;
    block->failure.headers = block->headers;
    block->failure.header_count = 1;
    block->failure.body = block->body;
    if (retry.known) {
        add_retry_after(block, retry.milliseconds);
    }
    return &block->failure;
}

void stub_failure_release(const forebay_ir_failure *failure) {
    stub_failure_block *block = (stub_failure_block *)failure;
    if (block != NULL) {
        cJSON_free(block->body);
        spisor_memory_release(block);
    }
}
