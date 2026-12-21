/**
 * @file
 * The stub's `forebay.provider` called as a proxy calls it, over forebay-library's real `accounts` in a scratch store:
 * the catalog, every way a request is answered, the settings, and cancellation from another thread.
 */

#include "stub_world.h"

#include "forebay/reply.h"
#include "stub_clock.h"
#include "stub_serve.h"
#include "threads.h"

#define DEFAULT_TEXT "Hello from provider-stub: the provider pipeline works end to end. (served by stub-model)"
#define LONG_LATENCY 30000
#define ID_BYTES 64

static forebay_ir_request request_of(uint32_t stream) {
    forebay_ir_request request;
    memset(&request, 0, sizeof request);
    request.size = (uint32_t)sizeof request;
    request.model = "stub-model";
    request.stream = stream;
    return request;
}

static spisor_status handled(stub_world *world, uint64_t token, uint32_t stream,
                             forebay_provider_handle_answer *answer) {
    forebay_ir_request request = request_of(stream);
    forebay_provider_handle_argument argument = SPISOR_INIT(forebay_provider_handle_argument);
    forebay_provider_handle_answer empty = SPISOR_INIT(forebay_provider_handle_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    argument.request = &request;
    argument.token = token;
    *answer = empty;
    spisor_status status = world->definition->handle(world->definition->context, &argument, answer, &refusal);
    world->definition->release_refusal(world->definition->context, &refusal);
    return status;
}

static void released(stub_world *world, forebay_provider_handle_answer *answer) {
    world->definition->release_handle_answer(world->definition->context, answer);
}

static cJSON *body_of(const forebay_provider_handle_answer *answer) {
    return answer->failure == NULL ? NULL : cJSON_Parse(answer->failure->body);
}

static const char *text_member(const cJSON *json, const char *key) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, key));
}

static const char *header_of(const forebay_ir_failure *failure, const char *name) {
    for (size_t index = 0; failure != NULL && index < failure->header_count; index++) {
        if (strcmp(failure->headers[index].name, name) == 0) {
            return failure->headers[index].value;
        }
    }
    return NULL;
}

/** Expects a failure of `status` whose body names `reply_kind` and a message holding `part`. */
static void expect_failure(const forebay_provider_handle_answer *answer, uint32_t status, const char *reply_kind,
                           const char *part, const char *label) {
    cJSON *body = body_of(answer);
    const char *kind = text_member(body, "reply_kind");
    const char *message = text_member(body, "message");
    if (answer->kind != FOREBAY_PROVIDER_HANDLE_FAILURE || answer->failure->status != status || kind == NULL ||
        strcmp(kind, reply_kind) != 0 || message == NULL || strstr(message, part) == NULL) {
        check_fail(label, "expected %u %s holding \"%s\", got kind %u: %s", status, reply_kind, part, answer->kind,
                   answer->failure == NULL ? "(no failure)" : answer->failure->body);
    }
    cJSON_Delete(body);
}

static void expect_thrown(const forebay_provider_handle_answer *answer, const char *part, const char *label) {
    if (answer->kind != FOREBAY_PROVIDER_HANDLE_THROWN || answer->message == NULL ||
        strstr(answer->message, part) == NULL) {
        check_fail(label, "expected THROWN holding \"%s\", got kind %u: %s", part, answer->kind,
                   answer->message == NULL ? "(no message)" : answer->message);
    }
}

static void expect_response(const forebay_provider_handle_answer *answer, const char *text, const char *label) {
    const forebay_ir_response *response = answer->response;
    if (answer->kind != FOREBAY_PROVIDER_HANDLE_RESPONSE || response == NULL || response->content_count != 1 ||
        response->content[0].kind != FOREBAY_IR_BLOCK_TEXT || strcmp(response->content[0].text, text) != 0 ||
        strcmp(response->model, "stub-model") != 0 || strcmp(response->stop_reason, "end_turn") != 0) {
        check_fail(label, "expected the response \"%s\", got kind %u: %s", text, answer->kind,
                   answer->message != NULL ? answer->message
                   : answer->failure != NULL ? answer->failure->body
                                             : "(no reply)");
    }
}

