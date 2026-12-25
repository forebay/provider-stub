#ifndef CONNECTOR_STUB_CATALOG_H
#define CONNECTOR_STUB_CATALOG_H

#include "forebay/connector.h"

#define STUB_CONNECTOR_NAME "connector-stub"
#define STUB_DEFAULT_MODEL_ID "stub-model"

/**
 * Fills the empty `answer` with the stub's catalog entry: the first `count` stub models, never fewer than one, or none
 * while no account can serve. OUT_OF_MEMORY with the answer left empty.
 */
spisor_status stub_catalog_fill(double count, int serving, forebay_connector_models_answer *answer);

void stub_catalog_release(forebay_connector_models_answer *answer);

#endif
