/**
 * @file
 * The methods of `provider-stub:accounts`, which the manifest's `login` and `accounts` actions call, over
 * forebay-library's real `accounts` in a store whose folder does not exist yet.
 */

#include "stub_world.h"

#include "plugin_actions.h"

typedef struct listed_account {
    const char *id;
    int enabled;
} listed_account;

static weivel_c_status called(plugin_actions *actions, const char *name, weivel_c_operation_answer *answer) {
    weivel_standard_value none;
    memset(&none, 0, sizeof none);
    weivel_c_operation_answer empty = WEIVEL_INIT(weivel_c_operation_answer);
    *answer = empty;
    for (size_t index = 0; index < PLUGIN_ACTION_COUNT; index++) {
        if (strcmp(actions->operations[index].name, name) == 0) {
            return actions->operations[index].call(actions->operations[index].data, &none, answer);
        }
    }
    return WEIVEL_C_STATUS_NONE;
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
    const spisor_value *accounts = spisor_value_member(result_of(&answer), "accounts", 8);
    CHECK(accounts != NULL && accounts->kind == SPISOR_VALUE_LIST && accounts->count == count);
    for (size_t index = 0; accounts != NULL && index < accounts->count && index < count; index++) {
        const spisor_value *id = spisor_value_member(&accounts->items[index], "id", 2);
        const spisor_value *enabled = spisor_value_member(&accounts->items[index], "enabled", 7);
        CHECK(id != NULL && strcmp(id->text, expected[index].id) == 0);
        CHECK(enabled != NULL && enabled->kind == SPISOR_VALUE_BOOLEAN &&
              (int)enabled->boolean == expected[index].enabled);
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
    plugin_actions_describe(&actions, &accounts, world.provider->calls, world_now);
    listed_account none[1] = {{"", 0}};
    expect_listed(&actions, none, 0);
    expect_added(&actions, "stub-1@example.com");
    expect_added(&actions, "stub-2@example.com");
    listed_account both[] = {{"stub-1@example.com", 1}, {"stub-2@example.com", 1}};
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
    plugin_actions_describe(&actions, &world.provider->hooks.accounts, world.provider->calls, world_now);
    weivel_c_operation_answer answer;
    CHECK(called(&actions, "login", &answer) == WEIVEL_C_STATUS_FAILED);
    CHECK(answer.reason != NULL && answer.reason[0] != '\0');
    finished(&answer);
    world_close(&world);
}

int main(void) {
    spisor_json_use_library_allocator();
    logs_accounts_in_and_lists_them_making_the_store_folder();
    answers_a_failure_with_the_reason_the_store_gives();
    return check_summary("actions_test");
}
