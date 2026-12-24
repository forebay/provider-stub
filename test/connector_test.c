/**
 * @file
 * The stub's `forebay.connector` called as a proxy calls it, over forebay-library's real `accounts` in a scratch store:
 * the catalog, every way a request is answered, the settings, and cancellation from another thread.
 */

#include "connector_call.h"
#include "stub_world.h"

#include "forebay/reply.h"
#include "forebay/routing.h"
#include "spisor/definition.h"
#include "stub_clock.h"
#include "stub_serve.h"
#include "threads.h"

#define DEFAULT_TEXT "Hello from connector-stub: the provider pipeline works end to end. (served by stub-model)"
#define BLANK_TEXT "stub response (served by stub-model)"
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
                             forebay_connector_handle_answer *answer) {
    forebay_ir_request request = request_of(stream);
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer empty = SPISOR_INIT(forebay_connector_handle_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    argument.request = &request;
    argument.token = token;
    *answer = empty;
    spisor_status status = world->definition->handle(world->definition->context, &argument, answer, &refusal);
    world->definition->release_refusal(world->definition->context, &refusal);
    return status;
}

static void released(stub_world *world, forebay_connector_handle_answer *answer) {
    world->definition->release_handle_answer(world->definition->context, answer);
}

static cJSON *body_of(const forebay_connector_handle_answer *answer) {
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
static void expect_failure(const forebay_connector_handle_answer *answer, uint32_t status, const char *reply_kind,
                           const char *part, const char *label) {
    cJSON *body = body_of(answer);
    const char *kind = text_member(body, "reply_kind");
    const char *message = text_member(body, "message");
    if (answer->kind != FOREBAY_CONNECTOR_HANDLE_FAILURE || answer->failure->status != status || kind == NULL ||
        strcmp(kind, reply_kind) != 0 || message == NULL || strstr(message, part) == NULL) {
        check_fail(label, "expected %u %s holding \"%s\", got kind %u: %s", status, reply_kind, part, answer->kind,
                   answer->failure == NULL ? "(no failure)" : answer->failure->body);
    }
    cJSON_Delete(body);
}

static void expect_thrown(const forebay_connector_handle_answer *answer, const char *part, const char *label) {
    if (answer->kind != FOREBAY_CONNECTOR_HANDLE_THROWN || answer->message == NULL ||
        strstr(answer->message, part) == NULL) {
        check_fail(label, "expected THROWN holding \"%s\", got kind %u: %s", part, answer->kind,
                   answer->message == NULL ? "(no message)" : answer->message);
    }
}

static void expect_response(const forebay_connector_handle_answer *answer, const char *text, const char *label) {
    const forebay_ir_response *response = answer->response;
    if (answer->kind != FOREBAY_CONNECTOR_HANDLE_RESPONSE || response == NULL || response->content_count != 1 ||
        response->content[0].kind != FOREBAY_IR_BLOCK_TEXT || strcmp(response->content[0].text, text) != 0 ||
        strcmp(response->model, "stub-model") != 0 || strcmp(response->stop_reason, "end_turn") != 0) {
        check_fail(label, "expected the response \"%s\", got kind %u: %s", text, answer->kind,
                   answer->message != NULL ? answer->message
                   : answer->failure != NULL ? answer->failure->body
                                             : "(no reply)");
    }
}

/** The ids the catalog offers, joined with spaces into `ids`. */
static void catalog_ids(stub_world *world, char *ids, size_t capacity, forebay_connector_models_answer *answer) {
    forebay_connector_models_answer empty = SPISOR_INIT(forebay_connector_models_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    *answer = empty;
    CHECK(world->definition->models(world->definition->context, answer, &refusal) == SPISOR_OK);
    ids[0] = '\0';
    for (size_t index = 0; index < answer->model_count; index++) {
        CHECK(answer->models[index].has_takes == 1 && strcmp(answer->models[index].takes[0], "image") == 0);
        size_t used = strlen(ids);
        snprintf(ids + used, capacity - used, "%s%s", index == 0 ? "" : " ", answer->models[index].id);
    }
    world->definition->release_refusal(world->definition->context, &refusal);
}

static void expect_catalog(stub_world *world, const char *expected, const char *label) {
    forebay_connector_models_answer answer;
    char ids[512];
    catalog_ids(world, ids, sizeof ids, &answer);
    if (strcmp(ids, expected) != 0 || strcmp(answer.provider, "connector-stub") != 0 ||
        strcmp(answer.default_model, "stub-model") != 0 || answer.has_ranking != 0) {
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

static void write_store(const stub_world *world, const char *text) {
    FILE *file = fopen(world->store, "wb");
    fputs(text, file);
    fclose(file);
}

static void disable_first_account(const stub_world *world) {
    char *text = world_store_text(world);
    cJSON *store = cJSON_Parse(text);
    cJSON *account = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(store, "accounts"), 0);
    cJSON_ReplaceItemInObjectCaseSensitive(account, "enabled", cJSON_CreateFalse());
    char *edited = cJSON_PrintUnformatted(store);
    write_store(world, edited);
    cJSON_free(edited);
    cJSON_Delete(store);
    free(text);
}

static void offers_no_models_while_its_only_account_is_disabled(void) {
    stub_world world;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    disable_first_account(&world);
    expect_catalog(&world, "", "a disabled account");
    world_close(&world);
}

static void refuses_the_models_when_a_setting_cannot_be_read(void) {
    stub_world world;
    world_open(&world, "{\"model_count\": \"many\"}");
    forebay_connector_models_answer answer = SPISOR_INIT(forebay_connector_models_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    CHECK(world.definition->models(world.definition->context, &answer, &refusal) == SPISOR_REFUSED);
    CHECK(refusal.detail != NULL && strstr(refusal.detail, "model_count") != NULL);
    world.definition->release_refusal(world.definition->context, &refusal);
    world_close(&world);
}

static void answers_503_naming_the_login_action_when_no_account_can_serve(void) {
    stub_world world;
    forebay_connector_handle_answer answer;
    world_open(&world, "{}");
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    expect_failure(&answer, 503, "FOREBAY_REPLY_PROVIDER_FAILURE", "login action", "no account");
    CHECK(answer.failure != NULL && answer.failure->has_retry_after == 0);
    released(&world, &answer);
    world_close(&world);
}

static void answers_503_saying_when_to_retry_while_every_account_is_cooling(const char *strategy) {
    stub_world world;
    forebay_connector_handle_answer failed;
    forebay_connector_handle_answer cooling;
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
    forebay_connector_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, "{\"fail_rate\": 1, \"latency_ms\": 30000}");
    world_login(&world, id, sizeof id);
    double began = stub_clock_steady();
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    CHECK(stub_clock_steady() - began < LONG_LATENCY / 2);
    expect_failure(&answer, 529, "FOREBAY_REPLY_PROVIDER_FAILURE", "Stub overloaded (fail_rate)", "fail_rate");
    released(&world, &answer);
    world_close(&world);
}

static void answers_thrown_naming_a_setting_it_cannot_read(const char *settings, const char *part) {
    stub_world world;
    forebay_connector_handle_answer answer;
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
    forebay_connector_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    write_store(&world, "not a store");
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    expect_thrown(&answer, "connector-stub could not serve the request", "an unreadable store");
    released(&world, &answer);
    world_close(&world);
}

static void answers_a_plain_reply_with_the_canned_text(void) {
    stub_world world;
    forebay_connector_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    expect_response(&answer, DEFAULT_TEXT, "a plain reply");
    released(&world, &answer);
    world_close(&world);
}

static void answers_a_response_text_with(const char *escaped, const char *expected) {
    stub_world world;
    forebay_connector_handle_answer answer;
    char settings[256];
    char id[ID_BYTES];
    snprintf(settings, sizeof settings, "{\"response_text\": \"%s\"}", escaped);
    world_open(&world, settings);
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    expect_response(&answer, expected, escaped);
    released(&world, &answer);
    world_close(&world);
}

/** Reads the stream to its end: how many events, their kinds in `kinds`, and the text the deltas carried. */
static size_t read_stream(stub_world *world, forebay_connector_stream *stream, uint32_t *kinds, char *text,
                          size_t capacity) {
    size_t count = 0;
    text[0] = '\0';
    for (;;) {
        forebay_connector_next_answer next = SPISOR_INIT(forebay_connector_next_answer);
        CHECK(connector_next(world->definition, stream, &next) == SPISOR_OK);
        if (next.kind != FOREBAY_CONNECTOR_NEXT_EVENT || count == 16) {
            CHECK(next.kind == FOREBAY_CONNECTOR_NEXT_END);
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
    forebay_connector_handle_answer answer;
    uint32_t kinds[16];
    char text[256];
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 1, 1, &answer) == SPISOR_OK);
    CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_STREAM && answer.stream != NULL);
    forebay_connector_stream *stream = answer.stream;
    released(&world, &answer);
    CHECK(read_stream(&world, stream, kinds, text, sizeof text) == 6);
    CHECK(memcmp(kinds, EXPECTED, sizeof EXPECTED) == 0);
    CHECK(strcmp(text, DEFAULT_TEXT) == 0);
    world.definition->release_stream(world.definition->context, stream);
    world_close(&world);
}

static void follows_the_streaming_setting_over_the_request(void) {
    stub_world world;
    forebay_connector_handle_answer forced;
    forebay_connector_handle_answer whole;
    char id[ID_BYTES];
    world_open(&world, "{\"streaming\": true}");
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 1, 0, &forced) == SPISOR_OK);
    CHECK(forced.kind == FOREBAY_CONNECTOR_HANDLE_STREAM);
    world.definition->release_stream(world.definition->context, forced.stream);
    released(&world, &forced);
    world_set(&world, "{\"streaming\": false}");
    CHECK(handled(&world, 2, 1, &whole) == SPISOR_OK);
    expect_response(&whole, DEFAULT_TEXT, "streaming false");
    released(&world, &whole);
    world_close(&world);
}

static spisor_status malformed_report(void *context, const forebay_accounts_report_argument *argument,
                                      forebay_accounts_report_answer *answer, spisor_refusal *refusal) {
    (void)context;
    (void)argument;
    (void)answer;
    return spisor_refuse_as(refusal, SPISOR_MALFORMED, "every number is not finite", NULL);
}

static void logs_why_a_report_was_declined_and_answers_still(void) {
    stub_world world;
    forebay_connector_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    forebay_accounts_definition declining = *world.connector->hooks.accounts.service;
    declining.report = malformed_report;
    world.connector->hooks.accounts.service = &declining;
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    expect_response(&answer, DEFAULT_TEXT, "a declined report");
    if (strstr(world.log, "went: every number is not finite") == NULL) {
        check_fail("a declined report", "logged \"%s\"", world.log);
    }
    released(&world, &answer);
    world_close(&world);
}

/** A handle run on a thread of its own, for a test that cancels it from another. */
typedef struct handling {
    stub_world *world;
    uint64_t token;
    forebay_connector_handle_answer answer;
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
    double began = stub_clock_steady();
    CHECK(start_test_thread(&thread, handle_on_thread, &call));
    stub_clock_pause(200);
    forebay_connector_cancel_argument cancel = SPISOR_INIT(forebay_connector_cancel_argument);
    cancel.token = 7;
    CHECK(world.definition->cancel(world.definition->context, &cancel, NULL) == SPISOR_OK);
    join_test_thread(&thread);
    CHECK(stub_clock_steady() - began < LONG_LATENCY / 2);
    expect_thrown(&call.answer, STUB_CANCELLED_MESSAGE, "a cancelled call");
    CHECK(strstr(world.log, "info " STUB_CANCELLED_MESSAGE) != NULL);
    released(&world, &call.answer);
    world_close(&world);
}

static void answers_a_cancel_of_a_token_it_does_not_know_and_changes_nothing(void) {
    stub_world world;
    forebay_connector_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    forebay_connector_cancel_argument cancel = SPISOR_INIT(forebay_connector_cancel_argument);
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
    forebay_connector_cancel_argument cancel = SPISOR_INIT(forebay_connector_cancel_argument);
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

static void cancel_token(const stub_world *world, uint64_t token) {
    forebay_connector_cancel_argument cancel = SPISOR_INIT(forebay_connector_cancel_argument);
    cancel.token = token;
    CHECK(world->definition->cancel(world->definition->context, &cancel, NULL) == SPISOR_OK);
}

/** The stream a request under `token` is answered with, the rest of the answer released. */
static forebay_connector_stream *stream_under(stub_world *world, uint64_t token) {
    forebay_connector_handle_answer answer;
    CHECK(handled(world, token, 1, &answer) == SPISOR_OK);
    CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_STREAM);
    forebay_connector_stream *stream = answer.stream;
    released(world, &answer);
    return stream;
}

/** A next run on a thread of its own, for a test that cancels its call from another. */
typedef struct reading {
    const stub_world *world;
    forebay_connector_stream *stream;
    forebay_connector_next_answer next;
} reading;

static void next_on_thread(void *data) {
    reading *call = data;
    forebay_connector_next_answer empty = SPISOR_INIT(forebay_connector_next_answer);
    call->next = empty;
    CHECK(connector_next(call->world->definition, call->stream, &call->next) == SPISOR_OK);
}

static void expect_stream_cancelled(reading *call) {
    if (call->next.kind != FOREBAY_CONNECTOR_NEXT_FAILURE || call->next.failure == NULL ||
        strcmp(call->next.failure, STUB_STREAM_CANCELLED_MESSAGE) != 0) {
        check_fail("a cancelled stream", "answered kind %u: %s", call->next.kind,
                   call->next.failure == NULL ? "(no failure)" : call->next.failure);
    }
}

static void ends_a_stream_whose_next_waits_when_its_token_is_cancelled(void) {
    stub_world world;
    char id[ID_BYTES];
    test_thread thread;
    world_open(&world, "{\"stream_latency_ms\": 30000}");
    world_login(&world, id, sizeof id);
    reading call = {&world, stream_under(&world, 5), {0}};
    double began = stub_clock_steady();
    CHECK(start_test_thread(&thread, next_on_thread, &call));
    stub_clock_pause(200);
    cancel_token(&world, 6);
    cancel_token(&world, 5);
    join_test_thread(&thread);
    CHECK(stub_clock_steady() - began < LONG_LATENCY / 2);
    expect_stream_cancelled(&call);
    world.definition->release_stream(world.definition->context, call.stream);
    world_close(&world);
}

static void ends_a_stream_cancelled_between_two_events_and_forgets_its_token_at_the_release(void) {
    stub_world world;
    forebay_connector_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    reading call = {&world, stream_under(&world, 5), {0}};
    next_on_thread(&call);
    CHECK(call.next.kind == FOREBAY_CONNECTOR_NEXT_EVENT);
    cancel_token(&world, 5);
    for (int reads = 0; reads < 2; reads++) {
        next_on_thread(&call);
        expect_stream_cancelled(&call);
    }
    world.definition->release_stream(world.definition->context, call.stream);
    cancel_token(&world, 5);
    CHECK(handled(&world, 5, 0, &answer) == SPISOR_OK);
    expect_response(&answer, DEFAULT_TEXT, "a later call under the token of a released stream");
    released(&world, &answer);
    world_close(&world);
}

static void waits_before_each_event_of_a_stream(void) {
    stub_world world;
    uint32_t kinds[16];
    char text[256];
    char id[ID_BYTES];
    world_open(&world, "{\"stream_latency_ms\": 20}");
    world_login(&world, id, sizeof id);
    forebay_connector_stream *stream = stream_under(&world, 5);
    double began = stub_clock_steady();
    CHECK(read_stream(&world, stream, kinds, text, sizeof text) == 6);
    CHECK(stub_clock_steady() - began >= 6 * 20);
    world.definition->release_stream(world.definition->context, stream);
    world_close(&world);
}

#define LIMIT_MILLISECONDS 60000.0
/** What `accounts` cools an account for on an error with the world's dice at one half. */
#define ERROR_COOLDOWN_AT_HALF_DICE 187.0

/** The world's settings limiting `account` until LIMIT_MILLISECONDS past the world's clock. */
static void limit_until_later(stub_world *world, const char *account) {
    char settings[256];
    snprintf(settings, sizeof settings, "{\"rate_limit_account\": \"%s\", \"rate_limit_until\": %.0f}", account,
             world_clock + LIMIT_MILLISECONDS);
    world_set(world, settings);
}

static void expect_rate_limited(const forebay_connector_handle_answer *answer, double retry, const char *label) {
    char expected[32];
    expect_failure(answer, 429, "FOREBAY_REPLY_RATE_LIMITED", "rate limited", label);
    const forebay_ir_failure *failure = answer->failure;
    CHECK(failure != NULL && failure->has_retry_after == 1 && failure->retry_after_milliseconds == retry);
    const char *seconds = header_of(failure, "retry-after");
    snprintf(expected, sizeof expected, "%.0f", ceil(retry / 1000));
    CHECK(seconds != NULL && strcmp(seconds, expected) == 0);
}

/** The time the store last saw `id` claimed, 0 when it holds no such account. */
static double last_used(const stub_world *world, const char *id) {
    char *text = world_store_text(world);
    cJSON *store = cJSON_Parse(text);
    double used = 0;
    const cJSON *account;
    cJSON_ArrayForEach(account, cJSON_GetObjectItemCaseSensitive(store, "accounts")) {
        const char *stored = text_member(account, "id");
        if (stored != NULL && strcmp(stored, id) == 0) {
            used = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(account, "lastUsed"));
        }
    }
    cJSON_Delete(store);
    free(text);
    return used;
}

