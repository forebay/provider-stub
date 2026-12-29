#ifndef CONNECTOR_STUB_TEST_PLUGIN_HOST_H
#define CONNECTOR_STUB_TEST_PLUGIN_HOST_H

/**
 * @file
 * The host as src/plugin.c sees it, for a test that activates and deactivates the real entry: the context's functions
 * are this file's, `accounts` is forebay-library's over a scratch folder, and the settings are plugin.json's defaults
 * with a test's own laid over them. It counts every reach into it, so a test sees one made after a deactivation, and
 * can hold an accounts listing open while the plugin is deactivated.
 */

#include <weivel/c/context.h>
#include <weivel/c/context/operations.h>
#include <weivel/c/host/entry.h>
#include <weivel/services.h>

#include "stub_check.h"
#include "forebay/accounts.h"
#include "forebay/connector.h"
#include "scratch.h"
#include "spisor/json_allocation.h"
#include "spisor/json_value.h"
#include "spisor/mutex.h"
#include "settings_json.h"
#include "stub_clock.h"
#include "threads.h"

#define HOST_LOG_BYTES 16384

weivel_c_status weivel_c_plugin_entry(weivel_c_entry *entry);

typedef struct plugin_host {
    char folder[512];
    cJSON *settings;
    weivel_c_entry entry;
    forebay_accounts_definition accounts;
    weivel_standard_paths paths;
    weivel_standard_config config;
    weivel_standard_log logged;
    const forebay_connector_definition *provided;
    const weivel_c_methods *methods;
    int refuses_methods;
    /** The id of a service the host does not offer, NULL for none. */
    const char *lacks;
    /** The one reach into the host that runs out of memory: a service's id, "folder", "provide" or "register". */
    const char *out_of_memory_at;
    spisor_mutex lock;
    unsigned listing_milliseconds;
    int listings_running;
    int reaches;
    char log[HOST_LOG_BYTES];
} plugin_host;

static plugin_host host;

static inline int host_runs_out_at(const char *reach) {
    return host.out_of_memory_at != NULL && strcmp(host.out_of_memory_at, reach) == 0;
}

static inline void host_reached(void) {
    spisor_mutex_lock(&host.lock);
    host.reaches++;
    spisor_mutex_unlock(&host.lock);
}

static inline int host_reaches(void) {
    spisor_mutex_lock(&host.lock);
    int reaches = host.reaches;
    spisor_mutex_unlock(&host.lock);
    return reaches;
}

static inline void host_listing(int change) {
    spisor_mutex_lock(&host.lock);
    host.listings_running += change;
    spisor_mutex_unlock(&host.lock);
}

static inline int host_listings_running(void) {
    spisor_mutex_lock(&host.lock);
    int running = host.listings_running;
    spisor_mutex_unlock(&host.lock);
    return running;
}

static inline spisor_status host_list(void *context, const forebay_accounts_list_argument *argument,
                               forebay_accounts_list_answer *answer, spisor_refusal *refusal) {
    const forebay_accounts_definition *accounts = forebay_accounts_definition_of();
    host_reached();
    host_listing(1);
    stub_clock_pause(host.listing_milliseconds);
    spisor_status status = accounts->list(context, argument, answer, refusal);
    host_listing(-1);
    return status;
}

static inline weivel_status host_plugin_folder(void *context, const char **directory) {
    (void)context;
    *directory = host_runs_out_at("folder") ? NULL : host.folder;
    return *directory != NULL ? WEIVEL_STATUS_OK : WEIVEL_STATUS_OUT_OF_MEMORY;
}

static inline weivel_status host_get_tree(void *context, const char *key, weivel_standard_value_tree *tree,
                                   weivel_standard_service_refusal *refusal) {
    (void)context;
    (void)refusal;
    host_reached();
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(host.settings, key);
    if (value == NULL) {
        return WEIVEL_STATUS_NONE;
    }
    spisor_value_tree built = SPISOR_INIT(spisor_value_tree);
    if (spisor_value_of_json(value, &built) != SPISOR_OK) {
        return WEIVEL_STATUS_OUT_OF_MEMORY;
    }
    memcpy(&tree->root, &built.root, sizeof built.root);
    tree->storage = built.storage;
    return WEIVEL_STATUS_OK;
}

static inline void host_release_tree(void *context, weivel_standard_value_tree *tree) {
    (void)context;
    spisor_value_tree built = SPISOR_INIT(spisor_value_tree);
    memcpy(&built.root, &tree->root, sizeof built.root);
    built.storage = tree->storage;
    spisor_value_release(&built);
    tree->storage = NULL;
}

static inline weivel_status host_write_log(void *context, uint32_t level, const char *message,
                                    const weivel_standard_value *fields, weivel_standard_service_refusal *refusal) {
    CHECK(context == &host && fields == NULL && refusal == NULL);
    CHECK(level == WEIVEL_STANDARD_LOG_WARN || level == WEIVEL_STANDARD_LOG_INFO);
    spisor_mutex_lock(&host.lock);
    host.reaches++;
    size_t used = strlen(host.log);
    snprintf(host.log + used, sizeof host.log - used, "%s %s\n", level == WEIVEL_STANDARD_LOG_WARN ? "warn" : "info",
             message);
    spisor_mutex_unlock(&host.lock);
    return WEIVEL_STATUS_OK;
}

