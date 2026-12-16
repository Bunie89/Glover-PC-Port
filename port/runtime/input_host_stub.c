/*
 * Host input backend fallback when SDL3 is not available at build time.
 */
#include <stdio.h>

#include "port_input.h"

static char sHostError[256];

int portInputHostInit(const char *config_path) {
    (void)config_path;
    snprintf(sHostError, sizeof(sHostError),
             "SDL3 host input backend is not available in this build");
    return 0;
}

void portInputHostSetRightStickCamera(int enabled) { (void)enabled; }
void portInputHostRefreshConfig(const PortInputConfig *config) {
    (void)config;
}
int portInputHostBeginCapture(int kind, int action) {
    (void)kind;
    (void)action;
    return 0;
}
void portInputHostCancelCapture(void) {}
int portInputHostCaptureActive(void) { return 0; }
int portInputHostTakeCapture(char *name, size_t cap, int *kind, int *action) {
    (void)name;
    (void)cap;
    (void)kind;
    (void)action;
    return 0;
}

void portInputHostShutdown(void) {
    portInputSetHostSource(NULL, NULL);
    sHostError[0] = '\0';
}

const char *portInputHostError(void) {
    return sHostError;
}
