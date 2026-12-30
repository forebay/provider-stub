/**
 * @file
 * The methods of `connector-stub:accounts`, which the manifest's `login` and `accounts` actions call, over
 * forebay-library's real `accounts` in a store whose folder does not exist yet.
 */

#include "stub_world.h"

#include "plugin_actions.h"
#include "spisor/json_value.h"

typedef struct listed_account {
    const char *id;
    const char *state;
} listed_account;

/** Calls the method `name` with the text `value` under `member`, or with nothing when `member` is NULL. */
static weivel_c_status called_with(plugin_actions *actions, const char *name, const char *member, const char *value,
                                   weivel_c_operation_answer *answer) {
    weivel_standard_value given;
    weivel_standard_entry entry;
    memset(&given, 0, sizeof given);
    memset(&entry, 0, sizeof entry);
    if (member != NULL) {
        entry.key = member;
        entry.key_length = strlen(member);
        entry.value.kind = WEIVEL_STANDARD_VALUE_TEXT;
        entry.value.text = value;
        entry.value.length = strlen(value);
        given.kind = WEIVEL_STANDARD_VALUE_RECORD;
        given.entries = &entry;
        given.count = 1;
    }
    weivel_c_operation_answer empty = WEIVEL_INIT(weivel_c_operation_answer);
    *answer = empty;
    for (size_t index = 0; index < PLUGIN_ACTION_COUNT; index++) {
        if (strcmp(actions->operations[index].name, name) == 0) {
            return actions->operations[index].call(actions->operations[index].data, &given, answer);
        }
    }
    return WEIVEL_C_STATUS_NONE;
}

static weivel_c_status called(plugin_actions *actions, const char *name, weivel_c_operation_answer *answer) {
    return called_with(actions, name, NULL, NULL, answer);
}

static void finished(weivel_c_operation_answer *answer) {
    if (answer->release != NULL) {
        answer->release(answer->release_data, answer);
    }
}

static const spisor_value *result_of(const weivel_c_operation_answer *answer) {
    return (const spisor_value *)&answer->result;
}

static void expect_added(plugin_actions *actions, const char *expected) {
    weivel_c_operation_answer answer;
    CHECK(called(actions, "login", &answer) == WEIVEL_C_STATUS_OK);
    const spisor_value *added = spisor_value_member(result_of(&answer), "added", 5);
    if (added == NULL || added->kind != SPISOR_VALUE_TEXT || strcmp(added->text, expected) != 0) {
        check_fail("login", "expected %s added, got %s", expected, added == NULL ? "nothing" : added->text);
    }
    finished(&answer);
}

static void expect_listed(plugin_actions *actions, const listed_account *expected, size_t count) {
    weivel_c_operation_answer answer;
    CHECK(called(actions, "list", &answer) == WEIVEL_C_STATUS_OK);
    const spisor_value *accounts = spisor_value_member(result_of(&answer), "items", 5);
    CHECK(accounts != NULL && accounts->kind == SPISOR_VALUE_LIST && accounts->count == count);
    for (size_t index = 0; accounts != NULL && index < accounts->count && index < count; index++) {
        const spisor_value *id = spisor_value_member(&accounts->items[index], "id", 2);
        const spisor_value *state = spisor_value_member(&accounts->items[index], "state", 5);
        CHECK(id != NULL && strcmp(id->text, expected[index].id) == 0);
        CHECK(state != NULL && strcmp(state->text, expected[index].state) == 0);
    }
    finished(&answer);
}

static void logs_accounts_in_and_lists_them_making_the_store_folder(void) {
    stub_world world;
    world_open(&world, "{}");
    char folder[WORLD_PATH_BYTES + 16];
    char store[WORLD_PATH_BYTES + 32];
    snprintf(folder, sizeof folder, "%s/plugin", world.folder);
    snprintf(store, sizeof store, "%s/accounts.json", folder);
    stub_accounts accounts = {forebay_accounts_definition_of(), store, folder};
    plugin_actions actions;
    plugin_actions_describe(&actions, &accounts, world.connector, world_now);
    listed_account none[1] = {{"", ""}};
    expect_listed(&actions, none, 0);
    expect_added(&actions, "stub-1@example.com");
    expect_added(&actions, "stub-2@example.com");
    listed_account both[] = {{"stub-1@example.com", "ready"}, {"stub-2@example.com", "ready"}};
    expect_listed(&actions, both, 2);
    world_close(&world);
}

static void answers_a_failure_with_the_reason_the_store_gives(void) {
    stub_world world;
    world_open(&world, "{}");
    FILE *file = fopen(world.store, "wb");
    fputs("not a store", file);
    fclose(file);
    plugin_actions actions;
    plugin_actions_describe(&actions, &world.connector->hooks.accounts, world.connector, world_now);
    weivel_c_operation_answer answer;
    CHECK(called(&actions, "login", &answer) == WEIVEL_C_STATUS_FAILED);
    CHECK(answer.reason != NULL && answer.reason[0] != '\0');
    finished(&answer);
    world_close(&world);
}

/** Expects the call to have answered exactly the JSON `expected`, and releases its answer. */
static void expect_json(weivel_c_operation_answer *answer, const char *expected) {
    cJSON *wanted = cJSON_Parse(expected);
    cJSON *got = NULL;
    CHECK(wanted != NULL && spisor_json_of_value(result_of(answer), &got) == SPISOR_OK);
    if (got == NULL || !json_equal(got, wanted)) {
        char *text = cJSON_PrintUnformatted(got);
        check_fail("list", "expected %s, got %s", expected, text == NULL ? "nothing" : text);
        cJSON_free(text);
    }
    cJSON_Delete(wanted);
    cJSON_Delete(got);
    finished(answer);
}

