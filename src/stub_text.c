#include "stub_text.h"

#include <stdarg.h>
#include <stdio.h>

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
