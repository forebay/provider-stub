#include "stub_rate_limit.h"

#include <string.h>

/** An account is named and the reset is still ahead. */
static int is_running(const stub_settings *settings, double now) {
    return settings->rate_limit_account != NULL && now < settings->rate_limit_until;
}

static int names_every_account(const stub_settings *settings) {
    return strcmp(settings->rate_limit_account, STUB_EVERY_ACCOUNT) == 0;
}

int stub_rate_limit_limits(const stub_settings *settings, const char *id, double now) {
    return is_running(settings, now) &&
           (names_every_account(settings) || strcmp(settings->rate_limit_account, id) == 0);
}

spisor_status stub_rate_limit_holds(const stub_settings *settings, const stub_accounts *accounts, double now,
                                    int *holds, spisor_refusal *refusal) {
    *holds = 0;
    if (!is_running(settings, now)) {
        return SPISOR_OK;
    }
    const char *id = names_every_account(settings) ? NULL : settings->rate_limit_account;
    return stub_accounts_any_rate_limited(accounts, id, now, holds, refusal);
}
