#ifndef UTIL_H
#define UTIL_H
#include <stdbool.h>
#include <stddef.h>
/* Bytes that grow. */
typedef struct { unsigned char *data; size_t size, room; } bytes;
bool bytes_add(bytes *, const void *, size_t);

/* JSON, read where it lies: the start of a value, or NULL. */
const char *json_key(const char *object, const char *key);
const char *json_item(const char *array, int index);
const char *json_next(const char *item);                    /* the one after it, or NULL */
bool json_text(const char *value, char *to, size_t size);   /* a string, or the characters of a number */
bool json_true(const char *value);
#endif
