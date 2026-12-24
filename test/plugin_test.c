/**
 * @file
 * The plugin's own entry, activated and deactivated as weivel/c's program does: a deactivation comes while calls may
 * still run in the plugin, and what they answered is released through the provider's definition only after it.
 */

#include "plugin_host.h"
#include "stub_provider.h"
#include "stub_text.h"

#include "stub_calls.h"
#include "stub_serve.h"

#define LONG_LATENCY "{\"latency_ms\": 30000}"
#define LONG_LATENCY_MILLISECONDS 30000
#define LET_IT_START_MILLISECONDS 200
#define SCOPES_IN_TURN 20
#define CALLERS 4
#define CALLS_EACH 25

typedef struct plugin_call {
    const forebay_provider_definition *provider;
    uint64_t token;
    uint32_t stream;
    forebay_provider_handle_answer answer;
    spisor_status status;
} plugin_call;

static void call_handle(void *data) {
    plugin_call *call = data;
    forebay_ir_request request;
    memset(&request, 0, sizeof request);
    request.size = (uint32_t)sizeof request;
    request.model = "stub-model";
    request.stream = call->stream;
    forebay_provider_handle_argument argument = SPISOR_INIT(forebay_provider_handle_argument);
    forebay_provider_handle_answer empty = SPISOR_INIT(forebay_provider_handle_answer);
    argument.request = &request;
    argument.token = call->token;
    call->answer = empty;
    call->status = call->provider->handle(call->provider->context, &argument, &call->answer, NULL);
}

static plugin_call called(const forebay_provider_definition *provider, uint32_t stream) {
    plugin_call call;
    memset(&call, 0, sizeof call);
    call.provider = provider;
    call.token = 1;
    call.stream = stream;
    call_handle(&call);
    return call;
}

static void release_call(plugin_call *call) {
    call->provider->release_handle_answer(call->provider->context, &call->answer);
}

static void expect_thrown(const plugin_call *call, const char *message, const char *label) {
    if (call->status != SPISOR_OK || call->answer.kind != FOREBAY_PROVIDER_HANDLE_THROWN ||
        call->answer.message == NULL || strcmp(call->answer.message, message) != 0) {
        check_fail(label, "expected THROWN \"%s\", got status %d kind %u: %s", message, (int)call->status,
                   call->answer.kind, call->answer.message == NULL ? "(no message)" : call->answer.message);
    }
}

static void activated(size_t scope) {
    const char *why = NULL;
    if (host_activate(scope, &why) != WEIVEL_C_ENTRY_DONE) {
        check_fail("activate", "%s", why == NULL ? "(no reason)" : why);
    }
}

static void log_in(void) {
    weivel_c_operation_answer answer;
    CHECK(host_call(host.methods, "login", &answer) == WEIVEL_C_STATUS_OK);
    host_release_method(&answer);
}

static void open_logged_in(const char *settings) {
    host_open(settings);
    activated(0);
    log_in();
}

/** In the order a run ends: the caller's cancel, which may not have come, then the deactivation. */
static void ends_a_call_in_its_latency_wait_and_returns_after_it(int cancels_first) {
    open_logged_in(LONG_LATENCY);
    plugin_call call = {host.provided, 7, 0, {0}, SPISOR_OK};
    test_thread thread;
    double began = stub_clock_steady();
    CHECK(start_test_thread(&thread, call_handle, &call));
    stub_clock_pause(LET_IT_START_MILLISECONDS);
    if (cancels_first) {
        forebay_provider_cancel_argument cancel = SPISOR_INIT(forebay_provider_cancel_argument);
        cancel.token = 7;
        CHECK(call.provider->cancel(call.provider->context, &cancel, NULL) == SPISOR_OK);
    }
    host_deactivate(0);
    int reaches = host_reaches();
    spisor_mutex_lock(&host.lock);
    CHECK(strstr(host.log, "info " STUB_CANCELLED_MESSAGE) != NULL);
    spisor_mutex_unlock(&host.lock);
    join_test_thread(&thread);
    CHECK(stub_clock_steady() - began < LONG_LATENCY_MILLISECONDS / 2);
    CHECK(host_reaches() == reaches);
    expect_thrown(&call, STUB_CANCELLED_MESSAGE, "a call running at the deactivation");
    release_call(&call);
    host_close();
}

static void call_models(void *data) {
    const forebay_provider_definition *provider = data;
    forebay_provider_models_answer answer = SPISOR_INIT(forebay_provider_models_answer);
    CHECK(provider->models(provider->context, &answer, NULL) == SPISOR_OK);
    provider->release_models_answer(provider->context, &answer);
}

static void call_list(void *data) {
    weivel_c_operation_answer answer;
    CHECK(host_call(data, "list", &answer) == WEIVEL_C_STATUS_OK);
    host_release_method(&answer);
}

