#ifndef CONNECTOR_STUB_RATE_LIMIT_H
#define CONNECTOR_STUB_RATE_LIMIT_H

#include "stub_accounts.h"
#include "stub_settings.h"

/** Whether the running rate limit names the account `id`, by its id or as STUB_EVERY_ACCOUNT. */
int stub_rate_limit_limits(const stub_settings *settings, const char *id, double now);

/**
 * Whether the running rate limit holds an account it names into `*holds`: an enabled one, limited already and still
 * cooling. A name no account has holds nobody, and neither does a limit whose accounts cool for another reason.
 */
spisor_status stub_rate_limit_holds(const stub_settings *settings, const stub_accounts *accounts, double now,
                                    int *holds, spisor_refusal *refusal);

#endif
