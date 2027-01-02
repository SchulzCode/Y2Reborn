// SPDX-License-Identifier: MIT
#include "service.h"
static bool tokens(App *a, const char *login) {
    char refresh[4140];
    snprintf(refresh, sizeof(refresh), "x-refresh-token: %s", a->account.refresh);
    const char *headers[] = {"Content-Type: application/json", login ? "x-return-tokens: true" : refresh,
                             NULL};
    y2_ask ask = {
        .method = "POST", .headers = headers, .data = login, .size = login ? strlen(login) : 0};
    int status = 0;
    y2_json *reply = request(a, login ? "/login" : "/auth/refresh", &ask, &status);
    if (!reply)
        return false;
    const char *access = y2_json_text(reply, "user.accessToken");
    const char *next = y2_json_text(reply, "user.refreshToken");
    if (!valid_key(access) || !valid_key(next))
        a->error = "Missing session tokens. Try an API key.";
    else {
        explicit_bzero(a->account.token, sizeof(a->account.token));
        explicit_bzero(a->account.refresh, sizeof(a->account.refresh));
        memcpy(a->account.token, access, strlen(access) + 1);
        memcpy(a->account.refresh, next, strlen(next) + 1);
    }
    y2_json_free(reply);
    return !a->error;
}

static void logout(App *a, const Account *old) {
    char header[4140], url[360], *body = NULL;
    snprintf(header, sizeof(header), "x-refresh-token: %s", old->refresh);
    snprintf(url, sizeof(url), "%s/logout", old->url);
    const char *headers[] = {header, NULL};
    int status = y2_request(a->p, url, &(y2_ask){.method = "POST", .headers = headers}, &body, NULL);
    if (status < 200 || status >= 300)
        a->error = "Forgot account locally. Server sign-out failed.";
    free(body);
}

static bool refresh(App *a) {
    return tokens(a, NULL);
}
static bool login(App *a, const Credentials *c) {
    char body[2 * (sizeof(c->user) + sizeof(c->secret)) + 64];
    static const char start[] = "{\"username\":", separator[] = ",\"password\":";
    memcpy(body, start, sizeof(start));
    char *end = quote(body + sizeof(start) - 1, c->user);
    memcpy(end, separator, sizeof(separator));
    *quote(end + sizeof(separator) - 1, c->secret) = '}';

    bool ok = tokens(a, body);
    explicit_bzero(body, sizeof(body));
    return ok;
}
static void libraries(App *a) {
    y2_json *r = api(a, "/api/libraries", NULL);
    if (!r)
        return;
    const y2_json *list = y2_json_at(r, "libraries");
    if (!list)
        a->error = "No library list returned.";
    Libraries *out = a->libraries;
    for (const y2_json *l = y2_json_first(list); l && out->count < 128; l = y2_json_next(l)) {
        const char *id = y2_json_text(l, "id");
        if (strcmp(y2_json_text(l, "mediaType"), "book") || !valid_id(id))
            continue;
        Library *lib = &out->items[out->count++];
        memcpy(lib->id, id, strlen(id) + 1);
        label(lib->name, y2_json_text(l, "name"));
    }
    y2_json_free(r);
}

static void metadata(Book *b, const y2_json *item) {
    label(b->title, y2_json_text(item, "media.metadata.title"));
    const char *author = y2_json_text(item, "media.metadata.authorName");
    if (!*author)
        author = y2_json_text(y2_json_first(y2_json_at(item, "media.metadata.authors")), "name");
    label(b->author, author);
    const char *voice = y2_json_text(item, "media.metadata.narratorName");
    if (!*voice)
        voice = y2_json_text(y2_json_first(y2_json_at(item, "media.metadata.narrators")), NULL);
    if (*voice)
        label(b->narrator, voice);
    int64_t seconds = y2_json_number(item, "media.duration");
    if (seconds > 0 && seconds <= INT32_MAX) {
        int minutes = (int)((seconds + 59) / 60);
        if (minutes >= 60)
            snprintf(b->duration, sizeof(b->duration), "%dh %02dm", minutes / 60, minutes % 60);
        else
            snprintf(b->duration, sizeof(b->duration), "%d min", minutes);
    }
}

static void books(App *a) {
    char route[640];
    bool search = *a->query != 0;
    if (search) {
        char *coded = y2_url_text(a->query);
        if (!coded) {
            a->error = "Out of memory.";
            return;
        }
        snprintf(route, sizeof(route), "/api/libraries/%.100s/search?q=%.381s", a->library, coded);
        free(coded);
    } else
        snprintf(route, sizeof(route),
                 "/api/libraries/%.100s/items?limit=50&page=%d&sort=media.metadata.title", a->library,
                 a->page);
    y2_json *r = api(a, route, NULL);
    Books *out = a->books;
    const y2_json *list = y2_json_at(r, search ? "book" : "results");
    for (const y2_json *row = y2_json_first(list); row && out->count < 50; row = y2_json_next(row)) {
        const y2_json *item = search ? y2_json_at(row, "libraryItem") : row;
        const char *id = y2_json_text(item, "id");
        if (!valid_id(id))
            continue;
        Book *b = &out->items[out->count++];
        memcpy(b->id, id, strlen(id) + 1);
        metadata(b, item);
    }
    out->more = !search && (a->page + 1LL) * 50 < y2_json_number(r, "total");
    y2_json_free(r);
}

static void parts(App *a) {
    const y2_json *list = NULL;
    const PartSource source = {"/api/items/", "?expanded=1", "id", "media.audioFiles",
                               "Unexpected book."};
    y2_json *r = fetch_parts(a, source, &list);
    if (!r)
        return;
    metadata(&a->book, r);
    if (a->summary)
        read_summary(a->summary, y2_json_at(r, "media.metadata"));
    for (const y2_json *f = y2_json_first(list); f; f = y2_json_next(f)) {
        if (y2_json_number(f, "exclude"))
            continue;
        Part *p = &a->parts[a->length++];
        const char *id = y2_json_text(f, "ino"),
                   *dot = strrchr(y2_json_text(f, "metadata.filename"), '.');
        p->index = y2_json_number(f, "index");
        p->size = y2_json_number(f, "metadata.size");
        label(p->revision, y2_json_text(f, "metadata.mtimeMs"));
        if (!valid_id(id) || !dot || strlen(dot + 1) >= sizeof(p->ext) || !y2_json_at(f, "index") ||
            p->size <= 0) {
            a->error = "Incomplete audio details.";
            break;
        }
        memcpy(p->id, id, strlen(id) + 1);
        memcpy(p->ext, dot + 1, strlen(dot));
        label(p->title, y2_json_text(f, "metaTags.tagTitle"));
    }
    y2_json_free(r);
}

static bool part_url(const App *a, const Part *p, char *url, size_t n) {
    return (size_t)snprintf(url, n, "%s/api/items/%s/file/%s/download", a->account.url, a->book.id,
                            p->id) < n;
}
static bool cover_url(const App *a, const char *id, char *url, size_t n) {
    return (size_t)snprintf(url, n, "%s/api/items/%s/cover?format=jpeg&width=384", a->account.url, id) <
           n;
}
const Service audiobookshelf = {.id = "audiobookshelf",
                                .name = "Audiobookshelf",
                                .login = login,
                                .refresh = refresh,
                                .logout = logout,
                                .libraries = libraries,
                                .books = books,
                                .parts = parts,
                                .part_url = part_url,
                                .cover_url = cover_url};
