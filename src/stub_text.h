#ifndef PROVIDER_STUB_TEXT_H
#define PROVIDER_STUB_TEXT_H

#if defined(__GNUC__) || defined(__clang__)
#define STUB_FORMATS __attribute__((format(printf, 1, 2)))
#else
#define STUB_FORMATS
#endif

/** The formatted text, whole however long it is, freed with spisor_memory_release; NULL out of memory. */
char *stub_text(const char *format, ...) STUB_FORMATS;

#endif