/** The ids the catalog offers, joined with spaces into `ids`. */
static void catalog_ids(stub_world *world, char *ids, size_t capacity, forebay_provider_models_answer *answer) {
    forebay_provider_models_answer empty = SPISOR_INIT(forebay_provider_models_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    *answer = empty;
    CHECK(world->definition->models(world->definition->context, answer, &refusal) == SPISOR_OK);
    ids[0] = '\0';
    for (size_t index = 0; index < answer->provider.model_count; index++) {
        size_t used = strlen(ids);
        snprintf(ids + used, capacity - used, "%s%s", index == 0 ? "" : " ", answer->provider.models[index].id);
    }
    world->definition->release_refusal(world->definition->context, &refusal);
}

static void expect_catalog(stub_world *world, const char *expected, const char *label) {
    forebay_provider_models_answer answer;
    char ids[512];
    catalog_ids(world, ids, sizeof ids, &answer);
    if (strcmp(ids, expected) != 0 || strcmp(answer.provider.provider, "provider-stub") != 0 ||
        strcmp(answer.provider.default_model, "stub-model") != 0 || answer.provider.has_ranking != 0) {
        check_fail(label, "expected the models \"%s\", got \"%s\"", expected, ids);
    }
    world->definition->release_models_answer(world->definition->context, &answer);
}

static void offers_no_models_before_an_account_logs_in_and_its_stub_models_after(void) {
    stub_world world;
    char id[ID_BYTES];
    world_open(&world, "{}");
    expect_catalog(&world, "", "before a login");
    world_login(&world, id, sizeof id);
    CHECK(strcmp(id, "stub-1@example.com") == 0);
    expect_catalog(&world, "stub-model stub-pro stub-fast", "after a login");
    world_close(&world);
}

static void offers_model_count_models_and_never_fewer_than_one(void) {
    stub_world world;
    char id[ID_BYTES];
    world_open(&world, "{\"model_count\": 5}");
    world_login(&world, id, sizeof id);
    expect_catalog(&world, "stub-model stub-pro stub-fast stub-4 stub-5", "five models");
    world_set(&world, "{\"model_count\": 0}");
    expect_catalog(&world, "stub-model", "no models asked for");
    world_close(&world);
}

static void offers_no_models_while_its_only_account_is_disabled(void) {
    stub_world world;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    char *text = world_store_text(&world);
    cJSON *store = cJSON_Parse(text);
    cJSON *account = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(store, "accounts"), 0);
    cJSON_ReplaceItemInObjectCaseSensitive(account, "enabled", cJSON_CreateFalse());
    char *edited = cJSON_PrintUnformatted(store);
    FILE *file = fopen(world.store, "wb");
    fputs(edited, file);
    fclose(file);
    expect_catalog(&world, "", "a disabled account");
    cJSON_free(edited);
    cJSON_Delete(store);
    free(text);
    world_close(&world);
}

