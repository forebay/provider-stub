#include "stub_rate_limit.h"

#include <string.h>

int stub_rate_limit_running(const stub_settings *settings, double now) {
    return settings->rate_limit_account != NULL && now < settings->rate_limit_until;
}

int stub_rate_limit_limits(const stub_settings *settings, const char *id, double now) {
    return stub_rate_limit_running(settings, now) &&
           (strcmp(settings->rate_limit_account, STUB_EVERY_ACCOUNT) == 0 ||
            strcmp(settings->rate_limit_account, id) == 0);
}
