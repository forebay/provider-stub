#include "stub_text.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "spisor/allocation.h"

char *stub_text(const char *format, ...) {
    va_list measured;
    va_list written;
    va_start(measured, format);
    va_copy(written, measured);
    int length = vsnprintf(NULL, 0, format, measured);
    va_end(measured);
    char *text = length < 0 ? NULL : spisor_memory_allocate((size_t)length + 1);
    if (text != NULL) {
        vsnprintf(text, (size_t)length + 1, format, written);
    }
    va_end(written);
    return text;
}

static char plain(char character) {
    unsigned char byte = (unsigned char)character;
    return byte > '~' + 1 ? '?' : byte < ' ' || byte == '~' + 1 ? ' ' : character;
}

char *stub_line(const char *text) {
    size_t length = strlen(text);
    length = length > STUB_LONGEST_LINE ? STUB_LONGEST_LINE : length;
    char *line = spisor_memory_allocate(length + 1);
    if (line == NULL) {
        return NULL;
    }
    for (size_t index = 0; index < length; index++) {
        line[index] = plain(text[index]);
    }
    line[length] = '\0';
    return line;
}
