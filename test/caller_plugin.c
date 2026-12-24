/**
 * @file
 * A test-only C plugin consuming `forebay.connector`, as a proxy does, so the proof calls the stub across the real host.
 * Each service its manifest provides is registered as methods whose answers are one line of text: `count` the
 * implementations the host verified, `models` the first one's catalog, `handle` one request (`stream` "yes" to ask for
 * a stream) summarised, and `cancel-during-latency` a request with token 7 cancelled from another thread after 300 ms.
 */

#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <weivel/c/context.h>
#include <weivel/c/context/operations.h>
#include <weivel/c/host/entry.h>

#include "connector_call.h"
#include "forebay/connector.h"
#include "threads.h"

#if defined(_WIN32)
#define CALLER_EXPORT __declspec(dllexport)
#define pause_milliseconds(milliseconds) Sleep(milliseconds)
#else
#include <time.h>
#define CALLER_EXPORT __attribute__((visibility("default")))
static void pause_milliseconds(long milliseconds) {
    struct timespec pause = {milliseconds / 1000, (milliseconds % 1000) * 1000000L};
    nanosleep(&pause, NULL);
}
#endif

#define CAPABILITY "forebay.connector"
#define OPERATION_COUNT 4
#define MOST_ACTIVATIONS 8
#define LINE_BYTES 8192
#define SAID_BYTES 4096
#define CANCELLED_TOKEN 7
#define CANCEL_AFTER_MILLISECONDS 300

typedef struct activation {
    weivel_c_context *context;
    weivel_c_operation operations[OPERATION_COUNT];
    const weivel_c_operation *listed[OPERATION_COUNT];
    weivel_c_methods methods;
} activation;

static activation *activations[MOST_ACTIVATIONS];

static void release_text(void *data, weivel_c_operation_answer *answer) {
    free(data);
    answer->result.text = NULL;
}

static weivel_c_status answer_text(weivel_c_operation_answer *answer, char *text) {
    answer->result.kind = WEIVEL_STANDARD_VALUE_TEXT;
    answer->result.text = text;
    answer->result.length = strlen(text);
    answer->release = release_text;
    answer->release_data = text;
    return WEIVEL_C_STATUS_OK;
}

static weivel_c_status fail(weivel_c_operation_answer *answer, const char *reason) {
    answer->reason = reason;
    return WEIVEL_C_STATUS_FAILED;
}

static int argument_is(const weivel_standard_value *arguments, const char *key, const char *expected) {
    for (size_t index = 0; arguments->kind == WEIVEL_STANDARD_VALUE_RECORD && index < arguments->count; index++) {
        const weivel_standard_entry *entry = &arguments->entries[index];
        if (strcmp(entry->key, key) == 0 && entry->value.kind == WEIVEL_STANDARD_VALUE_TEXT) {
            return strcmp(entry->value.text, expected) == 0;
        }
    }
    return 0;
}

/** The first verified connector, into `*connector` with `list` holding it until released; 0 when there is none. */
static int first_connector(const activation *self, weivel_c_implementations *list,
                          const forebay_connector_definition **connector) {
    weivel_c_implementations empty = WEIVEL_INIT(weivel_c_implementations);
    *list = empty;
    if (weivel_c_context_all_capabilities(self->context, CAPABILITY, list, NULL) != WEIVEL_C_STATUS_OK ||
        list->count == 0) {
        return 0;
    }
    *connector = list->items[0];
    return 1;
}

static weivel_c_status count(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    (void)arguments;
    const activation *self = data;
    weivel_c_implementations list = WEIVEL_INIT(weivel_c_implementations);
    if (weivel_c_context_all_capabilities(self->context, CAPABILITY, &list, NULL) != WEIVEL_C_STATUS_OK) {
        return fail(answer, "the capability cannot be listed");
    }
    char *text = malloc(64);
    snprintf(text, 64, "%u providers", (unsigned)list.count);
    weivel_c_implementations_release(&list);
    return answer_text(answer, text);
}