/** The id the store last saw claimed, in a buffer the next call overwrites. */
static const char *claimed_last(const stub_world *world) {
    static char id[ID_BYTES];
    char *text = world_store_text(world);
    cJSON *store = cJSON_Parse(text);
    double latest = 0;
    const cJSON *account;
    cJSON_ArrayForEach(account, cJSON_GetObjectItemCaseSensitive(store, "accounts")) {
        const cJSON *used = cJSON_GetObjectItemCaseSensitive(account, "lastUsed");
        if (cJSON_IsNumber(used) && used->valuedouble > latest) {
            latest = used->valuedouble;
            snprintf(id, sizeof id, "%s", text_member(account, "id"));
        }
    }
    cJSON_Delete(store);
    free(text);
    return id;
}

#define TICK_MILLISECONDS 1000.0

/** A clock that moves on at every read, as one does over a latency wait. */
static double ticking_now(void) {
    world_clock += TICK_MILLISECONDS;
    return world_clock;
}

static void records_a_success_when_the_call_finished_and_not_when_it_claimed(void) {
    stub_world world;
    forebay_connector_handle_answer served;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    world.connector->hooks.now = ticking_now;
    double claimed_at = world_clock + TICK_MILLISECONDS;
    CHECK(handled(&world, 1, 0, &served) == SPISOR_OK);
    expect_response(&served, DEFAULT_TEXT, "a call with a moving clock");
    CHECK(last_used(&world, id) == claimed_at + TICK_MILLISECONDS);
    released(&world, &served);
    world_close(&world);
}