static void expect_done(plugin_actions *actions, const char *name, const char *id) {
    weivel_c_operation_answer answer;
    if (called_with(actions, name, "account", id, &answer) != WEIVEL_C_STATUS_OK) {
        check_fail(name, "%s", answer.reason == NULL ? "(no reason)" : answer.reason);
    }
    finished(&answer);
}

static void expect_refused(plugin_actions *actions, const char *name, const char *member, const char *value,
                           const char *part) {
    weivel_c_operation_answer answer;
    CHECK(called_with(actions, name, member, value, &answer) == WEIVEL_C_STATUS_FAILED);
    if (answer.reason == NULL || strstr(answer.reason, part) == NULL) {
        check_fail(name, "expected \"%s\", got \"%s\"", part, answer.reason == NULL ? "(no reason)" : answer.reason);
    }
    finished(&answer);
}

static void a_sign_in_asks_for_its_code_and_takes_that_one_alone(void) {
    stub_world world;
    world_open(&world, "{}");
    plugin_actions actions;
    plugin_actions_describe(&actions, &world.connector->hooks.accounts, world.connector, world_now);
    weivel_c_operation_answer answer;
    CHECK(called(&actions, "signIn", &answer) == WEIVEL_C_STATUS_OK);
    const spisor_value *ask = spisor_value_member(result_of(&answer), "ask", 3);
    const spisor_value *input = ask == NULL ? NULL : spisor_value_member(ask, "input", 5);
    const spisor_value *url = ask == NULL ? NULL : spisor_value_member(ask, "url", 3);
    CHECK(input != NULL && strcmp(input->text, "code") == 0);
    CHECK(url != NULL && strncmp(url->text, "https://example.com/", 20) == 0);
    finished(&answer);
    listed_account none[1] = {{"", ""}};
    expect_listed(&actions, none, 0);
    expect_refused(&actions, "signIn", "code", "wrong", "not the code");
    expect_listed(&actions, none, 0);
    CHECK(called_with(&actions, "signIn", "code", "stub-code", &answer) == WEIVEL_C_STATUS_OK);
    finished(&answer);
    listed_account one[] = {{"stub-1@example.com", "ready"}};
    expect_listed(&actions, one, 1);
    world_close(&world);
}

static void an_account_is_paused_resumed_and_removed(void) {
    stub_world world;
    world_open(&world, "{}");
    plugin_actions actions;
    plugin_actions_describe(&actions, &world.connector->hooks.accounts, world.connector, world_now);
    expect_added(&actions, "stub-1@example.com");
    expect_done(&actions, "pause", "stub-1@example.com");
    listed_account paused[] = {{"stub-1@example.com", "paused"}};
    expect_listed(&actions, paused, 1);
    expect_done(&actions, "resume", "stub-1@example.com");
    listed_account ready[] = {{"stub-1@example.com", "ready"}};
    expect_listed(&actions, ready, 1);
    expect_refused(&actions, "pause", "account", "nobody", "no such account");
    expect_refused(&actions, "remove", "account", "nobody", "no such account");
    expect_refused(&actions, "remove", NULL, NULL, "needs an account's id");
    expect_done(&actions, "remove", "stub-1@example.com");
    listed_account none[1] = {{"", ""}};
    expect_listed(&actions, none, 0);
    world_close(&world);
}

static void a_limited_account_is_listed_with_when_it_frees(void) {
    stub_world world;
    world_open(&world, "{}");
    plugin_actions actions;
    plugin_actions_describe(&actions, &world.connector->hooks.accounts, world.connector, world_now);
    expect_added(&actions, "stub-1@example.com");
    stub_report limited = {"stub-1@example.com", FOREBAY_ACCOUNTS_RATE_LIMITED, world_now(), 0, 1,
                           world_now() + 60000};
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    CHECK(stub_accounts_report(&world.connector->hooks.accounts, &limited, &refusal) == SPISOR_OK);
    spisor_refusal_release(&refusal);
    weivel_c_operation_answer answer;
    CHECK(called(&actions, "list", &answer) == WEIVEL_C_STATUS_OK);
    char expected[512];
    snprintf(expected, sizeof expected,
             "{\"items\": [{\"id\": \"stub-1@example.com\", \"label\": \"stub-1@example.com\", \"credential\": \"login\", "
             "\"state\": \"limited\", \"until\": %.0f}], \"models\": ["
             "{\"id\": \"stub-model\", \"name\": \"Stub Default\", \"context\": 200000}, "
             "{\"id\": \"stub-pro\", \"name\": \"Stub Pro\", \"context\": 200000}, "
             "{\"id\": \"stub-fast\", \"name\": \"Stub Fast\", \"context\": 200000}], "
             "\"provider\": \"connector-stub\"}",
             world_now() + 60000);
    expect_json(&answer, expected);
    world_close(&world);
}

int main(void) {
    spisor_json_use_library_allocator();
    logs_accounts_in_and_lists_them_making_the_store_folder();
    answers_a_failure_with_the_reason_the_store_gives();
    a_sign_in_asks_for_its_code_and_takes_that_one_alone();
    an_account_is_paused_resumed_and_removed();
    a_limited_account_is_listed_with_when_it_frees();
    return check_summary("actions_test");
}
