#include "stub_offered.h"

#include "spisor/allocation.h"

#define ACCOUNT_KIND "stub.account"

static void free_accounts(forebay_provider_account *accounts, size_t count) {
    for (size_t index = 0; index < count; index++) {
        spisor_memory_release((char *)accounts[index].id);
    }
    spisor_memory_release(accounts);
}

/** Copies the listed accounts that are enabled into `offered`, counting them; 0 out of memory. */
static int fill_offered(const forebay_accounts_list_answer *listing, double now, forebay_provider_account *offered,
                        size_t *count) {
    for (size_t index = 0; index < listing->count; index++) {
        const stub_account_state state = stub_account_state_of(&listing->accounts[index], now);
        if (state.id == NULL || !state.is_enabled) {
            continue;
        }
        forebay_provider_account account = {spisor_memory_duplicate_text(state.id), ACCOUNT_KIND,
                                            state.cooling_until == 0 ? 1u : 0u, state.is_rate_limited ? 1u : 0u,
                                            state.is_rate_limited ? state.cooling_until : 0};
        if (account.id == NULL) {
            return 0;
        }
        offered[(*count)++] = account;
    }
    return 1;
}

static spisor_status offer(const forebay_accounts_list_answer *listing, double now,
                           forebay_connector_accounts_answer *answer) {
    size_t count = 0;
    if (listing->count == 0) {
        return SPISOR_OK;
    }
    forebay_provider_account *offered = spisor_memory_allocate_zeroed(listing->count, sizeof *offered);
    if (offered == NULL || !fill_offered(listing, now, offered, &count)) {
        free_accounts(offered, count);
        return SPISOR_OUT_OF_MEMORY;
    }
    answer->accounts = offered;
    answer->count = count;
    answer->storage = offered;
    return SPISOR_OK;
}

spisor_status stub_offered_fill(const stub_accounts *accounts, double now, forebay_connector_accounts_answer *answer,
                                spisor_refusal *refusal) {
    forebay_accounts_list_answer listing = SPISOR_INIT(forebay_accounts_list_answer);
    spisor_status status = stub_accounts_list(accounts, &listing, refusal);
    if (status == SPISOR_OK) {
        status = offer(&listing, now, answer);
    }
    accounts->service->release_list_answer(accounts->service->context, &listing);
    return status;
}

void stub_offered_release(forebay_connector_accounts_answer *answer) {
    free_accounts(answer->storage, answer->count);
    answer->accounts = NULL;
    answer->count = 0;
    answer->storage = NULL;
}