static void a_limited_account_answers_429_with_its_reset_and_the_next_request_falls_to_the_next(void) {
    stub_world world;
    forebay_connector_handle_answer limited;
    forebay_connector_handle_answer served;
    char first[ID_BYTES];
    char second[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, first, sizeof first);
    world_login(&world, second, sizeof second);
    limit_until_later(&world, first);
    double limited_at = world_clock;
    CHECK(handled(&world, 1, 0, &limited) == SPISOR_OK);
    expect_rate_limited(&limited, LIMIT_MILLISECONDS, "the limited account");
    world_clock += 1;
    CHECK(handled(&world, 2, 0, &served) == SPISOR_OK);
    expect_response(&served, DEFAULT_TEXT, "the next account");
    CHECK(last_used(&world, first) == limited_at);
    CHECK(last_used(&world, second) == world_clock);
    released(&world, &limited);
    released(&world, &served);
    world_close(&world);
}

static void each_account_in_turn_answers_429_and_then_the_soonest_reset(void) {
    stub_world world;
    forebay_connector_handle_answer answers[3];
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    world_login(&world, id, sizeof id);
    limit_until_later(&world, "*");
    for (size_t index = 0; index < 3; index++) {
        CHECK(handled(&world, index + 1, 0, &answers[index]) == SPISOR_OK);
    }
    expect_rate_limited(&answers[0], LIMIT_MILLISECONDS, "the first account");
    expect_rate_limited(&answers[1], LIMIT_MILLISECONDS, "the second account");
    expect_rate_limited(&answers[2], LIMIT_MILLISECONDS, "no account left");
    for (size_t index = 0; index < 3; index++) {
        released(&world, &answers[index]);
    }
    world_close(&world);
}

