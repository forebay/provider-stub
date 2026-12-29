#ifndef CONNECTOR_STUB_TEST_SETTINGS_JSON_H
#define CONNECTOR_STUB_TEST_SETTINGS_JSON_H

/**
 * @file
 * The settings a test runs under, as JSON: what plugin.json defaults, with the test's own laid over them.
 */

#include "stub_check.h"
#include "cJSON.h"

static inline cJSON *manifest_defaults(void) {
    char *text = check_read_text(CONNECTOR_STUB_MANIFEST_PATH);
    cJSON *manifest = text == NULL ? NULL : cJSON_Parse(text);
    free(text);
    cJSON *config = cJSON_GetObjectItemCaseSensitive(manifest, "config");
    cJSON *defaults = cJSON_DetachItemFromObjectCaseSensitive(config, "defaults");
    cJSON_Delete(manifest);
    CHECK(defaults != NULL);
    return defaults;
}

/** Lays `overrides`, a JSON object's text, over `settings`. */
static inline void settings_lay(cJSON *settings, const char *overrides) {
    cJSON *laid = cJSON_Parse(overrides);
    CHECK(laid != NULL);
    const cJSON *member;
    cJSON_ArrayForEach(member, laid) {
        cJSON_DeleteItemFromObjectCaseSensitive(settings, member->string);
        cJSON_AddItemToObject(settings, member->string, cJSON_Duplicate(member, 1));
    }
    cJSON_Delete(laid);
}

#endif
