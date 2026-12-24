/**
 * @file
 * The plugin's entry on weivel/c's layer. Activation finds forebay-library's `accounts`, the host's config and the
 * plugin's folder, provides `forebay.provider` over the store `<plugin folder>/accounts.json`, and registers the
 * methods `provider-stub:accounts`; deactivation ends the calls still running, waits for them and frees what they read.
 */

#include <string.h>

#include <weivel/c/context.h>
#include <weivel/c/host/entry.h>

#include "plugin_actions.h"
#include "plugin_config.h"
#include "plugin_unload.h"
#include "spisor/allocation.h"
#include "spisor/mutex.h"
#include "spisor/path.h"
#include "stub_clock.h"
#include "stub_provider.h"
#include "stub_text.h"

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
#define OUT_OF_MEMORY "out of memory"
#define NO_FOLDER "the host names no folder for the plugin"
#define NO_ACCOUNTS "the host offers the plugin no accounts service: forebay-library must be installed"
#define NO_CONFIG "the host offers the plugin no config that can read a setting whole"
#define NO_LOG "the host offers the plugin no log"

/**
 * One activation: its context, NULL once it ended, the folder and store it keeps accounts in, the provider and the
 * actions.
 *
 * @implNote An ended one keeps its provider, closed, and its actions until the library is unloaded, and no later
 * activation takes their place: the host releases what the provider answered through its definition only after the
 * deactivation, and a caller that still holds the definition or the methods is told so instead of reaching the next
 * activation or freed memory. What stays is a few hundred bytes for each activation.
 */
typedef struct activation {
    struct activation *next;
    weivel_c_context *context;
    char *folder;
    char *store;
    stub_provider *provider;
    plugin_actions actions;
} activation;

/** Every activation that provided, ended ones among them, under `activations_lock`: scopes start on any thread. */
static activation *activations;
static spisor_mutex activations_lock = SPISOR_MUTEX_INIT;

/** The service `id`; NULL with `*why` saying `missing`, or that memory ran out. */
static void *service(weivel_c_context *context, const char *id, const char *missing, const char **why) {
    void *found = NULL;
    weivel_c_status status = weivel_c_context_get_service(context, id, &found, NULL);
    if (status != WEIVEL_C_STATUS_OK || found == NULL) {
        *why = status == WEIVEL_C_STATUS_OUT_OF_MEMORY ? OUT_OF_MEMORY : missing;
        return NULL;
    }
    return found;
}

/** @implNote The context's own log ends in the host's standard error, which no file keeps and nobody is shown. */
static void log_line(void *data, stub_log_level level, const char *line) {
    const weivel_standard_log *log = data;
    uint32_t standard_level = level == STUB_LOG_WARNING ? WEIVEL_STANDARD_LOG_WARN : WEIVEL_STANDARD_LOG_INFO;
    char *plain = log == NULL ? NULL : stub_line(line);
    if (plain != NULL) {
        log->write(log->context, standard_level, plain, NULL, NULL);
    }
    spisor_memory_release(plain);
}

/** The plugin's folder and the store file in it; 0 with `*why` set when the host names no folder. */
static int find_store(activation *self, const char **why) {
    const weivel_standard_paths *paths = service(self->context, WEIVEL_STANDARD_SERVICE_PATHS, NO_FOLDER, why);
    if (paths == NULL) {
        return 0;
    }
    const char *folder = NULL;
    weivel_status status = paths->plugin(paths->context, &folder);
    if (status != WEIVEL_STATUS_OK || folder == NULL) {
        *why = status == WEIVEL_STATUS_OUT_OF_MEMORY ? OUT_OF_MEMORY : NO_FOLDER;
        return 0;
    }
    const char *segments[] = {folder, STORE_FILE};
    self->folder = spisor_memory_duplicate_text(folder);
    self->store = spisor_path_join(ON_WINDOWS, segments, 2);
    if (self->folder == NULL || self->store == NULL) {
        *why = OUT_OF_MEMORY;
        return 0;
    }
    return 1;
}

