/**
 * @file
 * The plugin's entry on weivel/c's layer. Activation finds forebay-library's `accounts`, the host's config and the
 * plugin's folder, provides `forebay.provider` over the store `<plugin folder>/accounts.json`, and registers the
 * methods `provider-stub:accounts`; deactivation frees what the activation made.
 */

#include <string.h>

#include <weivel/c/context.h>
#include <weivel/c/host/entry.h>

#include "plugin_actions.h"
#include "plugin_config.h"
#include "spisor/allocation.h"
#include "spisor/mutex.h"
#include "spisor/path.h"
#include "stub_clock.h"
#include "stub_provider.h"

#if defined(_WIN32)
#define PROVIDER_STUB_EXPORT __declspec(dllexport)
#define ON_WINDOWS 1
#else
#define PROVIDER_STUB_EXPORT __attribute__((visibility("default")))
#define ON_WINDOWS 0
#endif

#define PROVIDER_CAPABILITY "forebay.provider"
#define ACCOUNTS_SERVICE "accounts"
#define ACTIONS_SERVICE "provider-stub:accounts"
#define STORE_FILE "accounts.json"
#define MOST_ACTIVATIONS 8

/** One activation: its context, the folder and store it keeps accounts in, the provider and the actions. */
typedef struct activation {
    weivel_c_context *context;
    char *folder;
    char *store;
    stub_provider *provider;
    plugin_actions actions;
} activation;

/** Every activation, its slots claimed and released under `activations_lock`, since scopes start on any thread. */
static activation activations[MOST_ACTIVATIONS];
static spisor_mutex activations_lock = SPISOR_MUTEX_INIT;

static activation *slot_of(const weivel_c_context *context) {
    for (size_t index = 0; index < MOST_ACTIVATIONS; index++) {
        if (activations[index].context == context) {
            return &activations[index];
        }
    }
    return NULL;
}

static void *service(weivel_c_context *context, const char *id) {
    void *found = NULL;
    return weivel_c_context_get_service(context, id, &found, NULL) == WEIVEL_C_STATUS_OK ? found : NULL;
}

static void log_line(void *data, stub_log_level level, const char *line) {
    weivel_c_context_log(data, level == STUB_LOG_WARNING ? WEIVEL_LOG_WARNING : WEIVEL_LOG_INFO, line);
}

/** The plugin's folder and the store file in it; 0 with `*why` set when the host names no folder. */
static int find_store(activation *self, const char **why) {
    const weivel_standard_paths *paths = service(self->context, WEIVEL_STANDARD_SERVICE_PATHS);
    const char *folder = NULL;
    if (paths == NULL || paths->plugin(paths->context, &folder) != WEIVEL_STATUS_OK || folder == NULL) {
        *why = "the host names no folder for the plugin";
        return 0;
    }
    const char *segments[] = {folder, STORE_FILE};
    self->folder = spisor_memory_duplicate_text(folder);
    self->store = spisor_path_join(ON_WINDOWS, segments, 2);
    if (self->folder == NULL || self->store == NULL) {
        *why = "out of memory";
        return 0;
    }
    return 1;
}

/** The provider over the accounts service and the config; 0 with `*why` set when the host offers either not. */
static int open_provider(activation *self, const char **why) {
    stub_hooks hooks;
    memset(&hooks, 0, sizeof hooks);
    hooks.accounts.service = service(self->context, ACCOUNTS_SERVICE);
    const weivel_standard_config *config = service(self->context, WEIVEL_STANDARD_SERVICE_CONFIG);
    if (hooks.accounts.service == NULL) {
        *why = "the host offers the plugin no accounts service: forebay-library must be installed";
        return 0;
    }
    if (config == NULL || !plugin_config_readable(config)) {
        *why = "the host offers the plugin no config that can read a setting whole";
        return 0;
    }
    hooks.accounts.store = self->store;
    hooks.accounts.folder = self->folder;
    hooks.settings.data = (void *)config;
    hooks.settings.read = plugin_config_read;
    hooks.now = stub_clock_now;
    hooks.random = stub_random_fraction;
    hooks.log = log_line;
    hooks.log_data = self->context;
    self->provider = stub_provider_open(&hooks);
    if (self->provider == NULL) {
        *why = "out of memory";
    }
    return self->provider != NULL;
}

static int offer(activation *self, const char **why) {
    if (weivel_c_context_provide_capability(self->context, PROVIDER_CAPABILITY, &self->provider->definition, NULL,
                                            NULL) != WEIVEL_C_STATUS_OK) {
        *why = "forebay.provider could not be provided";
        return 0;
    }
    plugin_actions_describe(&self->actions, &self->provider->hooks.accounts, stub_clock_now);
    if (weivel_c_context_register_methods(self->context, ACTIONS_SERVICE, &self->actions.methods, NULL, NULL,
                                          NULL) != WEIVEL_C_STATUS_OK) {
        *why = "the accounts actions could not be registered";
        return 0;
    }
    return 1;
}

static void forget(activation *self) {
    stub_provider_close(self->provider);
    spisor_memory_release(self->store);
    spisor_memory_release(self->folder);
    memset(self, 0, sizeof *self);
}

static uint32_t activate(void *data, weivel_c_context *context, weivel_c_completion *completion, const char **reason) {
    (void)data;
    (void)completion;
    uint32_t answer = WEIVEL_C_ENTRY_DONE;
    spisor_mutex_lock(&activations_lock);
    activation *self = slot_of(NULL);
    if (self == NULL) {
        *reason = "the plugin is activated in too many scopes at once";
        answer = WEIVEL_C_ENTRY_FAILED;
    } else {
        self->context = context;
        if (!find_store(self, reason) || !open_provider(self, reason) || !offer(self, reason)) {
            forget(self);
            answer = WEIVEL_C_ENTRY_FAILED;
        }
    }
    spisor_mutex_unlock(&activations_lock);
    return answer;
}

static uint32_t deactivate(void *data, weivel_c_context *context, weivel_c_completion *completion,
                           const char **reason) {
    (void)data;
    (void)completion;
    (void)reason;
    spisor_mutex_lock(&activations_lock);
    activation *self = slot_of(context);
    if (self != NULL) {
        forget(self);
    }
    spisor_mutex_unlock(&activations_lock);
    return WEIVEL_C_ENTRY_DONE;
}

PROVIDER_STUB_EXPORT weivel_c_status weivel_c_plugin_entry(weivel_c_entry *entry) {
    entry->activate = activate;
    entry->deactivate = deactivate;
    entry->data = NULL;
    return WEIVEL_C_STATUS_OK;
}
