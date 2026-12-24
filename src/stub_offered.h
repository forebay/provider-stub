#ifndef CONNECTOR_STUB_OFFERED_H
#define CONNECTOR_STUB_OFFERED_H

#include "forebay/connector.h"
#include "stub_accounts.h"

/**
 * Fills the empty answer with every enabled account in store order: available, limited until its reset, or cooling after an
 * error, which names no time as no limit holds it. Released with stub_offered_release.
 */
spisor_status stub_offered_fill(const stub_accounts *accounts, double now, forebay_connector_accounts_answer *answer,
                                spisor_refusal *refusal);

/** Frees what stub_offered_fill put in the answer and leaves it empty. */
void stub_offered_release(forebay_connector_accounts_answer *answer);

#endif