/** The provider over the accounts service, the config and the log; 0 with `*why` set when the host lacks one. */
static int open_provider(activation *self, const char **why) {
    stub_hooks hooks;
    memset(&hooks, 0, sizeof hooks);
    hooks.accounts.service = service(self->context, ACCOUNTS_SERVICE, NO_ACCOUNTS, why);
    if (hooks.accounts.service == NULL) {
        return 0;
    }
    const weivel_standard_config *config = service(self->context, WEIVEL_STANDARD_SERVICE_CONFIG, NO_CONFIG, why);
    if (config == NULL) {
        return 0;
    }
    if (!plugin_config_readable(config)) {
        *why = NO_CONFIG;
        return 0;
    }
    hooks.log_data = service(self->context, WEIVEL_STANDARD_SERVICE_LOG, NO_LOG, why);
    if (hooks.log_data == NULL) {
        return 0;
    }
    hooks.accounts.store = self->store;
    hooks.accounts.folder = self->folder;
    hooks.settings.data = (void *)config;
    hooks.settings.read = plugin_config_read;
    hooks.now = stub_clock_now;
    hooks.random = stub_random_fraction;
    hooks.log = log_line;
    self->provider = stub_provider_open(&hooks);
    if (self->provider == NULL) {
        *why = OUT_OF_MEMORY;
    }
    return self->provider != NULL;
}

/** Whether the host took what the plugin offered; 0 with `*why` saying `declined`, or that memory ran out. */
static int accepted(weivel_c_status status, const char *declined, const char **why) {
    if (status != WEIVEL_C_STATUS_OK) {
        *why = status == WEIVEL_C_STATUS_OUT_OF_MEMORY ? OUT_OF_MEMORY : declined;
    }
    return status == WEIVEL_C_STATUS_OK;
}

static int offer(activation *self, const char **why) {
    weivel_c_status provided = weivel_c_context_provide_capability(self->context, PROVIDER_CAPABILITY,
                                                                   &self->provider->definition, NULL, NULL);
    if (!accepted(provided, "forebay.provider could not be provided", why)) {
        return 0;
    }
    plugin_actions_describe(&self->actions, &self->provider->hooks.accounts, self->provider,
                            stub_clock_now);
    weivel_c_status registered = weivel_c_context_register_methods(self->context, ACTIONS_SERVICE,
                                                                   &self->actions.methods, NULL, NULL, NULL);
    return accepted(registered, "the accounts actions could not be registered", why);
}

static void free_store_paths(activation *self) {
    spisor_memory_release(self->store);
    spisor_memory_release(self->folder);
    self->store = NULL;
    self->folder = NULL;
}

/** Frees an activation nobody outside holds anything of: one that provided nothing, or one past the unload. */
static void discard(activation *self) {
    free_store_paths(self);
    stub_provider_free(self->provider);
    spisor_memory_release(self);
}

static void keep(activation *self) {
    spisor_mutex_lock(&activations_lock);
    self->next = activations;
    activations = self;
    spisor_mutex_unlock(&activations_lock);
}

/** The running activation of `context`, marked ended so a later one there is told apart; NULL for none. */
static activation *taken(const weivel_c_context *context) {
    spisor_mutex_lock(&activations_lock);
    activation *self = activations;
    while (self != NULL && self->context != context) {
        self = self->next;
    }
    if (self != NULL) {
        self->context = NULL;
    }
    spisor_mutex_unlock(&activations_lock);
    return self;
}

/** @implNote Outside `activations_lock`, since the wait for running calls must not hold up another scope. */
static void end(const weivel_c_context *context) {
    activation *self = taken(context);
    if (self != NULL) {
        stub_provider_close(self->provider);
        free_store_paths(self);
    }
}

void plugin_free_ended_activations(void) {
    spisor_mutex_lock(&activations_lock);
    for (activation **link = &activations; *link != NULL;) {
        activation *self = *link;
        if (self->context == NULL) {
            *link = self->next;
            discard(self);
        } else {
            link = &self->next;
        }
    }
    spisor_mutex_unlock(&activations_lock);
}

static uint32_t activate(void *data, weivel_c_context *context, weivel_c_completion *completion, const char **reason) {
    (void)data;
    (void)completion;
    activation *self = spisor_memory_allocate_zeroed(1, sizeof *self);
    if (self == NULL) {
        *reason = OUT_OF_MEMORY;
        return WEIVEL_C_ENTRY_FAILED;
    }
    self->context = context;
    if (!find_store(self, reason) || !open_provider(self, reason)) {
        discard(self);
        return WEIVEL_C_ENTRY_FAILED;
    }
    keep(self);
    if (!offer(self, reason)) {
        end(context);
        return WEIVEL_C_ENTRY_FAILED;
    }
    return WEIVEL_C_ENTRY_DONE;
}

static uint32_t deactivate(void *data, weivel_c_context *context, weivel_c_completion *completion,
                           const char **reason) {
    (void)data;
    (void)completion;
    (void)reason;
    end(context);
    return WEIVEL_C_ENTRY_DONE;
}

PROVIDER_STUB_EXPORT weivel_c_status weivel_c_plugin_entry(weivel_c_entry *entry) {
    entry->activate = activate;
    entry->deactivate = deactivate;
    entry->data = NULL;
    return WEIVEL_C_STATUS_OK;
}