static void refuses_the_models_when_a_setting_cannot_be_read(void) {
    stub_world world;
    world_open(&world, "{\"model_count\": \"many\"}");
    forebay_provider_models_answer answer = SPISOR_INIT(forebay_provider_models_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    CHECK(world.definition->models(world.definition->context, &answer, &refusal) == SPISOR_REFUSED);
    CHECK(refusal.detail != NULL && strstr(refusal.detail, "model_count") != NULL);
    world.definition->release_refusal(world.definition->context, &refusal);
    world_close(&world);
}

static void answers_503_naming_the_login_action_when_no_account_can_serve(void) {
    stub_world world;
    forebay_provider_handle_answer answer;
    world_open(&world, "{}");
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    expect_failure(&answer, 503, "FOREBAY_REPLY_PROVIDER_FAILURE", "login action", "no account");
    CHECK(answer.failure != NULL && answer.failure->has_retry_after == 0);
    released(&world, &answer);
    world_close(&world);
}

static void answers_503_saying_when_to_retry_while_every_account_is_cooling(const char *strategy) {
    stub_world world;
    forebay_provider_handle_answer failed;
    forebay_provider_handle_answer cooling;
    char settings[128];
    char id[ID_BYTES];
    snprintf(settings, sizeof settings, "{\"fail_rate\": 1, \"account_selection_strategy\": \"%s\"}", strategy);
    world_open(&world, settings);
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 1, 0, &failed) == SPISOR_OK);
    CHECK(handled(&world, 2, 0, &cooling) == SPISOR_OK);
    CHECK(failed.failure != NULL && failed.failure->status == 529);
    expect_failure(&cooling, 503, "FOREBAY_REPLY_PROVIDER_FAILURE", "cooling", strategy);
    CHECK(cooling.failure != NULL && cooling.failure->has_retry_after == 1);
    released(&world, &failed);
    released(&world, &cooling);
    world_close(&world);
}

static void answers_529_overloaded_at_once_before_the_latency_wait(void) {
    stub_world world;
    forebay_provider_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, "{\"fail_rate\": 1, \"latency_ms\": 30000}");
    world_login(&world, id, sizeof id);
    double began = stub_clock_now();
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    CHECK(stub_clock_now() - began < LONG_LATENCY / 2);
    expect_failure(&answer, 529, "FOREBAY_REPLY_PROVIDER_FAILURE", "Stub overloaded (fail_rate)", "fail_rate");
    released(&world, &answer);
    world_close(&world);
}

static void answers_thrown_naming_a_setting_it_cannot_read(const char *settings, const char *part) {
    stub_world world;
    forebay_provider_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, settings);
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    expect_thrown(&answer, part, settings);
    released(&world, &answer);
    world_close(&world);
}

static void answers_thrown_when_the_accounts_service_refuses_the_claim(void) {
    stub_world world;
    forebay_provider_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    FILE *file = fopen(world.store, "wb");
    fputs("not a store", file);
    fclose(file);
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    expect_thrown(&answer, "provider-stub could not serve the request", "an unreadable store");
    released(&world, &answer);
    world_close(&world);
}

static void answers_a_plain_reply_with_the_canned_text(void) {
    stub_world world;
    forebay_provider_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    expect_response(&answer, DEFAULT_TEXT, "a plain reply");
    released(&world, &answer);
    world_close(&world);
}

static void answers_a_blank_response_text_with_the_stub_response(void) {
    stub_world world;
    forebay_provider_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, "{\"response_text\": \"  \"}");
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    expect_response(&answer, "stub response (served by stub-model)", "a blank text");
    released(&world, &answer);
    world_close(&world);
}

/** Reads the stream to its end: how many events, their kinds in `kinds`, and the text the deltas carried. */
static size_t read_stream(stub_world *world, forebay_provider_stream *stream, uint32_t *kinds, char *text,
                          size_t capacity) {
    size_t count = 0;
    text[0] = '\0';
    for (;;) {
        forebay_provider_next_answer next = SPISOR_INIT(forebay_provider_next_answer);
        CHECK(world->definition->next(world->definition->context, stream, &next) == SPISOR_OK);
        if (next.kind != FOREBAY_PROVIDER_NEXT_EVENT || count == 16) {
            CHECK(next.kind == FOREBAY_PROVIDER_NEXT_END);
            return count;
        }
        kinds[count++] = next.event->kind;
        if (next.event->text != NULL) {
            snprintf(text + strlen(text), capacity - strlen(text), "%s", next.event->text);
        }
    }
}