static void serves_again_once_the_reset_has_passed(void) {
    stub_world world;
    forebay_connector_handle_answer limited;
    forebay_connector_handle_answer served;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    limit_until_later(&world, id);
    CHECK(handled(&world, 1, 0, &limited) == SPISOR_OK);
    expect_rate_limited(&limited, LIMIT_MILLISECONDS, "before the reset");
    world_clock += LIMIT_MILLISECONDS;
    CHECK(handled(&world, 2, 0, &served) == SPISOR_OK);
    expect_response(&served, DEFAULT_TEXT, "at the reset");
    released(&world, &limited);
    released(&world, &served);
    world_close(&world);
}

static void a_limit_on_another_account_leaves_this_one_serving(void) {
    stub_world world;
    forebay_connector_handle_answer served;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    limit_until_later(&world, "stub-9@example.com");
    CHECK(handled(&world, 1, 0, &served) == SPISOR_OK);
    expect_response(&served, DEFAULT_TEXT, "an account the limit does not name");
    released(&world, &served);
    world_close(&world);
}

static void a_limit_that_names_nobody_logged_in_leaves_the_503_with_its_login_text(const char *account) {
    stub_world world;
    forebay_connector_handle_answer answer;
    world_open(&world, "{}");
    limit_until_later(&world, account);
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    expect_failure(&answer, 503, "FOREBAY_REPLY_PROVIDER_FAILURE", "login action", account);
    CHECK(answer.failure != NULL && answer.failure->has_retry_after == 0);
    released(&world, &answer);
    world_close(&world);
}

