// SPDX-License-Identifier: MIT
#pragma once
#include "shelf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
y2_json *request(App *a, const char *route, const y2_ask *ask, int *status);
y2_json *api(App *a, const char *route, const char *body);
bool valid_key(const char *key);
char *quote(char *out, const char *text);
typedef struct {
    const char *prefix, *suffix, *id_key, *list_key, *mismatch;
} PartSource;

// Caller owns the response. The items array borrows from it.
y2_json *fetch_parts(App *a, PartSource source, const y2_json **items);
void label(char *out, const char *text);
