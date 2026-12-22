#include "stub_settings.h"

#include <stdio.h>
#include <string.h>

#include "forebay/accounts.h"
#include "spisor/allocation.h"

#define REFUSAL_FORMAT "the %s setting of provider-stub %s%s"

typedef struct strategy_name {
    const char *name;
    uint32_t strategy;
} strategy_name;

static const strategy_name STRATEGIES[] = {
    {"sticky", FOREBAY_ACCOUNTS_STICKY},
    {"round-robin", FOREBAY_ACCOUNTS_ROUND_ROBIN},
    {"hybrid", FOREBAY_ACCOUNTS_HYBRID},
};

/** Sets `*refusal` to "the <key> setting of provider-stub <ending><value>", NULL when memory ran out; answers 0. */
static int refused(char **refusal, const char *key, const char *ending, const char *value) {
    size_t capacity = sizeof REFUSAL_FORMAT + strlen(key) + strlen(ending) + strlen(value);
    *refusal = spisor_memory_allocate(capacity);
    if (*refusal != NULL) {
        snprintf(*refusal, capacity, REFUSAL_FORMAT, key, ending, value);
    }
    return 0;
}

/** 0 with `*refusal` left NULL when memory ran out, as every read below. */
static int read_tree(const stub_setting_source *source, const char *key, spisor_value_tree *tree, char **refusal) {
    spisor_status status = source->read(source->data, key, tree);
    if (status == SPISOR_OK || status == SPISOR_OUT_OF_MEMORY) {
        return status == SPISOR_OK;
    }
    return refused(refusal, key, "cannot be read", "");
}

static int read_text(const stub_setting_source *source, const char *key, char **text, char **refusal) {
    spisor_value_tree tree = SPISOR_INIT(spisor_value_tree);
    if (!read_tree(source, key, &tree, refusal)) {
        return 0;
    }
    int is_text = tree.root.kind == SPISOR_VALUE_TEXT;
    *text = is_text ? spisor_memory_duplicate_text(tree.root.text) : NULL;
    spisor_value_release(&tree);
    if (!is_text) {
        return refused(refusal, key, "must be a text", "");
    }
    return *text != NULL;
}

static int read_number(const stub_setting_source *source, const char *key, double *number, char **refusal) {
    spisor_value_tree tree = SPISOR_INIT(spisor_value_tree);
    if (!read_tree(source, key, &tree, refusal)) {
        return 0;
    }
    int is_number = tree.root.kind == SPISOR_VALUE_NUMBER;
    *number = is_number ? tree.root.number : 0;
    spisor_value_release(&tree);
    if (!is_number) {
        return refused(refusal, key, "must be a number", "");
    }
    return 1;
}

static int read_strategy(const stub_setting_source *source, uint32_t *strategy, char **refusal) {
    static const char KEY[] = "account_selection_strategy";
    char *name = NULL;
    if (!read_text(source, KEY, &name, refusal)) {
        return 0;
    }
    for (size_t index = 0; index < sizeof STRATEGIES / sizeof STRATEGIES[0]; index++) {
        if (strcmp(STRATEGIES[index].name, name) == 0) {
            *strategy = STRATEGIES[index].strategy;
            spisor_memory_release(name);
            return 1;
        }
    }
    refused(refusal, KEY, "must be one of sticky, round-robin, hybrid, not ", name);
    spisor_memory_release(name);
    return 0;
}

/** Anything but a boolean, the default null among it, follows the request's own stream flag. */
static int read_streaming(const stub_setting_source *source, stub_streaming *streaming, char **refusal) {
    spisor_value_tree tree = SPISOR_INIT(spisor_value_tree);
    if (!read_tree(source, "streaming", &tree, refusal)) {
        return 0;
    }
    *streaming = tree.root.kind != SPISOR_VALUE_BOOLEAN ? STUB_STREAMING_AS_REQUESTED
                 : tree.root.boolean                     ? STUB_STREAMING_ALWAYS
                                                         : STUB_STREAMING_NEVER;
    spisor_value_release(&tree);
    return 1;
}

/** An empty `rate_limit_account` limits nobody. */
static int read_rate_limit(const stub_setting_source *source, stub_settings *settings, char **refusal) {
    if (!read_text(source, "rate_limit_account", &settings->rate_limit_account, refusal) ||
        !read_number(source, "rate_limit_until", &settings->rate_limit_until, refusal)) {
        return 0;
    }
    if (settings->rate_limit_account[0] == '\0') {
        spisor_memory_release(settings->rate_limit_account);
        settings->rate_limit_account = NULL;
    }
    return 1;
}

int stub_settings_read(const stub_setting_source *source, stub_settings *settings, char **refusal) {
    memset(settings, 0, sizeof *settings);
    *refusal = NULL;
    int read = read_strategy(source, &settings->strategy, refusal) &&
               read_text(source, "response_text", &settings->response_text, refusal) &&
               read_number(source, "model_count", &settings->model_count, refusal) &&
               read_number(source, "latency_ms", &settings->latency_milliseconds, refusal) &&
               read_number(source, "fail_rate", &settings->fail_rate, refusal) &&
               read_streaming(source, &settings->streaming, refusal) && read_rate_limit(source, settings, refusal);
    if (!read) {
        stub_settings_release(settings);
    }
    return read;
}

void stub_settings_release(stub_settings *settings) {
    spisor_memory_release(settings->response_text);
    spisor_memory_release(settings->rate_limit_account);
    memset(settings, 0, sizeof *settings);
}