/** The only account cools on an error, before the limit could answer for it. */
static void a_limit_leaves_the_503_to_an_account_cooling_on_an_error(const char *account) {
    stub_world world;
    forebay_connector_handle_answer failed;
    forebay_connector_handle_answer cooling;
    char id[ID_BYTES];
    world_open(&world, "{\"fail_rate\": 1}");
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 1, 0, &failed) == SPISOR_OK);
    limit_until_later(&world, account);
    CHECK(handled(&world, 2, 0, &cooling) == SPISOR_OK);
    expect_failure(&cooling, 503, "FOREBAY_REPLY_PROVIDER_FAILURE", "cooling down", account);
    CHECK(cooling.failure != NULL && cooling.failure->has_retry_after == 1);
    released(&world, &failed);
    released(&world, &cooling);
    world_close(&world);
}

static void a_limit_holds_no_account_that_is_disabled(void) {
    stub_world world;
    forebay_connector_handle_answer limited;
    forebay_connector_handle_answer answer;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    limit_until_later(&world, id);
    CHECK(handled(&world, 1, 0, &limited) == SPISOR_OK);
    disable_first_account(&world);
    CHECK(handled(&world, 2, 0, &answer) == SPISOR_OK);
    expect_failure(&answer, 503, "FOREBAY_REPLY_PROVIDER_FAILURE", "login action", "a disabled limited account");
    released(&world, &limited);
    released(&world, &answer);
    world_close(&world);
}

