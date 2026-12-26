#include "plugin_actions.h"

#include <string.h>

#include "cJSON.h"
#include "spisor/allocation.h"
#include "spisor/json_value.h"
#include "stub_catalog.h"

#define ACCOUNT_INPUT "account"
#define CODE_INPUT "code"
#define SIGN_IN_CODE "stub-code"
/** Nothing answers at it: the domain is reserved for examples. */
#define SIGN_IN_ADDRESS "https://example.com/connector-stub/sign-in"
#define SIGN_IN_WORDS                                                                                              \
    "A real provider shows a code on the page below once you signed in there. This one is a demo: its code is "     \
    SIGN_IN_CODE "."
#define UNEXPLAINED_REASON "the accounts service declined without a reason"

/** What an answer's release frees: the tree its result is, or the reason it failed with. */
typedef struct answered {
    spisor_value_tree tree;
    char *reason;
} answered;

static void release_answered(void *data, weivel_c_operation_answer *answer) {
    answered *held = data;
    spisor_value_release(&held->tree);
    spisor_memory_release(held->reason);
    spisor_memory_release(held);
    answer->reason = NULL;
    memset(&answer->result, 0, sizeof answer->result);
}

static weivel_c_status answer_out_of_memory(weivel_c_operation_answer *answer) {
    answer->reason = "out of memory";
    return WEIVEL_C_STATUS_OUT_OF_MEMORY;
}

/** The tree `held` built as the result, or why there is none as the reason, both freed by the release. */
static weivel_c_status answer_from(answered *held, spisor_status status, const spisor_refusal *refusal,
                                   weivel_c_operation_answer *answer) {
    answer->release = release_answered;
    answer->release_data = held;
    if (status == SPISOR_OK) {
        memcpy(&answer->result, &held->tree.root, sizeof answer->result);
        return WEIVEL_C_STATUS_OK;
    }
    if (status != SPISOR_OUT_OF_MEMORY) {
        held->reason = spisor_memory_duplicate_text(refusal->detail != NULL ? refusal->detail : UNEXPLAINED_REASON);
    }
    if (held->reason == NULL) {
        return answer_out_of_memory(answer);
    }
    answer->reason = held->reason;
    return WEIVEL_C_STATUS_FAILED;
}

typedef spisor_status (*accounts_step)(const plugin_actions *actions, const weivel_standard_value *arguments,
                                       spisor_value_tree *tree, spisor_refusal *refusal);

static weivel_c_status answer_of(const plugin_actions *actions, accounts_step step,
                                 const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    answered *held = spisor_memory_allocate_zeroed(1, sizeof *held);
    if (held == NULL) {
        return answer_out_of_memory(answer);
    }
    held->tree.size = (uint32_t)sizeof held->tree;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = step(actions, arguments, &held->tree, &refusal);
    weivel_c_status answered_status = answer_from(held, status, &refusal, answer);
    spisor_refusal_release(&refusal);
    return answered_status;
}

static weivel_c_status answered_by(const plugin_actions *actions, accounts_step step,
                                   const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    if (!stub_calls_enter(actions->connector->calls)) {
        answer->reason = STUB_ENDED_MESSAGE;
        return WEIVEL_C_STATUS_FAILED;
    }
    weivel_c_status status = answer_of(actions, step, arguments, answer);
    stub_calls_leave(actions->connector->calls);
    return status;
}

/** The text argument `name`, NULL for one left out or empty. */
static const char *text_argument(const weivel_standard_value *arguments, const char *name) {
    int is_record = arguments != NULL && arguments->kind == WEIVEL_STANDARD_VALUE_RECORD;
    for (size_t index = 0; is_record && index < arguments->count; index++) {
        const weivel_standard_entry *entry = &arguments->entries[index];
        if (strcmp(entry->key, name) == 0 && entry->value.kind == WEIVEL_STANDARD_VALUE_TEXT &&
            entry->value.text[0] != '\0') {
            return entry->value.text;
        }
    }
    return NULL;
}

static spisor_status logged_in(const plugin_actions *actions, const weivel_standard_value *arguments,
                               spisor_value_tree *tree, spisor_refusal *refusal) {
    (void)arguments;
    return stub_accounts_login(actions->accounts, actions->now(), tree, refusal);
}

