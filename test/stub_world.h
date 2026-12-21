#ifndef PROVIDER_STUB_TEST_WORLD_H
#define PROVIDER_STUB_TEST_WORLD_H

/**
 * @file
 * The stub's provider over forebay-library's real `accounts`, linked from its objects, a store in a fresh scratch
 * folder, and the settings plugin.json defaults with a test's own laid over them; the clock and the dice are the
 * test's to set.
 */

#include <stdio.h>
#include <string.h>

#include "check.h"
#include "cJSON.h"
#include "forebay/accounts.h"
#include "scratch.h"
#include "spisor/allocation.h"
#include "spisor/json_allocation.h"
#include "spisor/json_value.h"
#include "stub_provider.h"

#define WORLD_LOG_BYTES 4096
#define WORLD_PATH_BYTES 512

static double world_clock = 1700000000000.0;
static double world_dice = 0.5;

static inline double world_now(void) {
    return world_clock;
}

static inline double world_random(void) {
    return world_dice;
}

typedef struct stub_world {
    char folder[WORLD_PATH_BYTES];
    char store[WORLD_PATH_BYTES + 32];
    cJSON *settings;
    char log[WORLD_LOG_BYTES];
    stub_provider *provider;
    const forebay_provider_definition *definition;
} stub_world;

static inline void world_log(void *data, stub_log_level level, const char *line) {
    stub_world *world = data;
    size_t used = strlen(world->log);
    snprintf(world->log + used, sizeof world->log - used, "%s %s\n", level == STUB_LOG_WARNING ? "warn" : "info",
             line);
}

static inline int world_read_setting(void *data, const char *key, spisor_value_tree *tree) {
    const stub_world *world = data;
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(world->settings, key);
    return value == NULL || spisor_value_of_json(value, tree) == SPISOR_OK;
}

static inline cJSON *manifest_defaults(void) {
    char *text = check_read_text(PROVIDER_STUB_MANIFEST_PATH);
    cJSON *manifest = text == NULL ? NULL : cJSON_Parse(text);
    free(text);
    cJSON *config = cJSON_GetObjectItemCaseSensitive(manifest, "config");
    cJSON *defaults = cJSON_DetachItemFromObjectCaseSensitive(config, "defaults");
    cJSON_Delete(manifest);
    CHECK(defaults != NULL);
    return defaults;
}

/** Lays `overrides`, a JSON object's text, over the world's settings. */
static inline void world_set(stub_world *world, const char *overrides) {
    cJSON *laid = cJSON_Parse(overrides);
    CHECK(laid != NULL);
    const cJSON *member;
    cJSON_ArrayForEach(member, laid) {
        cJSON_DeleteItemFromObjectCaseSensitive(world->settings, member->string);
        cJSON_AddItemToObject(world->settings, member->string, cJSON_Duplicate(member, 1));
    }
    cJSON_Delete(laid);
}

static inline void world_open(stub_world *world, const char *overrides) {
    memset(world, 0, sizeof *world);
    scratch_folder(world->folder, sizeof world->folder);
    snprintf(world->store, sizeof world->store, "%s/accounts.json", world->folder);
    world->settings = manifest_defaults();
    world_set(world, overrides);
    stub_hooks hooks;
    memset(&hooks, 0, sizeof hooks);
    hooks.accounts.service = forebay_accounts_definition_of();
    hooks.accounts.store = world->store;
    hooks.accounts.folder = world->folder;
    hooks.settings.data = world;
    hooks.settings.read = world_read_setting;
    hooks.now = world_now;
    hooks.random = world_random;
    hooks.log = world_log;
    hooks.log_data = world;
    world->provider = stub_provider_open(&hooks);
    CHECK(world->provider != NULL);
    world->definition = &world->provider->definition;
}

static inline void world_close(stub_world *world) {
    stub_provider_close(world->provider);
    cJSON_Delete(world->settings);
}

/** Adds the next demo account as the login action does, answering its id into `id`. */
static inline void world_login(stub_world *world, char *id, size_t capacity) {
    spisor_value_tree answer = SPISOR_INIT(spisor_value_tree);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    CHECK(stub_accounts_login(&world->provider->hooks.accounts, world_clock, &answer, &refusal) == SPISOR_OK);
    const spisor_value *added = spisor_value_member(&answer.root, "added", 5);
    snprintf(id, capacity, "%s", added != NULL && added->kind == SPISOR_VALUE_TEXT ? added->text : "");
    spisor_value_release(&answer);
    spisor_refusal_release(&refusal);
}

/** The store's text, freed with free; NULL when there is none. */
static inline char *world_store_text(const stub_world *world) {
    return check_read_text(world->store);
}

#endif
