#include "stub_serve.h"

#include <string.h>

#include "forebay/reply.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "stub_catalog.h"
#include "stub_rate_limit.h"
#include "stub_replies.h"
#include "stub_text.h"

#define FAIL_RATE_STATUS 529
#define UNAVAILABLE_STATUS 503
#define RATE_LIMITED_STATUS 429
#define FAIL_RATE_MESSAGE "Stub overloaded (fail_rate)"
#define ALL_COOLING_MESSAGE "every stub account is cooling down"
#define NONE_LEFT_MESSAGE "no stub account is available: at least one is rate limited"
#define LIMITED_FORMAT "the stub account %s is rate limited until its reset"
#define NO_ACCOUNT_MESSAGE "no stub account can serve: add one with the login action"
#define NOT_SERVED_PREFIX "provider-stub could not serve the request: "
#define NOT_REPORTED_FORMAT "provider-stub could not report how a request on %s went: %s"
#define NOT_REPORTED_MESSAGE "provider-stub could not report how a request went: out of memory"

/** One request being served: what it reads, and the claim it made. */
typedef struct serving {
    const stub_provider *provider;
    stub_call *call;
    const forebay_provider_handle_argument *argument;
    forebay_provider_handle_answer *answer;
    stub_settings settings;
    /** When it claimed, which every wait it answers counts from. */
    double now;
    forebay_accounts_acquire_answer claim;
} serving;