/** `models` and the actions' methods read the store too, so a deactivation waits for them as for a `handle`. */
static void returns_after_a_store_read_still_running(void (*reads_the_store)(void *data), int is_method) {
    open_logged_in("{}");
    host.listing_milliseconds = 500;
    test_thread thread;
    void *data = is_method ? (void *)host.methods : (void *)host.provided;
    CHECK(start_test_thread(&thread, reads_the_store, data));
    while (host_listings_running() == 0) {
        stub_clock_pause(1);
    }
    host_deactivate(0);
    CHECK(host_listings_running() == 0);
    join_test_thread(&thread);
    host_close();
}

static void answers_every_later_call_at_once_and_reaches_nothing_of_the_host(void) {
    open_logged_in(LONG_LATENCY);
    const forebay_provider_definition *provider = host.provided;
    const weivel_c_methods *methods = host.methods;
    host_deactivate(0);
    int reaches = host_reaches();
    plugin_call late = called(provider, 1);
    expect_thrown(&late, STUB_ENDED_MESSAGE, "a handle after the deactivation");
    release_call(&late);
    forebay_provider_models_answer models = SPISOR_INIT(forebay_provider_models_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    CHECK(provider->models(provider->context, &models, &refusal) == SPISOR_REFUSED);
    CHECK(refusal.detail != NULL && strcmp(refusal.detail, STUB_ENDED_MESSAGE) == 0);
    provider->release_refusal(provider->context, &refusal);
    forebay_provider_cancel_argument cancel = SPISOR_INIT(forebay_provider_cancel_argument);
    CHECK(provider->cancel(provider->context, &cancel, NULL) == SPISOR_OK);
    weivel_c_operation_answer answer;
    CHECK(host_call(methods, "login", &answer) == WEIVEL_C_STATUS_FAILED);
    CHECK(answer.reason != NULL && strcmp(answer.reason, STUB_ENDED_MESSAGE) == 0);
    host_release_method(&answer);
    CHECK(host_reaches() == reaches);
    host_close();
}

static size_t events_left(const forebay_provider_definition *provider, forebay_provider_stream *stream) {
    size_t count = 0;
    for (;;) {
        forebay_provider_next_answer next = SPISOR_INIT(forebay_provider_next_answer);
        CHECK(provider->next(provider->context, stream, &next) == SPISOR_OK);
        if (next.kind != FOREBAY_PROVIDER_NEXT_EVENT) {
            return count;
        }
        count++;
    }
}

static void keeps_what_it_answered_until_its_holder_releases_it(void) {
    open_logged_in("{}");
    const forebay_provider_definition *provider = host.provided;
    plugin_call response = called(provider, 0);
    plugin_call stream = called(provider, 1);
    settings_lay(host.settings, "{\"fail_rate\": 1}");
    plugin_call failure = called(provider, 0);
    forebay_provider_models_answer models = SPISOR_INIT(forebay_provider_models_answer);
    CHECK(provider->models(provider->context, &models, NULL) == SPISOR_OK);
    weivel_c_operation_answer accounts;
    CHECK(host_call(host.methods, "list", &accounts) == WEIVEL_C_STATUS_OK);
    host_deactivate(0);
    CHECK(response.answer.response != NULL && strcmp(response.answer.response->model, "stub-model") == 0);
    CHECK(failure.answer.failure != NULL && failure.answer.failure->status == 529);
    CHECK(models.provider.model_count == 3 && strcmp(models.provider.models[0].id, "stub-model") == 0);
    CHECK(stream.answer.stream != NULL && events_left(provider, stream.answer.stream) == 6);
    provider->release_stream(provider->context, stream.answer.stream);
    release_call(&stream);
    release_call(&response);
    release_call(&failure);
    provider->release_models_answer(provider->context, &models);
    host_release_method(&accounts);
    host_close();
}

/** An ended provider's definition is never handed to a later activation, so whoever still holds it reaches nobody. */
static void serves_again_when_activated_again_while_the_ended_provider_stays_ended(void) {
    open_logged_in("{}");
    const forebay_provider_definition *first = host.provided;
    host_deactivate(0);
    for (size_t turn = 0; turn < SCOPES_IN_TURN; turn++) {
        activated(0);
        CHECK(host.provided != first);
        plugin_call served = called(host.provided, 0);
        CHECK(served.answer.kind == FOREBAY_PROVIDER_HANDLE_RESPONSE);
        release_call(&served);
        plugin_call late = called(first, 0);
        expect_thrown(&late, STUB_ENDED_MESSAGE, "the first activation's provider");
        release_call(&late);
        host_deactivate(0);
    }
    host_close();
}

static void a_deactivation_leaves_another_scope_serving(void) {
    open_logged_in("{}");
    activated(1);
    const forebay_provider_definition *second = host.provided;
    host_deactivate(0);
    plugin_call served = called(second, 0);
    CHECK(served.answer.kind == FOREBAY_PROVIDER_HANDLE_RESPONSE);
    release_call(&served);
    host_deactivate(1);
    host_close();
}

/** The capability was provided before the activation failed, so a consumer may hold its definition already. */
static void an_activation_that_fails_after_providing_ends_its_provider(void) {
    host_open("{}");
    host.refuses_methods = 1;
    const char *why = NULL;
    CHECK(host_activate(0, &why) == WEIVEL_C_ENTRY_FAILED && why != NULL);
    plugin_call late = called(host.provided, 0);
    expect_thrown(&late, STUB_ENDED_MESSAGE, "the provider of a failed activation");
    release_call(&late);
    host_deactivate(0);
    host_close();
}

static void an_activation_the_host_has_no_memory_for_says_so(const char *reach) {
    host_open("{}");
    host.out_of_memory_at = reach;
    const char *why = NULL;
    CHECK(host_activate(0, &why) == WEIVEL_C_ENTRY_FAILED);
    if (why == NULL || strcmp(why, "out of memory") != 0) {
        check_fail(reach, "expected \"out of memory\", got \"%s\"", why == NULL ? "(no reason)" : why);
    }
    host_deactivate(0);
    host_close();
}

/** An account's id is read from a file anybody may edit, so a line may not carry what it holds as it is there. */
static void a_line_is_one_line_and_none_follows_the_deactivation(void) {
    host_open("{}");
    activated(0);
    const stub_hooks *hooks = &((const stub_provider *)host.provided)->hooks;
    hooks->log(hooks->log_data, STUB_LOG_WARNING, "one\r\nline\x7f");
    CHECK(strcmp(host.log, "warn one  line \n") == 0);
    char endless[2 * STUB_LONGEST_LINE];
    memset(endless, 'n', sizeof endless);
    endless[sizeof endless - 1] = '\0';
    host.log[0] = '\0';
    hooks->log(hooks->log_data, STUB_LOG_INFO, endless);
    CHECK(strlen(host.log) == strlen("info \n") + STUB_LONGEST_LINE);
    host.log[0] = '\0';
    hooks->log(hooks->log_data, STUB_LOG_INFO, "\xff");
    CHECK(strcmp(host.log, "info ?\n") == 0);
    host_deactivate(0);
    CHECK(hooks->log_data == NULL);
    int reaches = host_reaches();
    hooks->log(hooks->log_data, STUB_LOG_WARNING, "too late");
    CHECK(host_reaches() == reaches);
    host_close();
}

static void an_activation_at_a_host_without_a_log_says_so(void) {
    host_open("{}");
    host.lacks = WEIVEL_STANDARD_SERVICE_LOG;
    const char *why = NULL;
    CHECK(host_activate(0, &why) == WEIVEL_C_ENTRY_FAILED);
    CHECK(why != NULL && strcmp(why, "the host offers the plugin no log") == 0);
    CHECK(host.provided == NULL);
    host_deactivate(0);
    host_close();
}

static void call_again_and_again(void *data) {
    const forebay_provider_definition *provider = data;
    for (size_t index = 0; index < CALLS_EACH; index++) {
        plugin_call call = called(provider, index % 2);
        CHECK(call.status == SPISOR_OK && call.answer.kind != 0);
        if (call.answer.stream != NULL) {
            provider->release_stream(provider->context, call.answer.stream);
        }
        release_call(&call);
    }
}

static void deactivates_under_many_callers(void) {
    open_logged_in("{\"latency_ms\": 5}");
    test_thread callers[CALLERS];
    for (size_t index = 0; index < CALLERS; index++) {
        CHECK(start_test_thread(&callers[index], call_again_and_again, (void *)host.provided));
    }
    stub_clock_pause(100);
    host_deactivate(0);
    int reaches = host_reaches();
    for (size_t index = 0; index < CALLERS; index++) {
        join_test_thread(&callers[index]);
    }
    CHECK(host_reaches() == reaches);
    host_close();
}

int main(void) {
    spisor_json_use_library_allocator();
    ends_a_call_in_its_latency_wait_and_returns_after_it(1);
    ends_a_call_in_its_latency_wait_and_returns_after_it(0);
    returns_after_a_store_read_still_running(call_models, 0);
    returns_after_a_store_read_still_running(call_list, 1);
    answers_every_later_call_at_once_and_reaches_nothing_of_the_host();
    keeps_what_it_answered_until_its_holder_releases_it();
    serves_again_when_activated_again_while_the_ended_provider_stays_ended();
    a_deactivation_leaves_another_scope_serving();
    an_activation_that_fails_after_providing_ends_its_provider();
    an_activation_the_host_has_no_memory_for_says_so("accounts");
    an_activation_the_host_has_no_memory_for_says_so(WEIVEL_STANDARD_SERVICE_CONFIG);
    an_activation_the_host_has_no_memory_for_says_so(WEIVEL_STANDARD_SERVICE_PATHS);
    an_activation_the_host_has_no_memory_for_says_so(WEIVEL_STANDARD_SERVICE_LOG);
    an_activation_the_host_has_no_memory_for_says_so("folder");
    an_activation_the_host_has_no_memory_for_says_so("provide");
    an_activation_the_host_has_no_memory_for_says_so("register");
    a_line_is_one_line_and_none_follows_the_deactivation();
    an_activation_at_a_host_without_a_log_says_so();
    deactivates_under_many_callers();
    return check_summary("plugin_test");
}
