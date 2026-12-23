#include "plugin_config.h"

#include <string.h>

_Static_assert(sizeof(spisor_value) == sizeof(weivel_standard_value),
               "a weivel value is read as spisor's, which restates it member for member");

int plugin_config_readable(const weivel_standard_config *config) {
    return WEIVEL_STANDARD_OFFERS(weivel_standard_config, config, get_tree) &&
           WEIVEL_STANDARD_OFFERS(weivel_standard_config, config, release_tree);
}

/** The host's answer as a stub_setting_source gives it: whatever is neither OK nor out of memory cannot be read. */
static spisor_status readable_or_refused(spisor_status status) {
    return status == SPISOR_OK || status == SPISOR_OUT_OF_MEMORY ? status : SPISOR_REFUSED;
}

spisor_status plugin_config_read(void *data, const char *key, spisor_value_tree *tree) {
    const weivel_standard_config *config = data;
    weivel_standard_value_tree read = WEIVEL_INIT(weivel_standard_value_tree);
    weivel_status status = config->get_tree(config->context, key, &read, NULL);
    if (status == WEIVEL_STATUS_NONE) {
        return SPISOR_OK;
    }
    if (status != WEIVEL_STATUS_OK) {
        return readable_or_refused((spisor_status)status);
    }
    spisor_value root;
    memcpy(&root, &read.root, sizeof root);
    spisor_status built = spisor_value_build(&root, tree);
    config->release_tree(config->context, &read);
    return readable_or_refused(built);
}
