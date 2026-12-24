#include "stub_accounts.h"

#include <stdio.h>
#include <string.h>

#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "spisor/file.h"

#define ACCOUNT_ID_BYTES 64
#define ERROR_COOLDOWN_BASE_MILLISECONDS 250
#define ERROR_COOLDOWN_MAX_MILLISECONDS 2000
/** The `cooldownReason` the accounts service stores for a rate limit without a lane, which every report here is. */
#define RATE_LIMITED_REASON "rate limited"

/** Answers `status`, why the service declined, refused or malformed, moved into `refusal` as spisor_refuse's own. */
static spisor_status relayed(const forebay_accounts_definition *service, spisor_status status,
                             spisor_refusal *service_refusal, spisor_refusal *refusal) {
    if (status == SPISOR_REFUSED || status == SPISOR_MALFORMED) {
        status = spisor_refuse_as(refusal, status, service_refusal->detail, service_refusal->fix);
    }
    service->release_refusal(service->context, service_refusal);
    return status;
}

spisor_status stub_accounts_list(const stub_accounts *accounts, forebay_accounts_list_answer *answer,
                                 spisor_refusal *refusal) {
    forebay_accounts_list_argument argument = SPISOR_INIT(forebay_accounts_list_argument);
    spisor_refusal service_refusal = SPISOR_INIT(spisor_refusal);
    argument.store = accounts->store;
    spisor_status status = accounts->service->list(accounts->service->context, &argument, answer, &service_refusal);
    return relayed(accounts->service, status, &service_refusal, refusal);
}

static const char *text_of(const spisor_value *account, const char *key) {
    const spisor_value *member = spisor_value_member(account, key, strlen(key));
    return member != NULL && member->kind == SPISOR_VALUE_TEXT ? member->text : NULL;
}

static const char *id_of(const spisor_value *account) {
    return text_of(account, "id");
}

/** Enabled unless its `enabled` is false. */
static int is_enabled(const spisor_value *account) {
    const spisor_value *enabled = spisor_value_member(account, "enabled", 7);
    return enabled == NULL || enabled->kind != SPISOR_VALUE_BOOLEAN || enabled->boolean;
}

static int is_cooling(const spisor_value *account, double now) {
    const spisor_value *until = spisor_value_member(account, "coolingDownUntil", 16);
    return until != NULL && until->kind == SPISOR_VALUE_NUMBER && until->number > now;
}

/** The rate limited accounts looked for: of one id, or of any for NULL, still cooling at `now`. */
typedef struct limited_search {
    const char *id;
    double now;
} limited_search;

static int is_rate_limited(const spisor_value *account, const limited_search *search) {
    const char *id = id_of(account);
    const char *reason = text_of(account, "cooldownReason");
    return id != NULL && (search->id == NULL || strcmp(id, search->id) == 0) && is_cooling(account, search->now) &&
           reason != NULL && strcmp(reason, RATE_LIMITED_REASON) == 0;
}

stub_account_state stub_account_state_of(const spisor_value *account, double now) {
    const limited_search any = {NULL, now};
    stub_account_state state = {id_of(account), is_enabled(account), 0, is_rate_limited(account, &any)};
    if (is_cooling(account, now)) {
        state.cooling_until = spisor_value_member(account, "coolingDownUntil", 16)->number;
    }
    return state;
}

/** Whether the store holds an enabled account, one `search` finds unless it is NULL. */
static spisor_status any_enabled(const stub_accounts *accounts, const limited_search *search, int *any,
                                 spisor_refusal *refusal) {
    forebay_accounts_list_answer answer = SPISOR_INIT(forebay_accounts_list_answer);
    spisor_status status = stub_accounts_list(accounts, &answer, refusal);
    *any = 0;
    for (size_t index = 0; status == SPISOR_OK && index < answer.count && !*any; index++) {
        const spisor_value *account = &answer.accounts[index];
        *any = is_enabled(account) && (search == NULL || is_rate_limited(account, search));
    }
    accounts->service->release_list_answer(accounts->service->context, &answer);
    return status;
}

spisor_status stub_accounts_any_enabled(const stub_accounts *accounts, int *any, spisor_refusal *refusal) {
    return any_enabled(accounts, NULL, any, refusal);
}

spisor_status stub_accounts_any_rate_limited(const stub_accounts *accounts, const char *id, double now, int *any,
                                             spisor_refusal *refusal) {
    limited_search search = {id, now};
    return any_enabled(accounts, &search, any, refusal);
}

