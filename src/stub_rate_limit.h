#ifndef PROVIDER_STUB_RATE_LIMIT_H
#define PROVIDER_STUB_RATE_LIMIT_H

#include "stub_settings.h"

/** Whether the settings' rate limit is still running at `now`: an account is named and its reset is still ahead. */
int stub_rate_limit_running(const stub_settings *settings, double now);

/** Whether the running rate limit names the account `id`, by its id or as STUB_EVERY_ACCOUNT. */
int stub_rate_limit_limits(const stub_settings *settings, const char *id, double now);

#endif
