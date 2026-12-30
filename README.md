# provider-stub

A pretend AI provider with fixed answers, for tests and as the start of a real one.

It answers every request itself and never contacts an AI service. It can also fail, answer slowly or reach a limit when
a test asks for that, so the way from an AI tool through forebay to a provider can be tried without a real account.

This repository is a GitHub template: to write a connector of your own, start with a copy of it and follow
[Start from this template](#start-from-this-template).

## Part of

- **weivel** is the plugin engine: it loads plugins of several languages and lets them use each other.
  [weivel/core](https://github.com/weivel/core) is its core.
- **spisor** installs and runs plugins for AI tools; its program `spisor-host` is in
  [spisor/library](https://github.com/spisor/library).
- **forebay** is the AI proxy built on both. What a connector has to answer is written in
  [forebay-library](https://github.com/forebay/forebay-library). For a plugin that is no connector, start from
  [plugin-stub](https://github.com/forebay/plugin-stub) instead.

## State

This version is not released. The releases up to 1.10.9 on GitHub are an older, different program.

## Build and test

You need CMake, a C compiler and [naula](https://github.com/naula/naula), which checks out the other repositories at the
commits `repo.json` names.

```
naula siblings
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build --output-on-failure -C Debug
```

## Reference

The rest is for people who work on this repository or build on it.

## What this is

A fake AI provider, the reference example of a connector. It is a weivel plugin written in C, built as a shared
library on weivel/c's layer, that provides forebay-library's `forebay.connector` contract (`include/forebay/connector.h`)
and answers every request with a canned reply, so the account, routing and fallback pipeline can be proven end to end
without reaching any real upstream. It names no vendor: its failures are forebay's own reply kinds
(`include/forebay/reply.h`), and a proxy writes them in its client's format.

## Structure

- `src/plugin.c`: the entry. Activation finds forebay-library's `accounts`, the host's `weivel.config`, `weivel.log`
  (the application's `logs` folder, one file a day and start) and the folder `weivel.paths` gives the plugin, provides
  `forebay.connector` over the store `<plugin folder>/accounts.json`, and registers the methods `connector-stub:accounts`
  that the `login` and `accounts` actions call. Deactivation cancels
  the calls still running, waits until each has returned and then frees the store's paths; no call reaches the host
  after it. The connector and the methods, a few hundred bytes, stay until the library is unloaded, since the host
  releases answers and streams through the connector's definition after the deactivation. Each activation makes its own,
  so a second one in the same process shares nothing with the first, and whoever still calls the first is told that it
  ended.
- `src/stub_connector.c`: the contract. `models` offers the stub models only while the store holds an enabled account;
  `handle` registers its token and serves the request (`src/stub_serve.c`), and the token is forgotten once it answered,
  or with a stream once that is released; `next` hands out the stream's events one at a time, waiting
  `stream_latency_ms` before each; `cancel` ends the call its token names, a `next` that waits among it, and a token it
  does not know does nothing.
- `src/stub_serve.c`: one request. It reads the settings, claims an account through `accounts`, answers the rate
  limit when `src/stub_rate_limit.c` says it names the account, rolls `fail_rate`,
  waits `latency_ms` and answers the canned reply or its six stream events, reporting the outcome to `accounts`. A
  setting it cannot read or a claim `accounts` refuses answers THROWN with the reason; memory running out is always
  answered as OUT_OF_MEMORY, never as either.
- `src/stub_calls.c`: the calls by token, those whose stream is held among them, under one lock, the wait a cancellation
  ends from another thread, and the close that lets no further call in and waits for the running ones.
- `src/stub_accounts.c` and `src/plugin_actions.c`: `login` adds `stub-<n>@example.com`, making the store's folder
  first, and answers `{"added": <id>}`; `sign-in` does the same for a pasted code, which its first
  answer asks for with an address, as a real provider's does (the code is `stub-code`, and the address is an example's,
  where nothing answers); `accounts` answers `{provider, items, models}`, the shape an interface reads of any plugin, an
  account `ready`, `paused`, or `limited` with `until`, its `credential` always `login`, a model with its `context`; `pause`, `resume` and `remove` take an account's id.
- `src/stub_catalog.c`, `src/stub_replies.c`, `src/stub_settings.c`, `src/plugin_config.c`, `src/stub_text.c`,
  `src/stub_clock.c`: the model list, the replies and failure bodies, the settings read through `weivel.config` at
  every call, texts made as long as they need to be, the system's time, the steady clock waits count on, and the dice.
- `src/library_load.c`: installs cJSON's allocator when the library loads and frees at its unload what ended
  activations kept.

## What it answers

| case | answer |
| --- | --- |
| the rate limit names the claimed account | FAILURE 429, `FOREBAY_REPLY_RATE_LIMITED`, "the stub account <id> is rate limited until its reset", with the wait until `rate_limit_until`, reported to `accounts` as rate limited with that reset, so whoever is asked next is the next account |
| nobody available, and the rate limit holds at least one enabled account | FAILURE 429, `FOREBAY_REPLY_RATE_LIMITED`, "no stub account is available: at least one is rate limited", with the wait until the soonest frees, whatever that one cools for |
| no account can serve, also under a rate limit that names none of the store | FAILURE 503, `FOREBAY_REPLY_PROVIDER_FAILURE`, "no stub account can serve: add one with the login action" |
| every account cooling, none of them on the rate limit | FAILURE 503, `FOREBAY_REPLY_PROVIDER_FAILURE`, "every stub account is cooling down", with the wait until the soonest frees |
| the `fail_rate` roll | FAILURE 529, `FOREBAY_REPLY_PROVIDER_FAILURE`, "Stub overloaded (fail_rate)", at once, before the latency wait, reported to `accounts` as an error, which cools the account for a short jittered while |
| cancelled during the wait | THROWN, "connector-stub's call was cancelled before it was served", also logged |
| called after the deactivation | THROWN, "connector-stub was deactivated and serves no more calls", at once; `models` answers REFUSED and an action fails with the same text |
| a setting or a claim refused | THROWN, "connector-stub could not serve the request: <why>" |
| otherwise | RESPONSE, or STREAM when the request asks for one or `streaming` forces it: the text "<response_text> (served by <model>)", a text of nothing but blanks, JavaScript's `trim` deciding which, as "stub response", the model the request names or `stub-model` |

A failure's body is JSON, `{"reply_kind": "<a forebay_reply_kind by its name in reply.h>", "message": "..."}`, with
`content-type: application/json`, and with `retry-after` in whole seconds, rounded up, when the wait is known; the wait
is also in the failure's `retry_after_milliseconds`.

An answer names the account that was claimed. A request that names one is served on that account alone, and `accounts` of the
contract lists the enabled ones in store order: free, limited and until when, or cooling after an error. So a proxy has the next
account answer the same request when one is limited.

Routing goes to a proxy's next chain entry once no account of this provider is left at a 429, at a 503 and a 529 while another entry can
answer, and on every THROWN, since such a call got no upstream response. So the rate limit is how a test proves a move from a limited account to the next and from this provider to another within a
request; a 503 and a 529 with nobody behind them end the request with the stub's own answer, while a setting the stub cannot read, a refused claim or a deactivation makes the next entry serve. A
stream whose token is cancelled before its last event ends in the failure "connector-stub's stream was cancelled before
its end"; a deactivation leaves it whole.

## Settings

| setting | default | does |
| --- | --- | --- |
| `account_selection_strategy` | `hybrid` | `sticky`, `round-robin` or `hybrid`, how `accounts` picks the account |
| `logging` | `true` | the host's log of the plugin |
| `response_text` | the greeting | the canned reply's text |
| `model_count` | 3 | how many models the catalog offers, at least one: `stub-model`, `stub-pro`, `stub-fast`, then `stub-<n>` |
| `latency_ms` | 0 | the wait before a reply, which a cancellation ends |
| `stream_latency_ms` | 0 | the wait before each event of a stream, which a cancellation ends |
| `fail_rate` | 0 | the chance, from 0 to 1, that a request answers the 529 |
| `streaming` | null | null follows the request; true or false forces a stream or a whole reply |
| `rate_limit_account` | empty | the account id the stub answers rate limited, `*` for each account it claims, in turn, empty for none |
| `rate_limit_until` | 0 | when that limit resets, in milliseconds since the Unix epoch; an account it has answered for serves again from then on |

`accounts` keeps the reset an account was reported with and never shortens a cooldown, so clearing the limit, naming
another account or setting an earlier reset does not free an account the limit already answered for: it stays unavailable
until the reset it was reported with, and once the limit no longer runs or no longer names it the stub answers the 503.
To have it serve before that, add another account with the login action or start from a fresh store.

## How it is tested

`forebay-library` with its nested `library`, and weivel's `core`, `standard`, `libffi` and `c`, `naula` and `download`,
are checked out under `siblings/` at the commits `repo.json` pins. The plugin builds as `connector-stub.plugin` on every
platform, the name `plugin.json`'s `entry` gives, and exports `weivel_c_plugin_entry` alone.

- `connector_test` calls the contract over forebay-library's real `accounts`, linked from its objects, in a scratch
  store, with the settings `plugin.json` defaults with each case's own laid over them, and a clock and dice the test
  sets; cancellation runs from a second thread; and routing's `outcome` reads the 429 as a rate limit with its reset
  and the 503 as none.
- `actions_test` calls the `connector-stub:accounts` methods.
- `calls_test` runs the wait alone, on a clock of its own, while the system's time is set back and forward.
- `out_of_memory_test` fails every allocation of the activation, `models`, every kind of `handle` answer and both
  actions, one alone and with every later one: each answers out of memory or what it answers otherwise, leaves nothing
  behind and an empty answer.
- `plugin_test` activates and deactivates the plugin's own entry on a host of the test's: under calls still running,
  under answers and a stream still held, with calls that come after it, and again in the same process.
- `stub_proof_test` runs through the real host on `spisor/library`'s host proof kit: a loader requiring the built stub
  and a test-only C plugin consuming `forebay.connector` (`test/caller_plugin.c`), both in the c-host layer beside the
  built forebay-library, whose contract the host checks the stub's provide against. Each action is one run of
  `spisor-host action`: the stub's `login` and `accounts`, and the caller's `models`, a plain and a streamed `handle`,
  a cancel from another thread during the latency wait and while a stream's `next` waits, and the first of two accounts
  limited: its request answers the 429 and the next is served by the second. A second caller in another language is
  refused, since an action starts one layer alone and only the c layer provides `forebay.connector`; a launch starts both
  and carries the calls between them.

## Start from this template

This repository is a GitHub template: a new connector starts as a copy of it. It is also a test fixture that other
repos run against, so the stub itself keeps every name below; only the copy renames them.

Rename every identifier that says `connector-stub` or `stub`:

- `plugin.json`: `importName`, `id`, `displayName`, `entry`, `services.provides`, the `actions.*.call.service` values,
  the `response_text` default and the `repo` block.
- `repo.json`: `name`, `description`, `topics`. `.github/docs-config.yml`: `description`.
- `CONTENT.md`: all of it, since the README is made from it.
- `CMakeLists.txt`: the project, the targets and the `OUTPUT_NAME`, which must match `entry`.
- `src/plugin.c`: `ACTIONS_SERVICE` and the `PROVIDER_STUB_EXPORT` macro.
- `src/stub_catalog.h`: `STUB_PROVIDER_NAME`, `STUB_DEFAULT_MODEL_ID`; `src/stub_catalog.c`: `NAMED_MODELS` and the
  `stub-<n>` and `Stub <n>` names past them.
- `src/stub_serve.c` and `src/stub_serve.h`: the messages, `STUB_CANCELLED_MESSAGE` and
  `STUB_STREAM_CANCELLED_MESSAGE` among them.
- `src/stub_connector.c`: the names its refusals give the operations, `connector-stub's models`, `connector-stub's handle`
  and `connector-stub's cancel`. `src/stub_calls.h`: `STUB_ENDED_MESSAGE`.
- `src/stub_settings.c`: the `setting of connector-stub` refusal text.
- `src/stub_replies.c`: `CANNED_MESSAGE_ID` (`msg_stub_0001`) and `BLANK_RESPONSE_TEXT`.
- `src/stub_accounts.c`: the `stub-<n>@example.com` account names.
- The `stub_` prefix of every function and type, and the names and expected texts in `test/`.

The fixture knobs exist so other repos can make the stub misbehave on purpose. **Delete them for a real connector**:
`fail_rate`, `latency_ms`, `stream_latency_ms`, `model_count`, `streaming`, `response_text`, `rate_limit_account` and
`rate_limit_until`, in `plugin.json`'s defaults and settings, `src/stub_settings.c`, `src/stub_rate_limit.c` and the
code in `src/stub_serve.c`, `src/stub_catalog.c` and `src/stub_replies.c` that reads them. A real connector replaces the canned replies with calls to its upstream through `http`, and `login` with its own
sign-in.

## License

[![MIT License](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