static int is_taken(const forebay_accounts_list_answer *listing, const char *id) {
    for (size_t index = 0; index < listing->count; index++) {
        const char *taken = id_of(&listing->accounts[index]);
        if (taken != NULL && strcmp(taken, id) == 0) {
            return 1;
        }
    }
    return 0;
}

/** `stub-<n>@example.com`, n starting past the count of accounts and moving on past every id already taken. */
static void next_account_id(const forebay_accounts_list_answer *listing, char id[ACCOUNT_ID_BYTES]) {
    size_t number = listing->count + 1;
    do {
        snprintf(id, ACCOUNT_ID_BYTES, "stub-%zu@example.com", number++);
    } while (is_taken(listing, id));
}

static spisor_value text_value(const char *text) {
    spisor_value value = {SPISOR_VALUE_TEXT, 0, 0, text, strlen(text), NULL, NULL, 0};
    return value;
}

static spisor_entry entry_of(const char *key, spisor_value value) {
    spisor_entry entry = {key, strlen(key), value};
    return entry;
}

/** Lays the account `members` describes, its id among them, over the stored one, or adds it. */
static spisor_status upserted(const stub_accounts *accounts, const spisor_entry *members, size_t count,
                              spisor_refusal *refusal) {
    spisor_value account = {SPISOR_VALUE_RECORD, 0, 0, NULL, 0, NULL, members, count};
    forebay_accounts_upsert_argument argument = SPISOR_INIT(forebay_accounts_upsert_argument);
    forebay_accounts_upsert_answer answer = SPISOR_INIT(forebay_accounts_upsert_answer);
    spisor_refusal service_refusal = SPISOR_INIT(spisor_refusal);
    argument.store = accounts->store;
    argument.account = &account;
    spisor_status status = accounts->service->upsert(accounts->service->context, &argument, &answer, &service_refusal);
    return relayed(accounts->service, status, &service_refusal, refusal);
}

static spisor_status added(const stub_accounts *accounts, const char *id, double now, spisor_refusal *refusal) {
    spisor_value enabled = {SPISOR_VALUE_BOOLEAN, 1, 0, NULL, 0, NULL, NULL, 0};
    spisor_value added_at = {SPISOR_VALUE_NUMBER, 0, now, NULL, 0, NULL, NULL, 0};
    spisor_entry members[] = {entry_of("id", text_value(id)), entry_of("email", text_value(id)),
                              entry_of("label", text_value(id)), entry_of("enabled", enabled),
                              entry_of("addedAt", added_at)};
    return upserted(accounts, members, sizeof members / sizeof members[0], refusal);
}

static spisor_status folder_made(const stub_accounts *accounts, spisor_refusal *refusal) {
    spisor_status status = spisor_make_directories(accounts->folder);
    if (status == SPISOR_OK || status == SPISOR_OUT_OF_MEMORY) {
        return status;
    }
    return spisor_refuse(refusal, "the plugin's folder for its accounts store cannot be made", NULL);
}

static spisor_status added_answer(const char *id, spisor_value_tree *answer) {
    spisor_entry members[] = {entry_of("added", text_value(id))};
    spisor_value root = {SPISOR_VALUE_RECORD, 0, 0, NULL, 0, NULL, members, 1};
    return spisor_value_build(&root, answer);
}

spisor_status stub_accounts_login(const stub_accounts *accounts, double now, spisor_value_tree *answer,
                                  spisor_refusal *refusal) {
    forebay_accounts_list_answer listing = SPISOR_INIT(forebay_accounts_list_answer);
    char id[ACCOUNT_ID_BYTES];
    spisor_status status = stub_accounts_list(accounts, &listing, refusal);
    if (status == SPISOR_OK) {
        next_account_id(&listing, id);
    }
    accounts->service->release_list_answer(accounts->service->context, &listing);
    if (status == SPISOR_OK) {
        status = folder_made(accounts, refusal);
    }
    if (status == SPISOR_OK) {
        status = added(accounts, id, now, refusal);
    }
    return status == SPISOR_OK ? added_answer(id, answer) : status;
}

/** What an account's item says: its state, and beside a limit when it ends. */
static int add_standing(cJSON *item, const spisor_value *account, double now) {
    const limited_search any = {NULL, now};
    if (!is_enabled(account)) {
        return cJSON_AddStringToObject(item, "state", "paused") != NULL;
    }
    if (!is_rate_limited(account, &any)) {
        return cJSON_AddStringToObject(item, "state", "ready") != NULL &&
               cJSON_AddStringToObject(item, "said", "signed in") != NULL;
    }
    const spisor_value *until = spisor_value_member(account, "coolingDownUntil", 16);
    return cJSON_AddStringToObject(item, "state", "limited") != NULL &&
           cJSON_AddNumberToObject(item, "until", until->number) != NULL;
}