static weivel_c_status models(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    (void)arguments;
    weivel_c_implementations list;
    const forebay_connector_definition *connector = NULL;
    if (!first_connector(data, &list, &connector)) {
        weivel_c_implementations_release(&list);
        return fail(answer, "no provider is verified");
    }
    forebay_connector_models_answer catalog = SPISOR_INIT(forebay_connector_models_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    char *text = malloc(LINE_BYTES);
    if (connector->models(connector->context, &catalog, &refusal) == SPISOR_OK) {
        snprintf(text, LINE_BYTES, "%s:", catalog.provider);
        for (size_t index = 0; index < catalog.model_count; index++) {
            snprintf(text + strlen(text), LINE_BYTES - strlen(text), " %s", catalog.models[index].id);
        }
        connector->release_models_answer(connector->context, &catalog);
    } else {
        snprintf(text, LINE_BYTES, "refused: %s", refusal.detail == NULL ? "-" : refusal.detail);
    }
    connector->release_refusal(connector->context, &refusal);
    weivel_c_implementations_release(&list);
    return answer_text(answer, text);
}

static void summarise_stream(const forebay_connector_definition *connector, forebay_connector_stream *stream,
                             char *text) {
    size_t events = 0;
    char said[SAID_BYTES] = "";
    const char *failure = "";
    for (;;) {
        forebay_connector_next_answer next = SPISOR_INIT(forebay_connector_next_answer);
        if (connector_next(connector, stream, &next) != SPISOR_OK ||
            next.kind != FOREBAY_CONNECTOR_NEXT_EVENT) {
            failure = next.kind == FOREBAY_CONNECTOR_NEXT_FAILURE ? next.failure : "";
            break;
        }
        events++;
        if (next.event->text != NULL) {
            snprintf(said + strlen(said), sizeof said - strlen(said), "%s", next.event->text);
        }
    }
    snprintf(text, LINE_BYTES, "stream of %zu events: %s%s", events, said, failure);
    connector->release_stream(connector->context, stream);
}

static void summarise(const forebay_connector_definition *connector, spisor_status status,
                      forebay_connector_handle_answer *served, char *text) {
    if (status != SPISOR_OK) {
        snprintf(text, LINE_BYTES, "status %d", (int)status);
    } else if (served->kind == FOREBAY_CONNECTOR_HANDLE_RESPONSE) {
        snprintf(text, LINE_BYTES, "response: %s", served->response->content[0].text);
    } else if (served->kind == FOREBAY_CONNECTOR_HANDLE_FAILURE) {
        const forebay_ir_failure *failure = served->failure;
        snprintf(text, LINE_BYTES, "failure %u retry %s %.0f: %s", failure->status,
                 failure->has_retry_after ? "after" : "unknown", failure->retry_after_milliseconds, failure->body);
    } else if (served->kind == FOREBAY_CONNECTOR_HANDLE_STREAM) {
        summarise_stream(connector, served->stream, text);
    } else {
        snprintf(text, LINE_BYTES, "thrown: %s", served->message == NULL ? "-" : served->message);
    }
}

/** One request to `connector`, its answer summarised into `text`. */
static void request_once(const forebay_connector_definition *connector, uint64_t token, uint32_t stream, char *text) {
    forebay_ir_request request;
    memset(&request, 0, sizeof request);
    request.size = (uint32_t)sizeof request;
    request.model = "stub-model";
    request.stream = stream;
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    argument.request = &request;
    argument.token = token;
    forebay_connector_handle_answer served = SPISOR_INIT(forebay_connector_handle_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = connector->handle(connector->context, &argument, &served, &refusal);
    summarise(connector, status, &served, text);
    connector->release_handle_answer(connector->context, &served);
    connector->release_refusal(connector->context, &refusal);
}

static weivel_c_status handle(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    weivel_c_implementations list;
    const forebay_connector_definition *connector = NULL;
    if (!first_connector(data, &list, &connector)) {
        weivel_c_implementations_release(&list);
        return fail(answer, "no provider is verified");
    }
    char *text = malloc(LINE_BYTES);
    request_once(connector, 1, argument_is(arguments, "stream", "yes"), text);
    weivel_c_implementations_release(&list);
    return answer_text(answer, text);
}

typedef struct cancelled_request {
    const forebay_connector_definition *connector;
    char text[LINE_BYTES];
} cancelled_request;

static void request_on_thread(void *data) {
    cancelled_request *call = data;
    request_once(call->connector, CANCELLED_TOKEN, 0, call->text);
}

static weivel_c_status cancel_during_latency(void *data, const weivel_standard_value *arguments,
                                             weivel_c_operation_answer *answer) {
    (void)arguments;
    weivel_c_implementations list;
    cancelled_request *call = calloc(1, sizeof *call);
    test_thread thread;
    if (!first_connector(data, &list, &call->connector) || !start_test_thread(&thread, request_on_thread, call)) {
        weivel_c_implementations_release(&list);
        free(call);
        return fail(answer, "no provider is verified");
    }
    pause_milliseconds(CANCEL_AFTER_MILLISECONDS);
    forebay_connector_cancel_argument cancel = SPISOR_INIT(forebay_connector_cancel_argument);
    cancel.token = CANCELLED_TOKEN;
    call->connector->cancel(call->connector->context, &cancel, NULL);
    join_test_thread(&thread);
    char *text = malloc(LINE_BYTES);
    snprintf(text, LINE_BYTES, "%s", call->text);
    free(call);
    weivel_c_implementations_release(&list);
    return answer_text(answer, text);
}

static void describe_methods(activation *self) {
    static const char *const NAMES[OPERATION_COUNT] = {"count", "models", "handle", "cancel-during-latency"};
    static const weivel_c_operation_function CALLS[OPERATION_COUNT] = {count, models, handle, cancel_during_latency};
    for (size_t index = 0; index < OPERATION_COUNT; index++) {
        self->operations[index].size = (uint32_t)sizeof self->operations[index];
        self->operations[index].name = NAMES[index];
        self->operations[index].call = CALLS[index];
        self->operations[index].data = self;
        self->listed[index] = &self->operations[index];
    }
    self->methods.size = (uint32_t)sizeof self->methods;
    self->methods.operations = self->listed;
    self->methods.count = OPERATION_COUNT;
}

static int keep(activation *self) {
    for (size_t index = 0; index < MOST_ACTIVATIONS; index++) {
        if (activations[index] == NULL) {
            activations[index] = self;
            return 1;
        }
    }
    return 0;
}

static uint32_t activate(void *data, weivel_c_context *context, weivel_c_completion *completion, const char **reason) {
    (void)data;
    (void)completion;
    const weivel_manifest *manifest = NULL;
    activation *self = calloc(1, sizeof *self);
    if (self == NULL || !keep(self) || weivel_c_context_manifest(context, &manifest) != WEIVEL_C_STATUS_OK) {
        free(self);
        *reason = "the caller could not be activated";
        return WEIVEL_C_ENTRY_FAILED;
    }
    self->context = context;
    describe_methods(self);
    for (uint32_t index = 0; index < manifest->services.provides.count; index++) {
        if (weivel_c_context_register_methods(context, manifest->services.provides.items[index].id, &self->methods,
                                              NULL, NULL, NULL) != WEIVEL_C_STATUS_OK) {
            *reason = "a service the manifest provides could not be registered";
            return WEIVEL_C_ENTRY_FAILED;
        }
    }
    return WEIVEL_C_ENTRY_DONE;
}

static uint32_t deactivate(void *data, weivel_c_context *context, weivel_c_completion *completion,
                           const char **reason) {
    (void)data;
    (void)completion;
    (void)reason;
    for (size_t index = 0; index < MOST_ACTIVATIONS; index++) {
        if (activations[index] != NULL && activations[index]->context == context) {
            free(activations[index]);
            activations[index] = NULL;
        }
    }
    return WEIVEL_C_ENTRY_DONE;
}

CALLER_EXPORT weivel_c_status weivel_c_plugin_entry(weivel_c_entry *entry) {
    entry->activate = activate;
    entry->deactivate = deactivate;
    entry->data = NULL;
    return WEIVEL_C_STATUS_OK;
}
