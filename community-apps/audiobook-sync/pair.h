// SPDX-License-Identifier: MIT
#pragma once
#include "shelf.h"
#include "vendor/qrcodegen.h"
typedef struct {
    bool key_only;
    atomic_bool ready, stop, done;
    char host[32], pin[7], fingerprint[65];
    uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(4)];
    Credentials input;
    const char *error;
} Pair;
void *serve_phone(void *data);
bool accept_form(Credentials *input, char *body, const char *pin);
