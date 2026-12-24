#include "stub_provider.h"

#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "stub_catalog.h"
#include "stub_offered.h"
#include "stub_replies.h"
#include "stub_serve.h"

#define HANDLE_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_handle_argument, header_count)
#define HANDLE_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_handle_answer, stream)
#define NEXT_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_next_answer, failure)
#define MODELS_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_models_answer, storage)
#define ACCOUNTS_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_accounts_argument, model)
#define ACCOUNTS_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_accounts_answer, storage)
#define CANCEL_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_cancel_argument, token)

spisor_status stub_provider_offer(const stub_provider *provider, forebay_provider_models_answer *answer,
                                  spisor_refusal *refusal) {
    stub_settings settings;
    char *unread = NULL;
    if (!stub_settings_read(&provider->hooks.settings, &settings, &unread)) {
        spisor_status status = unread == NULL ? SPISOR_OUT_OF_MEMORY : spisor_refuse(refusal, unread, NULL);
        spisor_memory_release(unread);
        return status;
    }
    int serving = 0;
    spisor_status status = stub_accounts_any_enabled(&provider->hooks.accounts, &serving, refusal);
    if (status == SPISOR_OK) {
        status = stub_catalog_fill(settings.model_count, serving, answer);
    }
    stub_settings_release(&settings);
    return status;
}

static spisor_status models(void *context, forebay_provider_models_answer *answer, spisor_refusal *refusal) {
    const stub_provider *provider = context;
    if (!SPISOR_IS_EMPTY_ANSWER(answer, MODELS_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "provider-stub's models");
    }
    if (!stub_calls_enter(provider->calls)) {
        return spisor_refuse(refusal, STUB_ENDED_MESSAGE, NULL);
    }
    spisor_status status = stub_provider_offer(provider, answer, refusal);
    stub_calls_leave(provider->calls);
    return status;
}

/** The token lies past the first shape, so an argument whose size does not reach it carries token 0. */
static uint64_t token_of(const forebay_provider_handle_argument *argument) {
    return spisor_has_shape(argument->size, SPISOR_SHAPE_THROUGH(forebay_provider_handle_argument, token))
               ? argument->token
               : 0;
}

static int is_empty_handle_answer(const forebay_provider_handle_answer *answer) {
    return answer != NULL && spisor_has_shape(answer->size, HANDLE_ANSWER_SHAPE) && answer->response == NULL &&
           answer->failure == NULL && answer->stream == NULL;
}

static spisor_status served(const stub_provider *provider, const forebay_provider_handle_argument *argument,
                            forebay_provider_handle_answer *answer) {
    stub_call *call = stub_calls_begin(provider->calls, token_of(argument));
    if (call == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = stub_serve(provider, call, argument, answer);
    if (answer->stream == NULL) {
        stub_calls_end(provider->calls, call);
    }
    return status;
}

static spisor_status handle(void *context, const forebay_provider_handle_argument *argument,
                            forebay_provider_handle_answer *answer, spisor_refusal *refusal) {
    const stub_provider *provider = context;
    if (argument == NULL || !spisor_has_shape(argument->size, HANDLE_ARGUMENT_SHAPE) || argument->request == NULL ||
        !is_empty_handle_answer(answer)) {
        return spisor_refuse_shape(refusal, "provider-stub's handle");
    }
    if (!stub_calls_enter(provider->calls)) {
        return stub_serve_ended(answer);
    }
    spisor_status status = served(provider, argument, answer);
    stub_calls_leave(provider->calls);
    return status;
}

static spisor_status next(void *context, forebay_provider_stream *stream, forebay_provider_next_answer *answer) {
    (void)context;
    if (stream == NULL || answer == NULL || !spisor_has_shape(answer->size, NEXT_ANSWER_SHAPE)) {
        return SPISOR_MALFORMED;
    }
    int cancelled = 0;
    answer->event = stub_stream_next(stream, &cancelled);
    answer->failure = cancelled ? STUB_STREAM_CANCELLED_MESSAGE : NULL;
    if (cancelled) {
        answer->kind = FOREBAY_PROVIDER_NEXT_FAILURE;
    } else {
        answer->kind = answer->event == NULL ? FOREBAY_PROVIDER_NEXT_END : FOREBAY_PROVIDER_NEXT_EVENT;
    }
    return SPISOR_OK;
}

static void release_stream(void *context, forebay_provider_stream *stream) {
    (void)context;
    stub_stream_release(stream);
}

static void release_models_answer(void *context, forebay_provider_models_answer *answer) {
    (void)context;
    if (answer != NULL) {
        stub_catalog_release(answer);
    }
}

static void release_handle_answer(void *context, forebay_provider_handle_answer *answer) {
    (void)context;
    if (answer != NULL) {
        stub_serve_release(answer);
    }
}

static spisor_status cancel(void *context, const forebay_provider_cancel_argument *argument,
                            spisor_refusal *refusal) {
    stub_provider *provider = context;
    if (argument == NULL || !spisor_has_shape(argument->size, CANCEL_ARGUMENT_SHAPE)) {
        return spisor_refuse_shape(refusal, "provider-stub's cancel");
    }
    stub_calls_cancel(provider->calls, argument->token);
    return SPISOR_OK;
}

/** Every account serves every model, so the one asked for changes nothing. */
static spisor_status accounts(void *context, const forebay_provider_accounts_argument *argument,
                              forebay_provider_accounts_answer *answer, spisor_refusal *refusal) {
    const stub_provider *provider = context;
    if (argument == NULL || !spisor_has_shape(argument->size, ACCOUNTS_ARGUMENT_SHAPE) || argument->model == NULL ||
        !SPISOR_IS_EMPTY_ANSWER(answer, ACCOUNTS_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "provider-stub's accounts");
    }
    if (!stub_calls_enter(provider->calls)) {
        return spisor_refuse(refusal, STUB_ENDED_MESSAGE, NULL);
    }
    spisor_status status = stub_offered_fill(&provider->hooks.accounts, provider->hooks.now(), answer, refusal);
    stub_calls_leave(provider->calls);
    return status;
}

static void release_accounts_answer(void *context, forebay_provider_accounts_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, ACCOUNTS_ANSWER_SHAPE)) {
        stub_offered_release(answer);
    }
}

static void describe(stub_provider *provider) {
    forebay_provider_definition *definition = &provider->definition;
    definition->size = (uint32_t)sizeof *definition;
    definition->context = provider;
    definition->models = models;
    definition->handle = handle;
    definition->next = next;
    definition->release_stream = release_stream;
    definition->release_models_answer = release_models_answer;
    definition->release_handle_answer = release_handle_answer;
    definition->release_refusal = spisor_release_refusal;
    definition->cancel = cancel;
    definition->accounts = accounts;
    definition->release_accounts_answer = release_accounts_answer;
}

stub_provider *stub_provider_open(const stub_hooks *hooks) {
    stub_provider *provider = spisor_memory_allocate_zeroed(1, sizeof *provider);
    stub_calls *calls = stub_calls_create();
    if (provider == NULL || calls == NULL) {
        spisor_memory_release(provider);
        stub_calls_free(calls);
        return NULL;
    }
    provider->hooks = *hooks;
    provider->calls = calls;
    describe(provider);
    return provider;
}

void stub_provider_close(stub_provider *provider) {
    stub_calls_close(provider->calls);
    provider->hooks.log_data = NULL;
}

void stub_provider_free(stub_provider *provider) {
    if (provider != NULL) {
        stub_calls_free(provider->calls);
        spisor_memory_release(provider);
    }
}
