/**
 * @file
 * Every call of the plugin with each of its allocations failed, that one alone and it with every later one. Each run
 * answers OUT_OF_MEMORY with the answer left empty, or what the same call answers with memory to spare; never another
 * reason, and never a block left behind.
 */

#include "plugin_host.h"

#include "allocation.h"
#include "allocation_failure.h"
#include "plugin_unload.h"

#define MOST_ATTEMPTS 5000
#define TEXT_BYTES 512
#define LIMITED "{\"rate_limit_account\": \"*\", \"rate_limit_until\": 4102444800000}"

/** What the call that fails finds: no account, one as it is, or one of a plugin deactivated already. */
typedef enum pool {
    EMPTY,
    AVAILABLE,
    LIMITED_BY_A_CALL,
    COOLING_ON_AN_ERROR,
    DEACTIVATED
} pool;

/** What a call came to: its status in the call's own terms, and a line telling one answer from another. */
typedef struct outcome {
    int out_of_memory;
    char text[TEXT_BYTES];
} outcome;

typedef struct failing_call {
    const char *name;
    const char *settings;
    pool pool;
    outcome (*call)(void);
} failing_call;

static outcome told(int out_of_memory, const char *text) {
    outcome told;
    memset(&told, 0, sizeof told);
    told.out_of_memory = out_of_memory;
    snprintf(told.text, sizeof told.text, "%s", text == NULL ? "(nothing)" : text);
    return told;
}

static const char *text_of_handle(const forebay_connector_handle_answer *answer) {
    switch (answer->kind) {
    case FOREBAY_CONNECTOR_HANDLE_RESPONSE:
        return answer->response->content[0].text;
    case FOREBAY_CONNECTOR_HANDLE_FAILURE:
        return strstr(answer->failure->body, "message");
    case FOREBAY_CONNECTOR_HANDLE_STREAM:
        return "a stream";
    default:
        return answer->message;
    }
}

static outcome handle(uint32_t stream) {
    forebay_ir_request request;
    memset(&request, 0, sizeof request);
    request.size = (uint32_t)sizeof request;
    request.model = "stub-model";
    request.stream = stream;
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    argument.request = &request;
    forebay_connector_handle_answer answer;
    start_empty(&answer, sizeof answer);
    const forebay_connector_definition *connector = host.provided;
    spisor_status status = connector->handle(connector->context, &argument, &answer, NULL);
    CHECK(empty_unless_answered(status, &answer, sizeof answer) == status);
    outcome came = told(status == SPISOR_OUT_OF_MEMORY, status == SPISOR_OK ? text_of_handle(&answer) : "not OK");
    connector->release_stream(connector->context, answer.stream);
    connector->release_handle_answer(connector->context, &answer);
    return came;
}

static outcome whole_reply(void) {
    return handle(0);
}

static outcome streamed_reply(void) {
    return handle(1);
}

/** Cancels the calls of token 0, which `handle` above makes, over and over until it is told to stop. */
typedef struct canceller {
    const forebay_connector_definition *connector;
    spisor_mutex lock;
    int stopped;
} canceller;

static int is_stopped(canceller *self) {
    spisor_mutex_lock(&self->lock);
    int stopped = self->stopped;
    spisor_mutex_unlock(&self->lock);
    return stopped;
}

static void cancel_until_stopped(void *data) {
    canceller *self = data;
    forebay_connector_cancel_argument cancel = SPISOR_INIT(forebay_connector_cancel_argument);
    while (!is_stopped(self)) {
        self->connector->cancel(self->connector->context, &cancel, NULL);
        stub_clock_pause(1);
    }
}

static outcome cancelled_reply(void) {
    canceller self = {host.provided, SPISOR_MUTEX_INIT, 0};
    test_thread thread;
    CHECK(start_test_thread(&thread, cancel_until_stopped, &self));
    outcome came = handle(0);
    spisor_mutex_lock(&self.lock);
    self.stopped = 1;
    spisor_mutex_unlock(&self.lock);
    join_test_thread(&thread);
    return came;
}

