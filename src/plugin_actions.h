#ifndef PROVIDER_STUB_PLUGIN_ACTIONS_H
#define PROVIDER_STUB_PLUGIN_ACTIONS_H

#include <weivel/c/context/operations.h>

#include "stub_accounts.h"
#include "stub_calls.h"

#define PLUGIN_ACTION_COUNT 2

/**
 * The service `provider-stub:accounts`, whose methods the manifest's `login` and `accounts` actions call: `login` adds
 * the next demo account and answers `{"added": <id>}`; `list` answers every account and whether it is enabled.
 */
typedef struct plugin_actions {
    weivel_c_operation operations[PLUGIN_ACTION_COUNT];
    const weivel_c_operation *listed[PLUGIN_ACTION_COUNT];
    weivel_c_methods methods;
    const stub_accounts *accounts;
    stub_calls *calls;
    double (*now)(void);
} plugin_actions;

/**
 * Fills `actions` over `accounts`, ready to register as methods. Each method enters `calls`, the provider's own, so
 * `accounts` must live until that table is closed and the table for as long as anybody holds the methods.
 */
void plugin_actions_describe(plugin_actions *actions, const stub_accounts *accounts, stub_calls *calls,
                             double (*now)(void));

#endif