weivel_c_status weivel_c_context_get_service(weivel_c_context *context, const char *id, void **service,
                                             weivel_c_refusal *refusal) {
    (void)context;
    (void)refusal;
    if (host_runs_out_at(id)) {
        *service = NULL;
        return WEIVEL_C_STATUS_OUT_OF_MEMORY;
    }
    if (host.lacks != NULL && strcmp(host.lacks, id) == 0) {
        *service = NULL;
        return WEIVEL_C_STATUS_NONE;
    }
    *service = strcmp(id, "forebay.accounts") == 0                        ? (void *)&host.accounts
               : strcmp(id, WEIVEL_STANDARD_SERVICE_PATHS) == 0  ? (void *)&host.paths
               : strcmp(id, WEIVEL_STANDARD_SERVICE_CONFIG) == 0 ? (void *)&host.config
               : strcmp(id, WEIVEL_STANDARD_SERVICE_LOG) == 0    ? (void *)&host.logged
                                                                 : NULL;
    return *service != NULL ? WEIVEL_C_STATUS_OK : WEIVEL_C_STATUS_NONE;
}

/** @implNote The real host prints this one to its own standard error, which nobody sees beside an application. */
weivel_c_status weivel_c_context_log(weivel_c_context *context, uint32_t level, const char *text) {
    (void)context;
    (void)level;
    check_fail("the context's log", "was given \"%s\", which no file keeps", text);
    return WEIVEL_C_STATUS_OK;
}

weivel_c_status weivel_c_context_provide_capability(weivel_c_context *context, const char *id, void *implementation,
                                                    weivel_handle *handle, weivel_c_refusal *refusal) {
    (void)context;
    (void)id;
    (void)handle;
    (void)refusal;
    host.provided = implementation;
    return host_runs_out_at("provide") ? WEIVEL_C_STATUS_OUT_OF_MEMORY : WEIVEL_C_STATUS_OK;
}

weivel_c_status weivel_c_context_register_methods(weivel_c_context *context, const char *id,
                                                  const struct weivel_c_methods *methods,
                                                  const weivel_c_capacity_answerer *capacity, weivel_handle *handle,
                                                  weivel_c_refusal *refusal) {
    (void)context;
    (void)id;
    (void)capacity;
    (void)handle;
    (void)refusal;
    host.methods = methods;
    if (host_runs_out_at("register")) {
        return WEIVEL_C_STATUS_OUT_OF_MEMORY;
    }
    return host.refuses_methods ? WEIVEL_C_STATUS_FAILED : WEIVEL_C_STATUS_OK;
}

static inline void host_open(const char *overrides) {
    memset(&host, 0, sizeof host);
    spisor_mutex unheld = SPISOR_MUTEX_INIT;
    host.lock = unheld;
    scratch_folder(host.folder, sizeof host.folder);
    host.settings = manifest_defaults();
    settings_lay(host.settings, overrides);
    host.accounts = *(const forebay_accounts_definition *)forebay_accounts_definition_of();
    host.accounts.list = host_list;
    host.paths.size = (uint32_t)sizeof host.paths;
    host.paths.plugin = host_plugin_folder;
    host.config.size = (uint32_t)sizeof host.config;
    host.config.get_tree = host_get_tree;
    host.config.release_tree = host_release_tree;
    host.logged.size = (uint32_t)sizeof host.logged;
    host.logged.context = &host;
    host.logged.write = host_write_log;
    host.entry.size = (uint32_t)sizeof host.entry;
    CHECK(weivel_c_plugin_entry(&host.entry) == WEIVEL_C_STATUS_OK);
}

static inline void host_close(void) {
    cJSON_Delete(host.settings);
    host.settings = NULL;
}

/** A context's address stands for a scope; the plugin hands it back and never reads it. */
static inline weivel_c_context *host_scope(size_t index) {
    static char scopes[2];
    return (weivel_c_context *)&scopes[index];
}

static inline uint32_t host_activate(size_t scope, const char **why) {
    return host.entry.activate(host.entry.data, host_scope(scope), NULL, why);
}

static inline void host_deactivate(size_t scope) {
    const char *why = NULL;
    CHECK(host.entry.deactivate(host.entry.data, host_scope(scope), NULL, &why) == WEIVEL_C_ENTRY_DONE);
}

/** Calls the method `name` of the methods registered last; the answer is released with host_release_method. */
static inline weivel_c_status host_call(const weivel_c_methods *methods, const char *name,
                                 weivel_c_operation_answer *answer) {
    weivel_standard_value none;
    memset(&none, 0, sizeof none);
    weivel_c_operation_answer empty = WEIVEL_INIT(weivel_c_operation_answer);
    *answer = empty;
    for (uint32_t index = 0; index < methods->count; index++) {
        const weivel_c_operation *operation = methods->operations[index];
        if (strcmp(operation->name, name) == 0) {
            return operation->call(operation->data, &none, answer);
        }
    }
    return WEIVEL_C_STATUS_NONE;
}

static inline void host_release_method(weivel_c_operation_answer *answer) {
    if (answer->release != NULL) {
        answer->release(answer->release_data, answer);
    }
}

#endif
