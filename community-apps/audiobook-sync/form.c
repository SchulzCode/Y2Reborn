// SPDX-License-Identifier: MIT
#include "pair.h"
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool decode(char *out, size_t capacity, const char *text) {
    while (*text) {
        unsigned char c = (unsigned char)*text++;
        if (c == '+')
            c = ' ';
        else if (c == '%') {
            if (!isxdigit((unsigned char)text[0]) || !isxdigit((unsigned char)text[1]))
                return false;
            char hex[] = {text[0], text[1], 0};
            c = (unsigned char)strtoul(hex, NULL, 16);
            text += 2;
        }
        if (capacity <= 1 || c < 32 || c == 127)
            return false;
        *out++ = (char)c;
        capacity--;
    }
    *out = 0;
    return true;
}

bool accept_form(Credentials *input, char *body, const char *pin) {
    char *method = NULL, *code = NULL, *address = NULL, *user = NULL, *password = NULL, *key = NULL;
    struct Field {
        const char *name;
        char **value;
    };
    const struct Field fields[] = {{"method", &method}, {"pin", &code},          {"server", &address},
                                   {"username", &user}, {"password", &password}, {"key", &key}};
    while (body) {
        char *field = strsep(&body, "&");
        char *name = strsep(&field, "=");
        if (!field || !*field)
            return false;
        bool found = false;
        for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
            if (strcmp(name, fields[i].name))
                continue;
            if (*fields[i].value)
                return false;
            *fields[i].value = field;
            found = true;
        }
        if (!found)
            return false;
    }
    if (!method || !code || strlen(code) != 6 || memcmp(code, pin, 6) || !address)
        return false;
    explicit_bzero(input, sizeof(*input));
    input->key = !strcmp(method, "key");
    if (input->key ? (!key || user || password)
                   : (strcmp(method, "password") || key || !password || !user))
        return false;
    return decode(input->address, sizeof(input->address), address) && *input->address &&
           (input->key || decode(input->user, sizeof(input->user), user)) &&
           decode(input->secret, sizeof(input->secret), input->key ? key : password);
}

static void show_pair(App *a, const Pair *pair) {
    y2_program *p = a->p;
    heading(p, "Scan with phone", "Back to cancel");
    int size = qrcodegen_getSize(pair->qr);
    int cell = 176 / (size + 8);
    y2_fill(p, 16, 57, (size + 8) * cell, (size + 8) * cell, 0xffffff);
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++)
            if (qrcodegen_getModule(pair->qr, x, y))
                y2_fill(p, 16 + (x + 4) * cell, 57 + (y + 4) * cell, cell, cell, 0);
    y2_text_sized(p, 210, 65, "Pairing code", y2_style.text, Y2_SMALL);
    y2_fill(p, 208, 101, 256, 72, 0x1c2c42);
    for (int i = 0; i < 6; i++) {
        char digit[] = {pair->pin[i], 0};
        int mid = 233 + 38 * i + (i >= 3 ? 16 : 0);
        y2_text_sized(p, mid - y2_text_width(digit, Y2_LARGE) / 2, 137 - y2_line_height(Y2_LARGE) / 2,
                      digit, y2_style.accent, Y2_LARGE);
    }
    y2_text_sized(p, 210, 185, "Expires in 15 minutes", y2_style.dim, Y2_SMALL);
    char url[48];
    snprintf(url, sizeof(url), "https://%s", pair->host);
    y2_text_sized(p, 16, 235, url, y2_style.text, Y2_SMALL);
    y2_text_sized(p, 16, 265, "Check certificate SHA-256 before login", y2_style.accent, Y2_SMALL);
    for (int i = 0; i < 4; i++) {
        char group[17] = {0};
        memcpy(group, pair->fingerprint + 16 * i, 16);
        y2_text_sized(p, 16 + 232 * (i % 2), 294 + 28 * (i / 2), group, y2_style.text, Y2_SMALL);
    }
}

bool phone_setup(App *a, Credentials *input) {
    Pair pair = {.key_only = !service(a)->login};
    pthread_t thread;
    if (pthread_create(&thread, NULL, serve_phone, &pair))
        return false;
    y2_keep_awake(a->p, true);
    y2_working(a->p, "Starting secure setup", -1);
    bool drawn = false;
    while (!atomic_load(&pair.done)) {
        if (!drawn && y2_lit(a->p) && atomic_load(&pair.ready)) {
            show_pair(a, &pair);
            y2_present(a->p);
            drawn = true;
        }
        y2_event event = y2_wait(a->p, 60);
        if (event.kind == Y2_REDRAW)
            drawn = false;
        if (event.kind == Y2_END)
            a->end = true;
        if (a->end || (event.kind == Y2_RELEASED && event.button == Y2_BACK)) {
            atomic_store(&pair.stop, true);
            break;
        }
    }
    pthread_join(thread, NULL);
    y2_keep_awake(a->p, false);
    bool ok = !atomic_load(&pair.stop) && !pair.error;
    if (ok)
        *input = pair.input;
    else if (pair.error && !atomic_load(&pair.stop))
        a->end = y2_message(a->p, "Phone setup", pair.error) == Y2_MUST_END;
    explicit_bzero(&pair, sizeof(pair));
    return ok;
}