static int add_item(cJSON *items, const spisor_value *account, double now) {
    const char *id = id_of(account);
    cJSON *item = id == NULL ? NULL : cJSON_CreateObject();
    if (id == NULL) {
        return 1;
    }
    if (!cJSON_AddItemToArray(items, item)) {
        cJSON_Delete(item);
        return 0;
    }
    return cJSON_AddStringToObject(item, "id", id) != NULL && cJSON_AddStringToObject(item, "label", id) != NULL &&
           add_standing(item, account, now);
}

spisor_status stub_accounts_items(const stub_accounts *accounts, double now, cJSON *items, spisor_refusal *refusal) {
    forebay_accounts_list_answer listing = SPISOR_INIT(forebay_accounts_list_answer);
    spisor_status status = stub_accounts_list(accounts, &listing, refusal);
    for (size_t index = 0; status == SPISOR_OK && index < listing.count; index++) {
        status = add_item(items, &listing.accounts[index], now) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
    }
    accounts->service->release_list_answer(accounts->service->context, &listing);
    return status;
}

/** Refuses an id the store does not hold. */
static spisor_status known(const stub_accounts *accounts, const char *id, spisor_refusal *refusal) {
    forebay_accounts_list_answer listing = SPISOR_INIT(forebay_accounts_list_answer);
    spisor_status status = stub_accounts_list(accounts, &listing, refusal);
    if (status == SPISOR_OK && !is_taken(&listing, id)) {
        status = spisor_refuse(refusal, "there is no such account", "look at the list again, since it changed");
    }
    accounts->service->release_list_answer(accounts->service->context, &listing);
    return status;
}

spisor_status stub_accounts_pause(const stub_accounts *accounts, const char *id, int paused, spisor_refusal *refusal) {
    spisor_value enabled = {SPISOR_VALUE_BOOLEAN, !paused, 0, NULL, 0, NULL, NULL, 0};
    spisor_entry members[] = {entry_of("id", text_value(id)), entry_of("enabled", enabled)};
    spisor_status status = known(accounts, id, refusal);
    return status == SPISOR_OK ? upserted(accounts, members, sizeof members / sizeof members[0], refusal) : status;
}

spisor_status stub_accounts_remove(const stub_accounts *accounts, const char *id, spisor_refusal *refusal) {
    forebay_accounts_remove_argument argument = SPISOR_INIT(forebay_accounts_remove_argument);
    forebay_accounts_remove_answer answer = SPISOR_INIT(forebay_accounts_remove_answer);
    spisor_refusal service_refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = known(accounts, id, refusal);
    if (status != SPISOR_OK) {
        return status;
    }
    argument.store = accounts->store;
    argument.id = id;
    status = accounts->service->remove(accounts->service->context, &argument, &answer, &service_refusal);
    return relayed(accounts->service, status, &service_refusal, refusal);
}

spisor_status stub_accounts_acquire(const stub_accounts *accounts, const char *id, uint32_t strategy, double now,
                                    forebay_accounts_acquire_answer *answer, spisor_refusal *refusal) {
    forebay_accounts_acquire_argument argument = SPISOR_INIT(forebay_accounts_acquire_argument);
    spisor_refusal service_refusal = SPISOR_INIT(spisor_refusal);
    argument.store = accounts->store;
    argument.id = id;
    argument.strategy = strategy;
    argument.now = now;
    spisor_status status = accounts->service->acquire(accounts->service->context, &argument, answer, &service_refusal);
    return relayed(accounts->service, status, &service_refusal, refusal);
}

spisor_status stub_accounts_report(const stub_accounts *accounts, const stub_report *report, spisor_refusal *refusal) {
    forebay_accounts_report_argument argument = SPISOR_INIT(forebay_accounts_report_argument);
    forebay_accounts_report_answer answer = SPISOR_INIT(forebay_accounts_report_answer);
    spisor_refusal service_refusal = SPISOR_INIT(spisor_refusal);
    argument.store = accounts->store;
    argument.id = report->id;
    argument.outcome = report->outcome;
    argument.now = report->now;
    argument.has_reset_at = (uint32_t)report->has_reset_at;
    argument.reset_at = report->reset_at;
    argument.has_random = 1;
    argument.random = report->random;
    argument.base_milliseconds = ERROR_COOLDOWN_BASE_MILLISECONDS;
    argument.max_milliseconds = ERROR_COOLDOWN_MAX_MILLISECONDS;
    spisor_status status = accounts->service->report(accounts->service->context, &argument, &answer, &service_refusal);
    return relayed(accounts->service, status, &service_refusal, refusal);
}