static outcome models(void) {
    const forebay_connector_definition *connector = host.provided;
    forebay_connector_models_answer answer;
    start_empty(&answer, sizeof answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = connector->models(connector->context, &answer, &refusal);
    CHECK(empty_unless_answered(status, &answer, sizeof answer) == status);
    char text[TEXT_BYTES];
    snprintf(text, sizeof text, "%zu models %s", answer.model_count,
             refusal.detail == NULL ? "" : refusal.detail);
    connector->release_models_answer(connector->context, &answer);
    connector->release_refusal(connector->context, &refusal);
    return told(status == SPISOR_OUT_OF_MEMORY, text);
}

static outcome method(const char *name) {
    weivel_c_operation_answer answer;
    weivel_c_status status = host_call(host.methods, name, &answer);
    int out_of_memory = status == WEIVEL_C_STATUS_OUT_OF_MEMORY;
    CHECK(!out_of_memory || (answer.reason != NULL && strcmp(answer.reason, "out of memory") == 0));
    outcome came = told(out_of_memory, status == WEIVEL_C_STATUS_OK ? "answered" : answer.reason);
    host_release_method(&answer);
    return came;
}

static outcome login(void) {
    return method("login");
}

static outcome list(void) {
    return method("list");
}

static outcome sign_in(void) {
    return method("signIn");
}

static outcome activation(void) {
    const char *why = NULL;
    uint32_t answer = host_activate(1, &why);
    host_deactivate(1);
    outcome came = told(why != NULL && strcmp(why, "out of memory") == 0, why);
    CHECK((answer == WEIVEL_C_ENTRY_DONE) == (why == NULL));
    plugin_free_ended_activations();
    return came;
}

#define ONE_ACCOUNT "{\"accounts\": [{\"id\": \"stub-1@example.com\"}]}"
#define ONE_ACCOUNT_COOLING_ON_AN_ERROR                                                              \
    "{\"accounts\": [{\"id\": \"stub-1@example.com\", \"coolingDownUntil\": 4102444800000, "        \
    "\"cooldownReason\": \"transient error\"}]}"

/** Written straight into the store: a login for each of some thousand runs would take most of the test's time. */
static void store_accounts(const char *accounts) {
    char path[TEXT_BYTES + 32];
    snprintf(path, sizeof path, "%s/accounts.json", host.folder);
    FILE *file = fopen(path, "wb");
    fputs(accounts, file);
    fclose(file);
}

static void open_for(const failing_call *failing) {
    const char *why = NULL;
    host_open(failing->settings);
    CHECK(host_activate(0, &why) == WEIVEL_C_ENTRY_DONE);
    if (failing->pool != EMPTY) {
        store_accounts(failing->pool == COOLING_ON_AN_ERROR ? ONE_ACCOUNT_COOLING_ON_AN_ERROR : ONE_ACCOUNT);
    }
    if (failing->pool == LIMITED_BY_A_CALL) {
        CHECK(!whole_reply().out_of_memory);
    } else if (failing->pool == DEACTIVATED) {
        host_deactivate(0);
    }
}

/** Whether what is logged of a report that failed names memory and nothing else. */
static int log_names_memory(void) {
    return strstr(host.log, "could not report") == NULL || strstr(host.log, "went: out of memory") != NULL;
}

/** Runs the call with allocation `attempt` failed; 0 once it made fewer, `expected` then set to what it came to. */
static int failed_at(const failing_call *failing, allocation_failure_mode mode, uint64_t attempt, outcome *expected) {
    open_for(failing);
    host.log[0] = '\0';
    int64_t held = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    outcome came = failing->call();
    int failed = spisor_memory_failed();
    fail_allocation(mode, 0);
    if (spisor_memory_live_blocks() != held) {
        check_fail(failing->name, "allocation %d%s left %d block(s) behind", (int)attempt,
                   allocation_failure_mode_name(mode), (int)(spisor_memory_live_blocks() - held));
    }
    CHECK(log_names_memory());
    if (attempt == 0) {
        *expected = came;
    } else if (failed && !came.out_of_memory && strcmp(came.text, expected->text) != 0) {
        check_fail(failing->name, "allocation %d%s answered \"%s\", not out of memory or \"%s\"", (int)attempt,
                   allocation_failure_mode_name(mode), came.text, expected->text);
    }
    host_deactivate(0);
    plugin_free_ended_activations();
    host_close();
    return failed;
}

static void fails_at_each_allocation(const failing_call *failing) {
    for (int mode = 0; mode < ALLOCATION_FAILURE_MODES; mode++) {
        outcome expected;
        uint64_t attempt = 1;
        failed_at(failing, (allocation_failure_mode)mode, 0, &expected);
        CHECK(!expected.out_of_memory);
        while (attempt < MOST_ATTEMPTS && failed_at(failing, (allocation_failure_mode)mode, attempt, &expected)) {
            attempt++;
        }
        CHECK(attempt > 1 && attempt < MOST_ATTEMPTS);
        printf("%s%s: %d allocations failed\n", failing->name,
               allocation_failure_mode_name((allocation_failure_mode)mode), (int)attempt - 1);
    }
}

static const failing_call FAILING_CALLS[] = {
    {"activation", "{}", EMPTY, activation},
    {"models", "{\"model_count\": 5}", AVAILABLE, models},
    {"models, a setting refused", "{\"model_count\": \"many\"}", AVAILABLE, models},
    {"no account", "{}", EMPTY, whole_reply},
    {"a whole reply", "{}", AVAILABLE, whole_reply},
    {"a streamed reply", "{}", AVAILABLE, streamed_reply},
    {"the 529", "{\"fail_rate\": 1}", AVAILABLE, whole_reply},
    {"every account cooling", "{}", COOLING_ON_AN_ERROR, whole_reply},
    {"the rate limit", LIMITED, AVAILABLE, whole_reply},
    {"every account limited", LIMITED, LIMITED_BY_A_CALL, whole_reply},
    {"a setting refused", "{\"response_text\": 5}", AVAILABLE, whole_reply},
    {"a strategy refused", "{\"account_selection_strategy\": \"fastest\"}", AVAILABLE, whole_reply},
    {"a cancelled call", "{\"latency_ms\": 30000}", AVAILABLE, cancelled_reply},
    {"a call after the deactivation", "{}", DEACTIVATED, whole_reply},
    {"models after the deactivation", "{}", DEACTIVATED, models},
    {"login", "{}", AVAILABLE, login},
    {"list", "{}", AVAILABLE, list},
    {"asking for the code", "{}", AVAILABLE, sign_in},
};

int main(void) {
    spisor_json_use_library_allocator();
    for (size_t index = 0; index < sizeof FAILING_CALLS / sizeof FAILING_CALLS[0]; index++) {
        fails_at_each_allocation(&FAILING_CALLS[index]);
    }
    return check_summary("out_of_memory_test");
}
