#ifndef CONNECTOR_STUB_ACCOUNTS_H
#define CONNECTOR_STUB_ACCOUNTS_H

#include "cJSON.h"
#include "forebay/accounts.h"
#include "spisor/value.h"

/**
 * The accounts service, the store file it keeps the stub's demo accounts in, and the folder holding that file. Every
 * refusal a function here fills is spisor_refuse's, so the caller frees it with spisor_refusal_release.
 */
typedef struct stub_accounts {
    const forebay_accounts_definition *service;
    const char *store;
    const char *folder;
} stub_accounts;

/** What a report says of a request on an account. */
typedef struct stub_report {
    const char *id;
    /** A forebay_accounts_report_outcome. */
    uint32_t outcome;
    double now;
    double random;
    int has_reset_at;
    double reset_at;
} stub_report;

/** Lists the stored accounts into the empty `answer`, released with the service's release whatever is answered. */
spisor_status stub_accounts_list(const stub_accounts *accounts, forebay_accounts_list_answer *answer,
                                 spisor_refusal *refusal);

/** How a listed account stands: its id, the listing's, until when it cools, 0 for not at all, and whether a limit is why. */
typedef struct stub_account_state {
    const char *id;
    int is_enabled;
    double cooling_until;
    int is_rate_limited;
} stub_account_state;

stub_account_state stub_account_state_of(const spisor_value *account, double now);

/** Whether the store holds an enabled account into `*any`; a cooling one counts, since it serves once it cools. */
spisor_status stub_accounts_any_enabled(const stub_accounts *accounts, int *any, spisor_refusal *refusal);

/**
 * Whether an enabled account is cooling at `now` because it was reported rate limited into `*any`: the one of id `id`,
 * or any when `id` is NULL. One cooling after an error is not.
 */
spisor_status stub_accounts_any_rate_limited(const stub_accounts *accounts, const char *id, double now, int *any,
                                             spisor_refusal *refusal);

/**
 * Adds the next demo account, `stub-<n>@example.com` enabled, making the store's folder first, and builds
 * `{"added": <id>}` into the empty `answer`.
 */
spisor_status stub_accounts_login(const stub_accounts *accounts, double now, spisor_value_tree *answer,
                                  spisor_refusal *refusal);

/**
 * Adds an item for each account to `items`, in store order, as an interface reads a plugin's items: `ready`, `paused`, or
 * `limited` with `until` for one reported rate limited and still cooling at `now`, each with the `credential` of a sign-in.
 */
spisor_status stub_accounts_items(const stub_accounts *accounts, double now, cJSON *items, spisor_refusal *refusal);

/** Pauses the account `id`, so no request claims it, or resumes it; REFUSED for one the store does not hold. */
spisor_status stub_accounts_pause(const stub_accounts *accounts, const char *id, int paused, spisor_refusal *refusal);

/** Drops the account `id`; REFUSED for one the store does not hold. */
spisor_status stub_accounts_remove(const stub_accounts *accounts, const char *id, spisor_refusal *refusal);

/**
 * Claims the account `id`, or one by `strategy` for NULL, at `now` into the empty `answer`, released with the service's
 * release.
 */
spisor_status stub_accounts_acquire(const stub_accounts *accounts, const char *id, uint32_t strategy, double now,
                                    forebay_accounts_acquire_answer *answer, spisor_refusal *refusal);

/** Records how a request went; an error cools the account by a short jittered backoff. */
spisor_status stub_accounts_report(const stub_accounts *accounts, const stub_report *report, spisor_refusal *refusal);

#endif