static void answers_a_streamed_reply_as_the_six_events_of_a_text_message(void) {
    static const uint32_t EXPECTED[] = {FOREBAY_IR_EVENT_MESSAGE_START, FOREBAY_IR_EVENT_CONTENT_BLOCK_START,
                                        FOREBAY_IR_EVENT_TEXT_DELTA, FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP,
                                        FOREBAY_IR_EVENT_MESSAGE_DELTA, FOREBAY_IR_EVENT_MESSAGE_STOP};
    stub_world world;
    forebay_provider_handle_answer answer;
    uint32_t kinds[16];
    char text[256];
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 1, 1, &answer) == SPISOR_OK);
    CHECK(answer.kind == FOREBAY_PROVIDER_HANDLE_STREAM && answer.stream != NULL);
    forebay_provider_stream *stream = answer.stream;
    released(&world, &answer);
    CHECK(read_stream(&world, stream, kinds, text, sizeof text) == 6);
    CHECK(memcmp(kinds, EXPECTED, sizeof EXPECTED) == 0);
    CHECK(strcmp(text, DEFAULT_TEXT) == 0);
    world.definition->release_stream(world.definition->context, stream);
    world_close(&world);
}

static void follows_the_streaming_setting_over_the_request(void) {
    stub_world world;
    forebay_provider_handle_answer forced;
    forebay_provider_handle_answer whole;
    char id[ID_BYTES];
    world_open(&world, "{\"streaming\": true}");
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 1, 0, &forced) == SPISOR_OK);
    CHECK(forced.kind == FOREBAY_PROVIDER_HANDLE_STREAM);
    world.definition->release_stream(world.definition->context, forced.stream);
    released(&world, &forced);
    world_set(&world, "{\"streaming\": false}");
    CHECK(handled(&world, 2, 1, &whole) == SPISOR_OK);
    expect_response(&whole, DEFAULT_TEXT, "streaming false");
    released(&world, &whole);
    world_close(&world);
}

/** A handle run on a thread of its own, for a test that cancels it from another. */
typedef struct handling {
    stub_world *world;
    uint64_t token;
    forebay_provider_handle_answer answer;
    spisor_status status;
} handling;

static void handle_on_thread(void *data) {
    handling *call = data;
    call->status = handled(call->world, call->token, 0, &call->answer);
}

static void ends_a_call_early_when_it_is_cancelled_during_the_latency_wait(void) {
    stub_world world;
    char id[ID_BYTES];
    world_open(&world, "{\"latency_ms\": 30000}");
    world_login(&world, id, sizeof id);
    handling call = {&world, 7, {0}, SPISOR_OK};
    test_thread thread;
    double began = stub_clock_now();
    CHECK(start_test_thread(&thread, handle_on_thread, &call));
    stub_clock_pause(200);
    forebay_provider_cancel_argument cancel = SPISOR_INIT(forebay_provider_cancel_argument);
    cancel.token = 7;
    CHECK(world.definition->cancel(world.definition->context, &cancel, NULL) == SPISOR_OK);
    join_test_thread(&thread);
    CHECK(stub_clock_now() - began < LONG_LATENCY / 2);
    expect_thrown(&call.answer, STUB_CANCELLED_MESSAGE, "a cancelled call");
    CHECK(strstr(world.log, "info " STUB_CANCELLED_MESSAGE) != NULL);
    released(&world, &call.answer);
    world_close(&world);
}

static void answers_a_cancel_of_a_token_it_does_not_know_and_changes_nothing(void) {
    stub_world world;
    forebay_provider_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    forebay_provider_cancel_argument cancel = SPISOR_INIT(forebay_provider_cancel_argument);
    cancel.token = 99;
    CHECK(world.definition->cancel(world.definition->context, &cancel, NULL) == SPISOR_OK);
    CHECK(handled(&world, 99, 0, &answer) == SPISOR_OK);
    expect_response(&answer, DEFAULT_TEXT, "after an unknown cancel");
    released(&world, &answer);
    world_close(&world);
}