/** A thrown call, its message written only into an answer whose size reaches it, since it lies past the first shape. */
static spisor_status answer_thrown(forebay_provider_handle_answer *answer, const char *prefix, const char *detail) {
    answer->kind = FOREBAY_PROVIDER_HANDLE_THROWN;
    if (!spisor_has_shape(answer->size, SPISOR_SHAPE_THROUGH(forebay_provider_handle_answer, message))) {
        return SPISOR_OK;
    }
    answer->message = stub_text("%s%s", prefix, detail);
    return answer->message == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

static spisor_status answer_failure(forebay_provider_handle_answer *answer, uint32_t status, uint32_t reply_kind,
                                    const char *message, stub_retry retry) {
    answer->failure = stub_failure(status, reply_kind, message, retry);
    answer->kind = FOREBAY_PROVIDER_HANDLE_FAILURE;
    return answer->failure == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

static void logged(const stub_hooks *hooks, stub_log_level level, const char *line) {
    if (hooks->log != NULL) {
        hooks->log(hooks->log_data, level, line);
    }
}

static const char *declined_because(const spisor_refusal *refusal) {
    return refusal->detail == NULL ? "the accounts service declined without a reason" : refusal->detail;
}

/**
 * Records how the request went on the claimed account, at the time it went so, which the latency wait may have put
 * long after the claim; a report that fails is logged, and the answer still given.
 */
static void reported(const serving *request, uint32_t outcome, int has_reset_at, double reset_at) {
    const stub_hooks *hooks = &request->provider->hooks;
    stub_report report = {request->claim.id, outcome, hooks->now(), hooks->random(), has_reset_at, reset_at};
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = stub_accounts_report(&hooks->accounts, &report, &refusal);
    if (status != SPISOR_OK) {
        char *line = stub_text(NOT_REPORTED_FORMAT, request->claim.id,
                               status == SPISOR_OUT_OF_MEMORY ? "out of memory" : declined_because(&refusal));
        logged(hooks, STUB_LOG_WARNING, line == NULL ? NOT_REPORTED_MESSAGE : line);
        spisor_memory_release(line);
    }
    spisor_refusal_release(&refusal);
}

static int claimed_one_available(const forebay_accounts_acquire_answer *claim) {
    return claim->kind == FOREBAY_ACCOUNTS_CLAIMED && claim->available == 1 && claim->id != NULL;
}

/** The wait until the soonest account frees, where the pool knows it. */
static stub_retry retry_of_claim(const serving *request) {
    const forebay_accounts_acquire_answer *claim = &request->claim;
    stub_retry retry = {claim->knows_available_at == 1, 0};
    if (retry.known && claim->available_at > request->now) {
        retry.milliseconds = claim->available_at - request->now;
    }
    return retry;
}

/** A 503 saying when to retry where the pool knows it. */
static spisor_status unavailable(serving *request) {
    const forebay_accounts_acquire_answer *claim = &request->claim;
    stub_retry retry = retry_of_claim(request);
    const char *message =
        claim->kind == FOREBAY_ACCOUNTS_CLAIMED || retry.known ? ALL_COOLING_MESSAGE : NO_ACCOUNT_MESSAGE;
    return answer_failure(request->answer, UNAVAILABLE_STATUS, FOREBAY_REPLY_PROVIDER_FAILURE, message, retry);
}

/**
 * With the stub's own limit holding an account and no other available, the answer is the rate limit with the wait
 * until the soonest frees, on which a proxy falls back to its next provider as it would not on a 503.
 */
static spisor_status limit_leaves_none(serving *request) {
    stub_retry retry = retry_of_claim(request);
    return answer_failure(request->answer, RATE_LIMITED_STATUS, FOREBAY_REPLY_RATE_LIMITED, NONE_LEFT_MESSAGE, retry);
}

static spisor_status nobody_available(serving *request, spisor_refusal *refusal) {
    int holds = 0;
    spisor_status status = stub_rate_limit_holds(&request->settings, &request->provider->hooks.accounts, request->now,
                                                 &holds, refusal);
    if (status != SPISOR_OK) {
        return status;
    }
    return holds ? limit_leaves_none(request) : unavailable(request);
}

/** The claimed account answers the limit, as an upstream would, and the pool hears it limited until the reset. */
static spisor_status limited(serving *request) {
    double reset_at = request->settings.rate_limit_until;
    stub_retry retry = {1, reset_at - request->now};
    char *message = stub_text(LIMITED_FORMAT, request->claim.id);
    if (message == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    reported(request, FOREBAY_ACCOUNTS_RATE_LIMITED, 1, reset_at);
    spisor_status status =
        answer_failure(request->answer, RATE_LIMITED_STATUS, FOREBAY_REPLY_RATE_LIMITED, message, retry);
    spisor_memory_release(message);
    return status;
}

static int rolled_failure(const serving *request) {
    return request->settings.fail_rate > 0 && request->provider->hooks.random() < request->settings.fail_rate;
}

/**
 * @implNote The failure roll comes before the latency wait, so a failing stub fails at once. It is reported as an
 * error, which cools the account down for a short jittered while, so `fail_rate` also exercises rotation and cooldown.
 */
static spisor_status overloaded(serving *request) {
    stub_retry unknown = {0, 0};
    reported(request, FOREBAY_ACCOUNTS_ERROR, 0, 0);
    return answer_failure(request->answer, FAIL_RATE_STATUS, FOREBAY_REPLY_PROVIDER_FAILURE, FAIL_RATE_MESSAGE,
                          unknown);
}

static int was_cancelled(const serving *request) {
    stub_calls *calls = request->provider->calls;
    double latency = request->settings.latency_milliseconds;
    int waited = latency <= 0 || stub_calls_waited(calls, request->call, latency);
    return !waited || stub_calls_cancelled(calls, request->call);
}

static spisor_status cancelled(serving *request) {
    logged(&request->provider->hooks, STUB_LOG_INFO, STUB_CANCELLED_MESSAGE);
    return answer_thrown(request->answer, "", STUB_CANCELLED_MESSAGE);
}

static int streams(const serving *request) {
    switch (request->settings.streaming) {
    case STUB_STREAMING_ALWAYS:
        return 1;
    case STUB_STREAMING_NEVER:
        return 0;
    default:
        return request->argument->request->stream == 1;
    }
}

static spisor_status canned(serving *request) {
    const forebay_ir_request *asked = request->argument->request;
    const char *model = asked->model != NULL && asked->model[0] != '\0' ? asked->model : STUB_DEFAULT_MODEL_ID;
    forebay_provider_handle_answer *answer = request->answer;
    if (streams(request)) {
        answer->kind = FOREBAY_PROVIDER_HANDLE_STREAM;
        answer->stream = stub_canned_stream(model, request->settings.response_text);
        if (answer->stream == NULL) {
            return SPISOR_OUT_OF_MEMORY;
        }
        stub_stream_belongs_to(answer->stream, request->provider->calls, request->call,
                               request->settings.stream_latency_milliseconds);
        return SPISOR_OK;
    }
    answer->kind = FOREBAY_PROVIDER_HANDLE_RESPONSE;
    answer->response = stub_canned_response(model, request->settings.response_text);
    return answer->response == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

static int reaches_account(const forebay_provider_handle_answer *answer) {
    return spisor_has_shape(answer->size, SPISOR_SHAPE_THROUGH(forebay_provider_handle_answer, account));
}

/**
 * Names the claimed account, so the caller can go on with another when it fails.
 *
 * @implNote Before it serves, since an answer that holds a stream cannot be taken back once memory runs out.
 */
static spisor_status name_account(const serving *request) {
    if (!reaches_account(request->answer)) {
        return SPISOR_OK;
    }
    request->answer->account = spisor_memory_duplicate_text(request->claim.id);
    return request->answer->account == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

static spisor_status served_on_claim(serving *request, spisor_refusal *refusal) {
    if (!claimed_one_available(&request->claim)) {
        return nobody_available(request, refusal);
    }
    if (name_account(request) != SPISOR_OK) {
        return SPISOR_OUT_OF_MEMORY;
    }
    if (stub_rate_limit_limits(&request->settings, request->claim.id, request->now)) {
        return limited(request);
    }
    if (rolled_failure(request)) {
        return overloaded(request);
    }
    if (was_cancelled(request)) {
        return cancelled(request);
    }
    reported(request, FOREBAY_ACCOUNTS_SUCCESS, 0, 0);
    return canned(request);
}

/** The account the caller names, NULL for none and for an argument whose size ends before it. */
static const char *asked_account(const forebay_provider_handle_argument *argument) {
    return spisor_has_shape(argument->size, SPISOR_SHAPE_THROUGH(forebay_provider_handle_argument, account))
               ? argument->account
               : NULL;
}

static spisor_status served_with_settings(serving *request) {
    const stub_accounts *accounts = &request->provider->hooks.accounts;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    request->now = request->provider->hooks.now();
    spisor_status status =
        stub_accounts_acquire(accounts, asked_account(request->argument), request->settings.strategy, request->now,
                              &request->claim, &refusal);
    if (status == SPISOR_OK) {
        status = served_on_claim(request, &refusal);
    }
    if (status == SPISOR_REFUSED || status == SPISOR_MALFORMED) {
        status = answer_thrown(request->answer, NOT_SERVED_PREFIX,
                               declined_because(&refusal));
    }
    spisor_refusal_release(&refusal);
    accounts->service->release_acquire_answer(accounts->service->context, &request->claim);
    return status;
}

static spisor_status empty_unless_ok(spisor_status status, forebay_provider_handle_answer *answer) {
    if (status != SPISOR_OK) {
        stub_serve_release(answer);
    }
    return status;
}

spisor_status stub_serve(const stub_provider *provider, stub_call *call,
                         const forebay_provider_handle_argument *argument, forebay_provider_handle_answer *answer) {
    serving request;
    memset(&request, 0, sizeof request);
    request.provider = provider;
    request.call = call;
    request.argument = argument;
    request.answer = answer;
    request.claim.size = (uint32_t)sizeof request.claim;
    char *refusal = NULL;
    spisor_status status = SPISOR_OUT_OF_MEMORY;
    if (stub_settings_read(&provider->hooks.settings, &request.settings, &refusal)) {
        status = served_with_settings(&request);
        stub_settings_release(&request.settings);
    } else if (refusal != NULL) {
        status = answer_thrown(answer, NOT_SERVED_PREFIX, refusal);
    }
    spisor_memory_release(refusal);
    return empty_unless_ok(status, answer);
}

spisor_status stub_serve_ended(forebay_provider_handle_answer *answer) {
    return empty_unless_ok(answer_thrown(answer, "", STUB_ENDED_MESSAGE), answer);
}

void stub_serve_release(forebay_provider_handle_answer *answer) {
    stub_response_release(answer->response);
    stub_failure_release(answer->failure);
    answer->kind = 0;
    answer->response = NULL;
    answer->failure = NULL;
    answer->stream = NULL;
    if (spisor_has_shape(answer->size, SPISOR_SHAPE_THROUGH(forebay_provider_handle_answer, message))) {
        spisor_memory_release((char *)answer->message);
        answer->message = NULL;
    }
    if (reaches_account(answer)) {
        spisor_memory_release((char *)answer->account);
        answer->account = NULL;
    }
}
