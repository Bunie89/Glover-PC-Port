#include "glover_port.h"

#include <stdarg.h>
#include <stdio.h>

void gp_error_clear(gp_error *err) {
    if (err != NULL) {
        err->message[0] = '\0';
    }
}

void gp_error_set(gp_error *err, const char *fmt, ...) {
    va_list args;

    if (err == NULL) {
        return;
    }
    va_start(args, fmt);
    vsnprintf(err->message, sizeof(err->message), fmt, args);
    va_end(args);
    err->message[sizeof(err->message) - 1] = '\0';
}