/** One account limited for a minute, the other cooling on an error for less, so the wait is the other's. */
static void a_pool_limited_in_part_answers_the_limit_with_the_wait_of_the_soonest(const char *strategy) {
    stub_world world;
    forebay_connector_handle_answer answers[3];
    char settings[128];
    char id[ID_BYTES];
    snprintf(settings, sizeof settings, "{\"account_selection_strategy\": \"%s\"}", strategy);
    world_open(&world, settings);
    world_login(&world, id, sizeof id);
    world_login(&world, id, sizeof id);
    limit_until_later(&world, "*");
    CHECK(handled(&world, 1, 0, &answers[0]) == SPISOR_OK);
    limit_until_later(&world, claimed_last(&world));
    world_set(&world, "{\"fail_rate\": 1}");
    CHECK(handled(&world, 2, 0, &answers[1]) == SPISOR_OK);
    CHECK(answers[1].failure != NULL && answers[1].failure->status == 529);
    CHECK(handled(&world, 3, 0, &answers[2]) == SPISOR_OK);
    expect_rate_limited(&answers[2], ERROR_COOLDOWN_AT_HALF_DICE, strategy);
    for (size_t index = 0; index < 3; index++) {
        released(&world, &answers[index]);
    }
    world_close(&world);
}

/** `accounts` never shortens a cooldown, so taking the limit back frees nobody it answered for already. */
static void clearing_the_limit_leaves_an_account_it_answered_for_cooling(void) {
    stub_world world;
    forebay_connector_handle_answer limited;
    forebay_connector_handle_answer cooling;
    char id[ID_BYTES];
    world_open(&world, "{}");
    world_login(&world, id, sizeof id);
    limit_until_later(&world, id);
    CHECK(handled(&world, 1, 0, &limited) == SPISOR_OK);
    world_set(&world, "{\"rate_limit_account\": \"\"}");
    CHECK(handled(&world, 2, 0, &cooling) == SPISOR_OK);
    expect_failure(&cooling, 503, "FOREBAY_REPLY_PROVIDER_FAILURE", "cooling down", "a limit taken back");
    CHECK(cooling.failure != NULL && cooling.failure->retry_after_milliseconds == LIMIT_MILLISECONDS);
    released(&world, &limited);
    released(&world, &cooling);
    world_close(&world);
}

#define LONG_ID_BYTES 600

/** An `a` and then e with an acute accent in two bytes, over and over, which a cut at an even length would halve. */
static void fill_long_id(char id[LONG_ID_BYTES]) {
    memset(id, 0, LONG_ID_BYTES);
    id[0] = 'a';
    for (size_t index = 1; index + 2 < LONG_ID_BYTES; index += 2) {
        memcpy(id + index, "\xC3\xA9", 2);
    }
}

static void store_account(const stub_world *world, const char *id) {
    char text[LONG_ID_BYTES + 64];
    snprintf(text, sizeof text, "{\"accounts\": [{\"id\": \"%s\"}]}", id);
    write_store(world, text);
}

static void names_a_limited_account_whole_however_long_its_id(void) {
    stub_world world;
    forebay_connector_handle_answer answer;
    char id[LONG_ID_BYTES];
    char expected[LONG_ID_BYTES + 128];
    fill_long_id(id);
    world_open(&world, "{}");
    store_account(&world, id);
    limit_until_later(&world, "*");
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    snprintf(expected, sizeof expected, "the stub account %s is rate limited until its reset", id);
    expect_failure(&answer, 429, "FOREBAY_REPLY_RATE_LIMITED", expected, "a long id");
    released(&world, &answer);
    world_close(&world);
}

static void logs_a_failed_report_whole_however_long_the_id(void) {
    stub_world world;
    forebay_connector_handle_answer answer;
    char id[LONG_ID_BYTES];
    fill_long_id(id);
    world_open(&world, "{}");
    store_account(&world, id);
    forebay_accounts_definition declining = *world.connector->hooks.accounts.service;
    declining.report = malformed_report;
    world.connector->hooks.accounts.service = &declining;
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    CHECK(strstr(world.log, id) != NULL && strstr(world.log, "went: every number is not finite") != NULL);
    released(&world, &answer);
    world_close(&world);
}

