#ifndef CONNECTOR_STUB_TEXT_H
#define CONNECTOR_STUB_TEXT_H

#if defined(__GNUC__) || defined(__clang__)
#define STUB_FORMATS __attribute__((format(printf, 1, 2)))
#else
#define STUB_FORMATS
#endif

/** The formatted text, whole however long it is, freed with spisor_memory_release; NULL out of memory. */
char *stub_text(const char *format, ...) STUB_FORMATS;

/** The most bytes of a line for the log. */
#define STUB_LONGEST_LINE 1000

/**
 * `text` as one line for the log, freed with spisor_memory_release: a space for each control character, '?' for each
 * byte past ASCII, and cut to STUB_LONGEST_LINE; NULL out of memory.
 */
char *stub_line(const char *text);

#endif
