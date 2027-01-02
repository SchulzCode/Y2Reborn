// SPDX-License-Identifier: MIT
#include "service.h"

static bool numeric(const char *id) {
    return *id && strlen(id) <= 18 && !id[strspn(id, "0123456789")];
}

static void libraries(App *a) {
    y2_json *r = api(a, "/api/v1/libraries", NULL);
    Libraries *out = a->libraries;
    for (const y2_json *l = y2_json_first(r); l && out->count < 128; l = y2_json_next(l)) {
        const char *id = y2_json_text(l, "id");
        if (!numeric(id))
            continue;
        Library *lib = &out->items[out->count++];
        memcpy(lib->id, id, strlen(id) + 1);
        label(lib->name, y2_json_text(l, "name"));
    }
    if (r && !out->count)
        a->error = "No BookOrbit libraries. Check API key access.";
    y2_json_free(r);
}

static void metadata(Book *b, const y2_json *item) {
    label(b->title, y2_json_text(item, "title"));
    const y2_json *first = y2_json_first(y2_json_at(item, "authors"));
    label(b->author, y2_json_text(first, NULL));
}

static void books(App *a) {
    char route[160], body[768], search[260];
    snprintf(route, sizeof(route), "/api/v1/libraries/%.100s/books", a->library);
    quote(search, a->query);
    snprintf(body, sizeof(body),
             "{\"q\":%s,\"pagination\":{\"page\":%d,\"size\":50},"
             "\"sort\":[{\"field\":\"title\",\"dir\":\"asc\"}],\"collapseSeries\":false,"
             "\"collapseLinked\":false,"
             "\"filter\":{\"type\":\"group\",\"join\":\"AND\",\"rules\":[{\"type\":\"rule\",\"field\":"
             "\"format\","
             "\"operator\":\"includesAny\",\"value\":[\"mp3\",\"m4b\",\"m4a\",\"flac\",\"opus\",\"ogg\","
             "\"aac\",\"wav\"]}]}}",
             search, a->page);
    y2_json *r = api(a, route, body);
    Books *out = a->books;
    for (const y2_json *item = y2_json_first(y2_json_at(r, "items")); item && out->count < 50;
         item = y2_json_next(item)) {
        const char *id = y2_json_text(item, "id");
        if (!numeric(id))
            continue;
        Book *b = &out->items[out->count++];
        memcpy(b->id, id, strlen(id) + 1);
        metadata(b, item);
    }
    out->more = (a->page + 1LL) * 50 < y2_json_number(r, "total");
    y2_json_free(r);
}

static void optional_summary(App *a) {
    char route[160];
    snprintf(route, sizeof(route), "/api/v1/books/%.100s", a->book.id);
    y2_json *item = api(a, route, NULL);
    if (item && !strcmp(y2_json_text(item, "id"), a->book.id))
        read_summary(a->summary, item);
    y2_json_free(item);
    // The manifest is sufficient for downloads even without detail access.
    a->error = NULL;
}

static void parts(App *a) {
    const y2_json *list = NULL;
    const PartSource source = {"/api/v1/audiobooks/", "/manifest", "book.id", "assets",
                               "Unexpected audiobook."};
    y2_json *r = fetch_parts(a, source, &list);
    if (!r)
        return;
    metadata(&a->book, y2_json_at(r, "book"));
    for (const y2_json *f = y2_json_first(list); f; f = y2_json_next(f)) {
        Part *p = &a->parts[a->length++];
        const char *id = y2_json_text(f, "fileId"), *format = y2_json_text(f, "format");
        p->index = a->length;
        p->size = y2_json_number(f, "sizeBytes");
        label(p->revision, y2_json_text(f, "etag"));
        if (!numeric(id) || strlen(format) >= sizeof(p->ext) || p->size < 0) {
            a->error = "Invalid audio manifest.";
            break;
        }
        memcpy(p->id, id, strlen(id) + 1);
        memcpy(p->ext, format, strlen(format) + 1);
    }
    y2_json_free(r);
    if (a->summary && !a->error && !atomic_load(&a->cancel))
        optional_summary(a);
}

static bool part_url(const App *a, const Part *p, char *url, size_t n) {
    return (size_t)snprintf(url, n, "%s/api/v1/books/files/%s/download", a->account.url, p->id) < n;
}
static bool cover_url(const App *a, const char *id, char *url, size_t n) {
    return (size_t)snprintf(url, n, "%s/api/v1/books/%s/cover?medium=audio", a->account.url, id) < n;
}
const Service bookorbit = {.id = "bookorbit",
                           .name = "BookOrbit",
                           .libraries = libraries,
                           .books = books,
                           .parts = parts,
                           .part_url = part_url,
                           .cover_url = cover_url};
