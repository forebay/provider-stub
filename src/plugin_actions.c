#include "plugin_actions.h"

#include <string.h>

#include "spisor/allocation.h"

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

typedef spisor_status (*accounts_step)(const plugin_actions *actions, spisor_value_tree *tree,
                                       spisor_refusal *refusal);

static weivel_c_status answer_of(const plugin_actions *actions, accounts_step step,
                                 weivel_c_operation_answer *answer) {
    answered *held = spisor_memory_allocate_zeroed(1, sizeof *held);
    if (held == NULL) {
        return answer_out_of_memory(answer);
    }
    held->tree.size = (uint32_t)sizeof held->tree;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = step(actions, &held->tree, &refusal);
    weivel_c_status answered_status = answer_from(held, status, &refusal, answer);
    spisor_refusal_release(&refusal);
    return answered_status;
}

static weivel_c_status answered_by(const plugin_actions *actions, accounts_step step,
                                   weivel_c_operation_answer *answer) {
    if (!stub_calls_enter(actions->calls)) {
        answer->reason = STUB_ENDED_MESSAGE;
        return WEIVEL_C_STATUS_FAILED;
    }
    weivel_c_status status = answer_of(actions, step, answer);
    stub_calls_leave(actions->calls);
    return status;
}

static spisor_status logged_in(const plugin_actions *actions, spisor_value_tree *tree, spisor_refusal *refusal) {
    return stub_accounts_login(actions->accounts, actions->now(), tree, refusal);
}

static spisor_status listed(const plugin_actions *actions, spisor_value_tree *tree, spisor_refusal *refusal) {
    return stub_accounts_list(actions->accounts, tree, refusal);
}

static weivel_c_status login(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    (void)arguments;
    return answered_by(data, logged_in, answer);
}

static weivel_c_status list(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    (void)arguments;
    return answered_by(data, listed, answer);
}

void plugin_actions_describe(plugin_actions *actions, const stub_accounts *accounts, stub_calls *calls,
                             double (*now)(void)) {
    static const char *const NAMES[PLUGIN_ACTION_COUNT] = {"login", "list"};
    static const weivel_c_operation_function CALLS[PLUGIN_ACTION_COUNT] = {login, list};
    actions->accounts = accounts;
    actions->calls = calls;
    actions->now = now;
    for (size_t index = 0; index < PLUGIN_ACTION_COUNT; index++) {
        actions->operations[index].size = (uint32_t)sizeof actions->operations[index];
        actions->operations[index].name = NAMES[index];
        actions->operations[index].call = CALLS[index];
        actions->operations[index].data = actions;
        actions->listed[index] = &actions->operations[index];
    }
    actions->methods.size = (uint32_t)sizeof actions->methods;
    actions->methods.operations = actions->listed;
    actions->methods.count = PLUGIN_ACTION_COUNT;
}
