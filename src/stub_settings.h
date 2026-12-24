#ifndef CONNECTOR_STUB_SETTINGS_H
#define CONNECTOR_STUB_SETTINGS_H

#include <stdint.h>

#include "spisor/value.h"

/** The `rate_limit_account` that limits every account the stub claims, each in turn. */
#define STUB_EVERY_ACCOUNT "*"

/** Where the settings are read from: the host's config in the plugin, a JSON record in a test. */
typedef struct stub_setting_source {
    void *data;
    /**
     * Builds the setting `key` into the empty `tree`, which the caller frees with spisor_value_release; a root of kind
     * NONE when the key is neither stored nor defaulted. OK, REFUSED when the settings cannot be read, or
     * OUT_OF_MEMORY.
     */
    spisor_status (*read)(void *data, const char *key, spisor_value_tree *tree);
} stub_setting_source;

/** How `streaming` decides whether a reply streams. */
typedef enum stub_streaming {
    STUB_STREAMING_AS_REQUESTED = 0,
    STUB_STREAMING_ALWAYS = 1,
    STUB_STREAMING_NEVER = 2
} stub_streaming;

/** What the configuration says the stub should do, read afresh for every call. */
typedef struct stub_settings {
    /** A forebay_accounts_strategy. */
    uint32_t strategy;
    char *response_text;
    double model_count;
    double latency_milliseconds;
    /** The wait before each event of a stream. */
    double stream_latency_milliseconds;
    double fail_rate;
    stub_streaming streaming;
    /** The account id a rate limit answers for, STUB_EVERY_ACCOUNT, or NULL for none. */
    char *rate_limit_account;
    /** When the rate limit resets, in milliseconds since the Unix epoch. */
    double rate_limit_until;
} stub_settings;

/**
 * Reads every setting. 1 with `settings` filled, freed with stub_settings_release; 0 with `*refusal` set to an
 * allocated line naming the setting that cannot be read, NULL when memory ran out.
 */
int stub_settings_read(const stub_setting_source *source, stub_settings *settings, char **refusal);

void stub_settings_release(stub_settings *settings);

#endif