static void writes_the_retry_after_of_a_reset_however_far(void) {
    stub_world world;
    forebay_connector_handle_answer answer;
    char id[ID_BYTES];
    char expected[400];
    world_open(&world, "{\"rate_limit_account\": \"*\", \"rate_limit_until\": 1e300}");
    world_login(&world, id, sizeof id);
    CHECK(handled(&world, 1, 0, &answer) == SPISOR_OK);
    snprintf(expected, sizeof expected, "%.0f", 1e300 / 1000);
    const char *seconds = header_of(answer.failure, "retry-after");
    if (seconds == NULL || strcmp(seconds, expected) != 0) {
        check_fail("a reset far ahead", "the retry-after is \"%s\"", seconds == NULL ? "(none)" : seconds);
    }
    released(&world, &answer);
    world_close(&world);
}

/** What routing's `outcome`, which decides whether a proxy falls back, reads of a failure the stub answered. */
static forebay_outcome_answer outcome_of(const forebay_ir_failure *failure) {
    const forebay_routing_definition *routing = forebay_routing_definition_of();
    forebay_outcome_argument argument = SPISOR_INIT(forebay_outcome_argument);
    forebay_outcome_answer answer = SPISOR_INIT(forebay_outcome_answer);
    argument.status = failure->status;
    argument.headers = failure->headers;
    argument.header_count = failure->header_count;
    argument.now = world_clock;
    argument.has_retry_after = failure->has_retry_after;
    argument.retry_after_milliseconds = failure->retry_after_milliseconds;
    CHECK(routing->outcome(routing->context, &argument, &answer, NULL) == SPISOR_OK);
    return answer;
}

/** Routing falls back to the next chain entry on a rate limit and on no other FAILURE; a THROWN falls back too. */
static void routing_reads_the_limit_as_a_rate_limit_with_its_reset_and_the_503_as_none(void) {
    stub_world world;
    forebay_connector_handle_answer limited;
    forebay_connector_handle_answer unavailable;
    char id[ID_BYTES];
    world_open(&world, "{}");
    CHECK(handled(&world, 1, 0, &unavailable) == SPISOR_OK);
    world_login(&world, id, sizeof id);
    limit_until_later(&world, id);
    CHECK(handled(&world, 2, 0, &limited) == SPISOR_OK);
    forebay_outcome_answer limit = outcome_of(limited.failure);
    forebay_outcome_answer none = outcome_of(unavailable.failure);
    CHECK(limit.rate_limited == 1 && limit.has_reset_at == 1 && limit.reset_at == world_clock + LIMIT_MILLISECONDS);
    CHECK(none.rate_limited == 0);
    released(&world, &limited);
    released(&world, &unavailable);
    world_close(&world);
}

