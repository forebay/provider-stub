/**
 * @file
 * The stub through the real host: spisor-host installs a loader requiring this repo's built plugin, listed from its
 * own plugin.json, and the test-only caller plugin, both in the c-host layer, beside the built forebay-library, whose
 * `accounts` the stub consumes and whose `forebay.provider` contract the host checks the stub's provide against. Each
 * action is one run of the host: the stub's own `login` and `accounts`, and the caller's calls of the contract.
 */

#include <time.h>

#include "c_plugin_fixture.h"

#define STUB "provider-stub"
#define CALLER "provider-caller"
#define CALLER_SERVICE CALLER ":calls"
#define SERVED_TEXT "Hello from provider-stub: the provider pipeline works end to end. (served by stub-model)"
#define CANCELLED_TEXT "provider-stub's call was cancelled before it was served"
#define MANIFEST_BYTES 4096
#define SETTINGS_BYTES 512
#define LIMIT_MILLISECONDS 600000.0

/** The caller's manifest: it consumes the capability, and each action calls one of its methods. */
static void list_caller(host_world *world) {
    char manifest[MANIFEST_BYTES];
    snprintf(manifest, sizeof manifest,
             "{\"id\": \"" CALLER "\", \"importName\": \"" CALLER "\", \"api\": 1, \"version\": \"1.0.0\", "
             "\"language\": \"c\", \"entry\": \"%s\", "
             "\"capabilities\": {\"provides\": [], \"consumes\": [\"forebay.provider\"]}, "
             "\"services\": {\"provides\": [\"" CALLER_SERVICE "\"], \"consumes\": []}, "
             "\"actions\": {"
             "\"count\": {\"call\": {\"service\": \"" CALLER_SERVICE "\", \"method\": \"count\"}}, "
             "\"models\": {\"call\": {\"service\": \"" CALLER_SERVICE "\", \"method\": \"models\"}}, "
             "\"handle\": {\"call\": {\"service\": \"" CALLER_SERVICE "\", \"method\": \"handle\"}}, "
             "\"handle-stream\": {\"call\": {\"service\": \"" CALLER_SERVICE "\", \"method\": \"handle\", "
             "\"argument\": {\"stream\": \"yes\"}}}, "
             "\"cancel\": {\"call\": {\"service\": \"" CALLER_SERVICE "\", \"method\": \"cancel-during-latency\"}}}}",
             file_name_of(CALLER_PLUGIN_PATH));
    char *folder = runtime_joined(world->base.root, "inputs/" CALLER);
    write_in(folder, "plugin.json", manifest);
    char *manifest_path = runtime_joined(folder, "plugin.json");
    list_built_plugin(world, manifest_path, CALLER_PLUGIN_PATH);
    spisor_memory_release(manifest_path);
    spisor_memory_release(folder);
}

/** forebay-library as built: its declaration beside its binary, at the version the declaration says. */
static void list_forebay_library(install_base *base) {
    cJSON *declaration = json_in(FOREBAY_LIBRARY_SOURCE_PATH, "library.json");
    const char *version = text_at(declaration, "version");
    cJSON *item = catalog_item(base, "forebay-library", "library", NULL, version);
    char *declaration_path = runtime_joined(FOREBAY_LIBRARY_SOURCE_PATH, "library.json");
    list_platform_copy(base, item, "forebay-library", version, "library.json", declaration_path);
    list_platform_copy(base, item, "forebay-library", version, file_name_of(FOREBAY_LIBRARY_PATH),
                       FOREBAY_LIBRARY_PATH);
    spisor_memory_release(declaration_path);
    cJSON_Delete(declaration);
}

