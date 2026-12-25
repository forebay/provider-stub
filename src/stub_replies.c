#include "stub_replies.h"

#include <math.h>
#include <string.h>

#include "cJSON.h"
#include "forebay/reply.h"
#include "spisor/allocation.h"
#include "stub_text.h"

#define CANNED_MESSAGE_ID "msg_stub_0001"
#define CANNED_STOP_REASON "end_turn"
#define BLANK_RESPONSE_TEXT "stub response"
#define INPUT_TOKENS 1
#define OUTPUT_TOKENS 12
#define EVENT_COUNT 6
#define MILLISECONDS_PER_SECOND 1000.0

typedef struct canned_response {
    forebay_ir_response response;
    forebay_ir_block block;
    forebay_ir_usage usage;
    char *model;
    char *text;
} canned_response;

struct forebay_connector_stream {
    forebay_ir_event events[EVENT_COUNT];
    forebay_ir_usage start_usage;
    forebay_ir_usage delta_usage;
    size_t next;
    char *model;
    char *text;
    stub_calls *calls;
    stub_call *call;
    double latency_milliseconds;
};

typedef struct stub_failure_block {
    forebay_ir_failure failure;
    forebay_pair headers[2];
    char *retry_after;
    char *body;
} stub_failure_block;

static forebay_ir_usage usage_of(uint64_t output_tokens) {
    forebay_ir_usage usage;
    memset(&usage, 0, sizeof usage);
    usage.size = (uint32_t)sizeof usage;
    usage.has_input_tokens = 1;
    usage.input_tokens = INPUT_TOKENS;
    usage.has_output_tokens = 1;
    usage.output_tokens = output_tokens;
    return usage;
}

/** The characters JavaScript's `trim` takes from a text's ends, in UTF-8: its white space and its line ends. */
static const char *const BLANKS[] = {
    "\t",           "\n",           "\v",           "\f",           "\r",           " ",
    "\xC2\xA0",     "\xE1\x9A\x80", "\xE2\x80\x80", "\xE2\x80\x81", "\xE2\x80\x82", "\xE2\x80\x83",
    "\xE2\x80\x84", "\xE2\x80\x85", "\xE2\x80\x86", "\xE2\x80\x87", "\xE2\x80\x88", "\xE2\x80\x89",
    "\xE2\x80\x8A", "\xE2\x80\xA8", "\xE2\x80\xA9", "\xE2\x80\xAF", "\xE2\x81\x9F", "\xE3\x80\x80",
    "\xEF\xBB\xBF",
};

/** The bytes of the blank `text` begins with, 0 when it begins with none. */
static size_t leading_blank(const char *text) {
    for (size_t index = 0; index < sizeof BLANKS / sizeof BLANKS[0]; index++) {
        size_t length = strlen(BLANKS[index]);
        if (strncmp(text, BLANKS[index], length) == 0) {
            return length;
        }
    }
    return 0;
}

static int is_blank(const char *text) {
    size_t blank;
    while ((blank = leading_blank(text)) > 0) {
        text += blank;
    }
    return *text == '\0';
}

/** "<text> (served by <model>)", a blank text read as BLANK_RESPONSE_TEXT; NULL out of memory. */
static char *served_text(const char *model, const char *response_text) {
    const char *text = is_blank(response_text) ? BLANK_RESPONSE_TEXT : response_text;
    return stub_text("%s (served by %s)", text, model);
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

static void fill_events(forebay_connector_stream *stream) {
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

forebay_connector_stream *stub_canned_stream(const char *model, const char *response_text) {
    forebay_connector_stream *stream = spisor_memory_allocate_zeroed(1, sizeof *stream);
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

void stub_stream_belongs_to(forebay_connector_stream *stream, stub_calls *calls, stub_call *call,
                            double milliseconds) {
    stream->calls = calls;
    stream->call = call;
    stream->latency_milliseconds = milliseconds;
    stub_calls_streams(calls, call);
}

const forebay_ir_event *stub_stream_next(forebay_connector_stream *stream, int *cancelled) {
    *cancelled = 0;
    if (stream->next == EVENT_COUNT) {
        return NULL;
    }
    *cancelled = !stub_calls_waited(stream->calls, stream->call, stream->latency_milliseconds);
    return *cancelled ? NULL : &stream->events[stream->next++];
}

void stub_stream_release(forebay_connector_stream *stream) {
    if (stream != NULL) {
        if (stream->call != NULL) {
            stub_calls_end(stream->calls, stream->call);
        }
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

/**
 * HTTP's `retry-after` takes whole seconds, so a wait is rounded up and a reset is never announced early. 0 out of
 * memory.
 */
static int add_retry_after(stub_failure_block *block, double milliseconds) {
    block->retry_after = stub_text("%.0f", ceil(milliseconds / MILLISECONDS_PER_SECOND));
    if (block->retry_after == NULL) {
        return 0;
    }
    block->headers[1].name = "retry-after";
    block->headers[1].value = block->retry_after;
    block->failure.has_retry_after = 1;
    block->failure.retry_after_milliseconds = milliseconds;
    return 1;
}

forebay_ir_failure *stub_failure(uint32_t status, uint32_t reply_kind, const char *message, stub_retry retry) {
    stub_failure_block *block = spisor_memory_allocate_zeroed(1, sizeof *block);
    if (block == NULL) {
        return NULL;
    }
    block->body = body_of(reply_kind, message);
    if (block->body == NULL || (retry.known && !add_retry_after(block, retry.milliseconds))) {
        stub_failure_release(&block->failure);
        return NULL;
    }
    block->headers[0].name = "content-type";
    block->headers[0].value = "application/json";
    block->failure.size = (uint32_t)sizeof block->failure;
    block->failure.status = status;
    block->failure.headers = block->headers;
    block->failure.header_count = retry.known ? 2 : 1;
    block->failure.body = block->body;
    return &block->failure;
}

void stub_failure_release(const forebay_ir_failure *failure) {
    stub_failure_block *block = (stub_failure_block *)failure;
    if (block != NULL) {
        cJSON_free(block->body);
        spisor_memory_release(block->retry_after);
        spisor_memory_release(block);
    }
}