static void refuses_an_argument_short_of_its_first_shape(void) {
    stub_world world;
    world_open(&world, "{}");
    forebay_connector_handle_answer answer = SPISOR_INIT(forebay_connector_handle_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    CHECK(world.definition->handle(world.definition->context, NULL, &answer, &refusal) == SPISOR_MALFORMED);
    world.definition->release_refusal(world.definition->context, &refusal);
    CHECK(world.definition->cancel(world.definition->context, NULL, NULL) == SPISOR_MALFORMED);
    world_close(&world);
}

/** Expects the accounts as `<n>:+` for one that is free, `<n>:<milliseconds>` for a limit and `<n>:-` else. */
static void expect_accounts(stub_world *world, const char *expected) {
    forebay_connector_accounts_argument argument = SPISOR_INIT(forebay_connector_accounts_argument);
    forebay_connector_accounts_answer answer = SPISOR_INIT(forebay_connector_accounts_answer);
    char told[256] = "";
    argument.model = "stub-model";
    CHECK(world->definition->accounts(world->definition->context, &argument, &answer, NULL) == SPISOR_OK);
    for (size_t index = 0; index < answer.count; index++) {
        const forebay_provider_account *account = &answer.accounts[index];
        char stands[64];
        snprintf(stands, sizeof stands, "%.0f", account->available_at - world_clock);
        snprintf(told + strlen(told), sizeof told - strlen(told), "%s%c:%s", index == 0 ? "" : " ",
                 account->id[strlen("stub-")], account->available ? "+" : account->knows_available_at ? stands : "-");
    }
    world->definition->release_accounts_answer(world->definition->context, &answer);
    CHECK(answer.accounts == NULL && answer.count == 0 && answer.storage == NULL);
    if (strcmp(told, expected) != 0) {
        check_fail(expected, "the accounts are %s", told);
    }
}

/** Serves on `account`, NULL for the pool's own pick, expecting `kind` from the account `named`. */
static void expect_served_on(stub_world *world, const char *account, uint32_t kind, const char *named) {
    forebay_ir_request request;
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer answer = SPISOR_INIT(forebay_connector_handle_answer);
    memset(&request, 0, sizeof request);
    request.size = (uint32_t)sizeof request;
    argument.request = &request;
    argument.account = account;
    CHECK(world->definition->handle(world->definition->context, &argument, &answer, NULL) == SPISOR_OK);
    if (answer.kind != kind || answer.account == NULL || strcmp(answer.account, named) != 0) {
        check_fail(named, "answered kind %u on %s", answer.kind, answer.account == NULL ? "(none)" : answer.account);
    }
    released(world, &answer);
}

/** What a proxy goes on with in the same request, once the account that was picked is limited. */
static void names_the_account_that_failed_and_serves_on_the_one_it_is_told(void) {
    stub_world world;
    char first[64];
    char second[64];
    world_open(&world, "{}");
    expect_accounts(&world, "");
    world_login(&world, first, sizeof first);
    world_login(&world, second, sizeof second);
    expect_accounts(&world, "1:+ 2:+");
    limit_until_later(&world, first);
    expect_served_on(&world, NULL, FOREBAY_CONNECTOR_HANDLE_FAILURE, first);
    expect_accounts(&world, "1:60000 2:+");
    forebay_connector_accounts_argument malformed = SPISOR_INIT(forebay_connector_accounts_argument);
    forebay_connector_accounts_answer answer = SPISOR_INIT(forebay_connector_accounts_answer);
    CHECK(world.definition->accounts(world.definition->context, &malformed, &answer, NULL) == SPISOR_MALFORMED);
    expect_served_on(&world, second, FOREBAY_CONNECTOR_HANDLE_RESPONSE, second);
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
    logs_why_a_report_was_declined_and_answers_still();
    answers_a_plain_reply_with_the_canned_text();
    answers_a_response_text_with("", BLANK_TEXT);
    answers_a_response_text_with(" \\t\\n\\u000b\\f\\r", BLANK_TEXT);
    answers_a_response_text_with("\\u00a0\\u1680\\u2000\\u2001\\u2002\\u2003\\u2004\\u2005\\u2006", BLANK_TEXT);
    answers_a_response_text_with("\\u2007\\u2008\\u2009\\u200a\\u2028\\u2029\\u202f\\u205f\\u3000\\ufeff", BLANK_TEXT);
    answers_a_response_text_with("\\u200b", "\xE2\x80\x8B (served by stub-model)");
    answers_a_response_text_with("\\u0085", "\xC2\x85 (served by stub-model)");
    answers_a_response_text_with("\\u00a0hi ", "\xC2\xA0hi  (served by stub-model)");
    answers_a_streamed_reply_as_the_six_events_of_a_text_message();
    follows_the_streaming_setting_over_the_request();
    ends_a_call_early_when_it_is_cancelled_during_the_latency_wait();
    answers_a_cancel_of_a_token_it_does_not_know_and_changes_nothing();
    cancels_only_the_call_its_token_names_when_two_run_together();
    ends_a_stream_whose_next_waits_when_its_token_is_cancelled();
    ends_a_stream_cancelled_between_two_events_and_forgets_its_token_at_the_release();
    waits_before_each_event_of_a_stream();
    records_a_success_when_the_call_finished_and_not_when_it_claimed();
    a_limited_account_answers_429_with_its_reset_and_the_next_request_falls_to_the_next();
    each_account_in_turn_answers_429_and_then_the_soonest_reset();
    serves_again_once_the_reset_has_passed();
    a_limit_on_another_account_leaves_this_one_serving();
    a_limit_that_names_nobody_logged_in_leaves_the_503_with_its_login_text("typo@example.com");
    a_limit_that_names_nobody_logged_in_leaves_the_503_with_its_login_text("*");
    a_limit_leaves_the_503_to_an_account_cooling_on_an_error("typo@example.com");
    a_limit_leaves_the_503_to_an_account_cooling_on_an_error("stub-1@example.com");
    a_limit_leaves_the_503_to_an_account_cooling_on_an_error("*");
    a_limit_holds_no_account_that_is_disabled();
    clearing_the_limit_leaves_an_account_it_answered_for_cooling();
    names_a_limited_account_whole_however_long_its_id();
    logs_a_failed_report_whole_however_long_the_id();
    writes_the_retry_after_of_a_reset_however_far();
    a_pool_limited_in_part_answers_the_limit_with_the_wait_of_the_soonest("hybrid");
    a_pool_limited_in_part_answers_the_limit_with_the_wait_of_the_soonest("round-robin");
    routing_reads_the_limit_as_a_rate_limit_with_its_reset_and_the_503_as_none();
    refuses_an_argument_short_of_its_first_shape();
    names_the_account_that_failed_and_serves_on_the_one_it_is_told();
    return check_summary("provider_test");
}
