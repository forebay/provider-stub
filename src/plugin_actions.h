#ifndef PROVIDER_STUB_PLUGIN_ACTIONS_H
#define PROVIDER_STUB_PLUGIN_ACTIONS_H

#include <weivel/c/context/operations.h>

#include "stub_accounts.h"
#include "stub_provider.h"

#define PLUGIN_ACTION_COUNT 6

/**
 * The service `provider-stub:accounts`, whose methods the manifest's `login` and `accounts` actions call: `login` adds
 * the next demo account and answers `{"added": <id>}`; `signIn` does so for the text `code`, and without one answers what
 * asks for it, as a real sign-in does; `list` answers every account as an interface's item and the models offered; and
 * `pause`, `resume` and `remove` take the id of one as the text `account` and answer nothing.
 */
typedef struct plugin_actions plugin_actions;

/** One method: the actions it belongs to and its place among them. */
typedef struct plugin_action {
    const plugin_actions *actions;
    size_t index;
} plugin_action;

struct plugin_actions {
    weivel_c_operation operations[PLUGIN_ACTION_COUNT];
    const weivel_c_operation *listed[PLUGIN_ACTION_COUNT];
    weivel_c_methods methods;
    plugin_action called[PLUGIN_ACTION_COUNT];
    const stub_accounts *accounts;
    const stub_provider *provider;
    double (*now)(void);
};

/**
 * Fills `actions` over `accounts` and the provider that serves from them, ready to register as methods. Each method
 * enters the provider's `calls`, so `accounts` must live until that table is closed, and the provider for as long as
 * anybody holds the methods.
 */
void plugin_actions_describe(plugin_actions *actions, const stub_accounts *accounts, const stub_provider *provider,
                             double (*now)(void));

#endif