/** A world whose loader requires the stub and the caller, the stub's settings `settings`, a JSON object's text. */
static void install_world(host_world *world, const char *label, const char *settings) {
    start_world_at(world, "stub-proof", label);
    install_fake_application(world);
    install_base *base = &world->base;
    list_native_spisor_host(base, "1.0.0");
    char *runtime_folder = runtime_joined(PLAIN_HTTP_BUNDLES_PATH, "runtime");
    list_runtime_staged_in(base, runtime_folder);
    spisor_memory_release(runtime_folder);
    cJSON *application = application_json(APPLICATION_ID, APPLICATION_ID, "{\"fake\": \"fixture-pkg\"}");
    list_loader_requiring(base, LOADER_ID, "1.0.0", application, "[]", 0, "[]", "[\"" STUB "\", \"" CALLER "\"]");
    list_built_plugin(world, STUB_MANIFEST_PATH, STUB_PLUGIN_PATH);
    write_portable_settings(world, STUB, settings);
    list_caller(world);
    list_forebay_library(base);
    list_staged_c_host(base);
    write_catalog(base);
    CHECK(world_install(world, NULL, world->bin) == 0);
}

/** Runs `plugin`'s `action` once, expecting it to succeed and to print `expected` and `also`, NULL for nothing more. */
static void expect_action_printing(host_world *world, const char *plugin, const char *action, const char *expected,
                                   const char *also) {
    program run;
    int code = run_action(world, &run, plugin, action);
    if (code != 0) {
        fprintf(stderr, "%s %s answered %d: %s\n%s\n", plugin, action, code, run.out, run.err);
        check_failures++;
    }
    expect_contains(run.out, expected, action);
    if (also != NULL) {
        expect_contains(run.out, also, action);
    }
    program_free(&run);
}

static void expect_action(host_world *world, const char *plugin, const char *action, const char *expected) {
    expect_action_printing(world, plugin, action, expected, NULL);
}

static double milliseconds_now(void) {
    struct timespec now;
    timespec_get(&now, TIME_UTC);
    return (double)now.tv_sec * 1000.0 + (double)(now.tv_nsec / 1000000);
}

/**
 * (1) The host verifies the stub's provide against forebay-library's contract, so the caller finds it; (2) no models
 * before a login and the three after; (3) a plain and a streamed reply; (4) the accounts action lists the account.
 */
static void the_stub_serves_through_the_host_after_its_login_action(void) {
    host_world world;
    install_world(&world, "serves", "{}");
    expect_action(&world, CALLER, "count", "1 providers");
    expect_action(&world, CALLER, "models", "provider-stub:");
    expect_action(&world, CALLER, "handle", "failure 503");
    expect_action(&world, STUB, "login", "stub-1@example.com");
    expect_action(&world, CALLER, "models", "provider-stub: stub-model stub-pro stub-fast");
    expect_action(&world, CALLER, "handle", "response: " SERVED_TEXT);
    expect_action(&world, CALLER, "handle-stream", "stream of 6 events: " SERVED_TEXT);
    expect_action(&world, STUB, "accounts", "stub-1@example.com");
    finish_world(&world);
}

static void a_cancel_from_another_thread_ends_the_latency_wait(void) {
    host_world world;
    install_world(&world, "cancel", "{\"latency_ms\": 30000}");
    expect_action(&world, STUB, "login", "stub-1@example.com");
    expect_action(&world, CALLER, "cancel", "thrown: " CANCELLED_TEXT);
    finish_world(&world);
}

/** The first account limited: its request answers the limit with its reset, and the next falls to the second. */
static void a_limited_account_answers_429_and_the_next_request_falls_to_the_next(void) {
    host_world world;
    char settings[SETTINGS_BYTES];
    snprintf(settings, sizeof settings,
             "{\"rate_limit_account\": \"stub-1@example.com\", \"rate_limit_until\": %.0f}",
             milliseconds_now() + LIMIT_MILLISECONDS);
    install_world(&world, "limited", settings);
    expect_action(&world, STUB, "login", "stub-1@example.com");
    expect_action(&world, STUB, "login", "stub-2@example.com");
    expect_action_printing(&world, CALLER, "handle", "failure 429 retry after", "FOREBAY_REPLY_RATE_LIMITED");
    expect_action(&world, CALLER, "handle", "response: " SERVED_TEXT);
    finish_world(&world);
}

int main(void) {
    user_path_guard guard;
    guard_user_path(&guard);
    the_stub_serves_through_the_host_after_its_login_action();
    a_cancel_from_another_thread_ends_the_latency_wait();
    a_limited_account_answers_429_and_the_next_request_falls_to_the_next();
    expect_user_path_unchanged(&guard);
    return check_summary("stub_proof_test");
}
