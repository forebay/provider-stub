#include "stub_catalog.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "spisor/allocation.h"

#define CONTEXT_WINDOW 200000
#define OUTPUT_LIMIT 64000
#define NAME_BYTES 32
#define MOST_MODELS (1u << 20)

typedef struct named_model {
    const char *id;
    const char *name;
} named_model;

static const named_model NAMED_MODELS[] = {
    {STUB_DEFAULT_MODEL_ID, "Stub Default"},
    {"stub-pro", "Stub Pro"},
    {"stub-fast", "Stub Fast"},
};

/** The stub answers whatever it is sent with the same text, so a request to it may hold anything. */
static const char *const TAKES[] = {"image", "tools", "thinking"};

#define NAMED_MODEL_COUNT (sizeof NAMED_MODELS / sizeof NAMED_MODELS[0])

/** The models and the ids and names past the named ones, which `stub-<n>` and `Stub <n>` spell. */
typedef struct catalog_storage {
    forebay_catalog_model *models;
    char (*ids)[NAME_BYTES];
    char (*names)[NAME_BYTES];
} catalog_storage;

/** At least one model and at most MOST_MODELS; a fraction counts down. */
static size_t model_count_of(double count, int serving) {
    if (!serving) {
        return 0;
    }
    double whole = floor(count);
    return whole < 1 ? 1 : whole > MOST_MODELS ? MOST_MODELS : (size_t)whole;
}

static void free_storage(catalog_storage *storage) {
    if (storage != NULL) {
        spisor_memory_release(storage->models);
        spisor_memory_release(storage->ids);
        spisor_memory_release(storage->names);
        spisor_memory_release(storage);
    }
}

static catalog_storage *allocate_storage(size_t count) {
    catalog_storage *storage = spisor_memory_allocate_zeroed(1, sizeof *storage);
    if (storage == NULL || count == 0) {
        return storage;
    }
    storage->models = spisor_memory_allocate_zeroed(count, sizeof *storage->models);
    storage->ids = spisor_memory_allocate_zeroed(count, sizeof *storage->ids);
    storage->names = spisor_memory_allocate_zeroed(count, sizeof *storage->names);
    if (storage->models == NULL || storage->ids == NULL || storage->names == NULL) {
        free_storage(storage);
        return NULL;
    }
    return storage;
}

static void fill_model(catalog_storage *storage, size_t index) {
    forebay_catalog_model *model = &storage->models[index];
    if (index < NAMED_MODEL_COUNT) {
        model->id = NAMED_MODELS[index].id;
        model->name = NAMED_MODELS[index].name;
    } else {
        snprintf(storage->ids[index], NAME_BYTES, "stub-%zu", index + 1);
        snprintf(storage->names[index], NAME_BYTES, "Stub %zu", index + 1);
        model->id = storage->ids[index];
        model->name = storage->names[index];
    }
    model->has_context = 1;
    model->context = CONTEXT_WINDOW;
    model->has_output = 1;
    model->output = OUTPUT_LIMIT;
    model->has_takes = 1;
    model->takes = TAKES;
    model->take_count = sizeof TAKES / sizeof TAKES[0];
}

spisor_status stub_catalog_fill(double count, int serving, forebay_connector_models_answer *answer) {
    size_t model_count = model_count_of(count, serving);
    catalog_storage *storage = allocate_storage(model_count);
    if (storage == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    for (size_t index = 0; index < model_count; index++) {
        fill_model(storage, index);
    }
    answer->provider = STUB_CONNECTOR_NAME;
    answer->models = storage->models;
    answer->model_count = model_count;
    answer->has_ranking = 0;
    answer->default_model = STUB_DEFAULT_MODEL_ID;
    answer->storage = storage;
    return SPISOR_OK;
}

void stub_catalog_release(forebay_connector_models_answer *answer) {
    free_storage(answer->storage);
    uint32_t size = answer->size;
    memset(answer, 0, sizeof *answer);
    answer->size = size;
}