static void cancels_only_the_call_its_token_names_when_two_run_together(void) {
    stub_world world;
    char id[ID_BYTES];
    world_open(&world, "{\"latency_ms\": 1500}");
    world_login(&world, id, sizeof id);
    handling cancelled = {&world, 1, {0}, SPISOR_OK};
    handling kept = {&world, 2, {0}, SPISOR_OK};
    test_thread first;
    test_thread second;
    CHECK(start_test_thread(&first, handle_on_thread, &cancelled));
    CHECK(start_test_thread(&second, handle_on_thread, &kept));
    stub_clock_pause(200);
    forebay_provider_cancel_argument cancel = SPISOR_INIT(forebay_provider_cancel_argument);
    cancel.token = 1;
    CHECK(world.definition->cancel(world.definition->context, &cancel, NULL) == SPISOR_OK);
    join_test_thread(&first);
    join_test_thread(&second);
    expect_thrown(&cancelled.answer, STUB_CANCELLED_MESSAGE, "the named call");
    expect_response(&kept.answer, DEFAULT_TEXT, "the other call");
    released(&world, &cancelled.answer);
    released(&world, &kept.answer);
    world_close(&world);
}

static void leaves_a_stream_it_handed_back_whole_when_its_token_is_cancelled_after(void) {
    stub_world world;
    forebay_provider_handle_answer answer;
    uint32_t kinds[16];
    char text[256];
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 5, 1, &answer) == SPISOR_OK);
    forebay_provider_cancel_argument cancel = SPISOR_INIT(forebay_provider_cancel_argument);
    cancel.token = 5;
    CHECK(world.definition->cancel(world.definition->context, &cancel, NULL) == SPISOR_OK);
    forebay_provider_stream *stream = answer.stream;
    released(&world, &answer);
    CHECK(stream != NULL && read_stream(&world, stream, kinds, text, sizeof text) == 6);
    world.definition->release_stream(world.definition->context, stream);
    world_close(&world);
}

static void refuses_an_argument_short_of_its_first_shape(void) {
    stub_world world;
    world_open(&world, "{}");
    forebay_provider_handle_answer answer = SPISOR_INIT(forebay_provider_handle_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    CHECK(world.definition->handle(world.definition->context, NULL, &answer, &refusal) == SPISOR_MALFORMED);
    world.definition->release_refusal(world.definition->context, &refusal);
    CHECK(world.definition->cancel(world.definition->context, NULL, NULL) == SPISOR_MALFORMED);
    world_close(&world);
}

int main(void) {
    spisor_json_use_library_allocator();
    offers_no_models_before_an_account_logs_in_and_its_stub_models_after();
    offers_model_count_models_and_never_fewer_than_one();
    offers_no_models_while_its_only_account_is_disabled();
    refuses_the_models_when_a_setting_cannot_be_read();
    answers_503_naming_the_login_action_when_no_account_can_serve();
    answers_503_saying_when_to_retry_while_every_account_is_cooling("hybrid");
    answers_503_saying_when_to_retry_while_every_account_is_cooling("round-robin");
    answers_529_overloaded_at_once_before_the_latency_wait();
    answers_thrown_naming_a_setting_it_cannot_read("{\"response_text\": 5}", "response_text");
    answers_thrown_naming_a_setting_it_cannot_read("{\"account_selection_strategy\": \"fastest\"}",
                                                   "account_selection_strategy");
    answers_thrown_when_the_accounts_service_refuses_the_claim();
    answers_a_plain_reply_with_the_canned_text();
    answers_a_blank_response_text_with_the_stub_response();
    answers_a_streamed_reply_as_the_six_events_of_a_text_message();
    follows_the_streaming_setting_over_the_request();
    ends_a_call_early_when_it_is_cancelled_during_the_latency_wait();
    answers_a_cancel_of_a_token_it_does_not_know_and_changes_nothing();
    cancels_only_the_call_its_token_names_when_two_run_together();
    leaves_a_stream_it_handed_back_whole_when_its_token_is_cancelled_after();
    refuses_an_argument_short_of_its_first_shape();
    return check_summary("provider_test");
}
