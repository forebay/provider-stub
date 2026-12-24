#ifndef PROVIDER_STUB_PROVIDER_H
#define PROVIDER_STUB_PROVIDER_H

#include "forebay/connector.h"
#include "stub_accounts.h"
#include "stub_calls.h"
#include "stub_settings.h"

typedef enum stub_log_level {
    STUB_LOG_INFO = 1,
    STUB_LOG_WARNING = 2
} stub_log_level;

/** What serving a request reaches outside itself for; the clock and the dice are hooks so a test decides them. */
typedef struct stub_hooks {
    stub_accounts accounts;
    stub_setting_source settings;
    double (*now)(void);
    /** A fraction in [0, 1). */
    double (*random)(void);
    void (*log)(void *data, stub_log_level level, const char *line);
    /** NULL once the provider was closed: the host frees its log with the plugin's scope, and the provider stays. */
    void *log_data;
} stub_hooks;

/**
 * The stub's `forebay.connector` implementation: `definition` first, so the very pointer provided is the provider's,
 * and its context the provider itself. A host releases answers and streams through the definition after the plugin's
 * deactivation, so the provider is closed first and freed only when nobody can hold its definition any more.
 */
typedef struct stub_provider {
    forebay_connector_definition definition;
    stub_hooks hooks;
    stub_calls *calls;
} stub_provider;

/** A provider over `hooks`, whose texts must live until it is closed; NULL out of memory. */
stub_provider *stub_provider_open(const stub_hooks *hooks);

/**
 * Cancels every call running in the provider and returns once each has left, after which nothing reaches the hooks
 * again: a later `handle` answers THROWN, `models` REFUSED and `cancel` OK, while `next` and the releases go on
 * working for what was answered before.
 */
void stub_provider_close(stub_provider *provider);

/**
 * Fills the empty `answer`, released with stub_catalog_release, with what the provider offers now, for a caller that
 * entered its `calls` already: `models` would turn that one away once the provider is being closed.
 */
spisor_status stub_provider_offer(const stub_provider *provider, forebay_connector_models_answer *answer,
                                  spisor_refusal *refusal);

/** Frees a closed provider whose definition nobody holds. NULL does nothing. */
void stub_provider_free(stub_provider *provider);

#endif