/** `json`, which is freed, as the result; NULL is memory that ran out. */
static spisor_status told(cJSON *json, spisor_status status, spisor_value_tree *tree) {
    if (json == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    status = status == SPISOR_OK ? spisor_value_of_json(json, tree) : status;
    cJSON_Delete(json);
    return status;
}

static spisor_status asked_for_the_code(spisor_value_tree *tree) {
    cJSON *answer = cJSON_CreateObject();
    cJSON *ask = answer == NULL ? NULL : cJSON_AddObjectToObject(answer, "ask");
    int built = ask != NULL && cJSON_AddStringToObject(ask, "input", CODE_INPUT) != NULL &&
                cJSON_AddStringToObject(ask, "say", SIGN_IN_WORDS) != NULL &&
                cJSON_AddStringToObject(ask, "url", SIGN_IN_ADDRESS) != NULL;
    return told(answer, built ? SPISOR_OK : SPISOR_OUT_OF_MEMORY, tree);
}

static spisor_status signed_in(const plugin_actions *actions, const weivel_standard_value *arguments,
                               spisor_value_tree *tree, spisor_refusal *refusal) {
    const char *code = text_argument(arguments, CODE_INPUT);
    if (code == NULL) {
        return asked_for_the_code(tree);
    }
    if (strcmp(code, SIGN_IN_CODE) != 0) {
        return spisor_refuse(refusal, "this is not the code of the sign-in: it is " SIGN_IN_CODE, NULL);
    }
    return stub_accounts_login(actions->accounts, actions->now(), tree, refusal);
}

static int add_model(cJSON *models, const forebay_catalog_model *offered) {
    cJSON *model = cJSON_CreateObject();
    if (!cJSON_AddItemToArray(models, model)) {
        cJSON_Delete(model);
        return 0;
    }
    return cJSON_AddStringToObject(model, "id", offered->id) != NULL &&
           cJSON_AddStringToObject(model, "name", offered->name) != NULL &&
           (!offered->has_context || cJSON_AddNumberToObject(model, "context", (double)offered->context) != NULL);
}

/** Adds the connector's name and the models it offers, as `forebay.connector` answers them. */
static spisor_status add_offered(const plugin_actions *actions, cJSON *answer, spisor_refusal *refusal) {
    forebay_connector_models_answer offered = SPISOR_INIT(forebay_connector_models_answer);
    cJSON *models = cJSON_AddArrayToObject(answer, "models");
    spisor_status status =
        models == NULL ? SPISOR_OUT_OF_MEMORY : stub_connector_offer(actions->connector, &offered, refusal);
    if (status == SPISOR_OK && cJSON_AddStringToObject(answer, "provider", offered.provider) == NULL) {
        status = SPISOR_OUT_OF_MEMORY;
    }
    for (size_t index = 0; status == SPISOR_OK && index < offered.model_count; index++) {
        status = add_model(models, &offered.models[index]) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
    }
    stub_catalog_release(&offered);
    return status;
}

static spisor_status listed(const plugin_actions *actions, const weivel_standard_value *arguments,
                            spisor_value_tree *tree, spisor_refusal *refusal) {
    cJSON *answer = cJSON_CreateObject();
    cJSON *items = answer == NULL ? NULL : cJSON_AddArrayToObject(answer, "items");
    (void)arguments;
    spisor_status status = items == NULL ? SPISOR_OUT_OF_MEMORY
                                         : stub_accounts_items(actions->accounts, actions->now(), items, refusal);
    if (status == SPISOR_OK) {
        status = add_offered(actions, answer, refusal);
    }
    return told(answer, status, tree);
}

static spisor_status answered_nothing(spisor_status status, spisor_value_tree *tree) {
    spisor_value nothing = {SPISOR_VALUE_NULL, 0, 0, NULL, 0, NULL, NULL, 0};
    return status == SPISOR_OK ? spisor_value_build(&nothing, tree) : status;
}

static spisor_status needs_an_account(spisor_refusal *refusal) {
    return spisor_refuse(refusal, "the action needs an account's id", "pass --input account=<id>");
}

static spisor_status change_paused(const plugin_actions *actions, const weivel_standard_value *arguments, int paused,
                                   spisor_value_tree *tree, spisor_refusal *refusal) {
    const char *id = text_argument(arguments, ACCOUNT_INPUT);
    return id == NULL ? needs_an_account(refusal)
                      : answered_nothing(stub_accounts_pause(actions->accounts, id, paused, refusal), tree);
}

static spisor_status paused(const plugin_actions *actions, const weivel_standard_value *arguments,
                            spisor_value_tree *tree, spisor_refusal *refusal) {
    return change_paused(actions, arguments, 1, tree, refusal);
}

static spisor_status resumed(const plugin_actions *actions, const weivel_standard_value *arguments,
                             spisor_value_tree *tree, spisor_refusal *refusal) {
    return change_paused(actions, arguments, 0, tree, refusal);
}

static spisor_status removed(const plugin_actions *actions, const weivel_standard_value *arguments,
                             spisor_value_tree *tree, spisor_refusal *refusal) {
    const char *id = text_argument(arguments, ACCOUNT_INPUT);
    return id == NULL ? needs_an_account(refusal)
                      : answered_nothing(stub_accounts_remove(actions->accounts, id, refusal), tree);
}

/** A method by its name, and the step it takes, which is all that tells one from another. */
typedef struct named_step {
    const char *name;
    accounts_step step;
} named_step;

static const named_step STEPS[PLUGIN_ACTION_COUNT] = {
    {"login", logged_in}, {"list", listed},     {"signIn", signed_in},
    {"pause", paused},    {"resume", resumed}, {"remove", removed},
};

static weivel_c_status call_step(void *data, const weivel_standard_value *arguments,
                                 weivel_c_operation_answer *answer) {
    const plugin_action *action = data;
    return answered_by(action->actions, STEPS[action->index].step, arguments, answer);
}

void plugin_actions_describe(plugin_actions *actions, const stub_accounts *accounts, const stub_connector *connector,
                             double (*now)(void)) {
    actions->accounts = accounts;
    actions->connector = connector;
    actions->now = now;
    for (size_t index = 0; index < PLUGIN_ACTION_COUNT; index++) {
        actions->operations[index].size = (uint32_t)sizeof actions->operations[index];
        actions->operations[index].name = STEPS[index].name;
        actions->operations[index].call = call_step;
        actions->called[index].actions = actions;
        actions->called[index].index = index;
        actions->operations[index].data = &actions->called[index];
        actions->listed[index] = &actions->operations[index];
    }
    actions->methods.size = (uint32_t)sizeof actions->methods;
    actions->methods.operations = actions->listed;
    actions->methods.count = PLUGIN_ACTION_COUNT;
}
