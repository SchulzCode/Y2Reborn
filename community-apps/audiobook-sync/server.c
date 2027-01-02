// SPDX-License-Identifier: MIT
#include "service.h"
#include <arpa/inet.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The UI owns its own snapshot. Only workers take this lock. A concurrent
// 401 must reuse a rotated token instead of spending the refresh token twice.
static pthread_mutex_t rotation = PTHREAD_MUTEX_INITIALIZER;
static Account session;

void snapshot(App *a) {
    pthread_mutex_lock(&rotation);
    a->account = session;
    pthread_mutex_unlock(&rotation);
}

bool valid_id(const char *id) {
    return *id && strlen(id) <= 100 &&
           !id[strspn(id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")];
}

const Service *service(const App *a) {
    if (!strcmp(a->account.service, audiobookshelf.id))
        return &audiobookshelf;
    if (!strcmp(a->account.service, bookorbit.id))
        return &bookorbit;
    return NULL;
}

static bool private_ip(const char *host) {
    char ip[16];
    size_t n = strcspn(host, ":/");
    if (!n || n >= sizeof(ip))
        return false;
    memcpy(ip, host, n);
    ip[n] = 0;
    struct in_addr addr;
    if (inet_pton(AF_INET, ip, &addr) != 1)
        return false;
    uint32_t v = ntohl(addr.s_addr);
    return (v >> 24) == 10 || (v >> 20) == 0xac1 || (v >> 16) == 0xc0a8;
}

static bool valid_url(const char *url) {
    if (strpbrk(url, "@?# \\\t\r\n"))
        return false;
    if (!strncmp(url, "https://", 8))
        return url[8] && url[8] != '/' && url[8] != ':';
    if (strncmp(url, "http://", 7) || !private_ip(url + 7))
        return false;
    const char *p = url + 7 + strcspn(url + 7, ":/");
    if (*p == ':') {
        p++;
        size_t n = strspn(p, "0123456789");
        if (!n || n > 5 || atoi(p) < 1 || atoi(p) > 65535)
            return false;
        p += n;
    }
    return !*p || *p == '/';
}

bool server_address(char *out, size_t capacity, const char *input) {
    const char *prefix = strstr(input, "://") ? "" : private_ip(input) ? "http://" : "https://";
    int n = snprintf(out, capacity, "%s%s", prefix, input);
    if (n < 0 || (size_t)n >= capacity)
        return false;
    while (n && out[n - 1] == '/')
        out[--n] = 0;
    return valid_url(out);
}

bool valid_key(const char *key) {
    return *key && strlen(key) < sizeof(((Account *)0)->token) && !strpbrk(key, "\r\n ");
}

void restore(App *a) {
    size_t size = 0;
    char *bytes = y2_load(a->p, "account-v2", &size);
    if (bytes && size == sizeof(Account)) {
        Account copy;
        memcpy(&copy, bytes, size);
        copy.url[sizeof(copy.url) - 1] = copy.storage[sizeof(copy.storage) - 1] = 0;
        copy.token[sizeof(copy.token) - 1] = copy.refresh[sizeof(copy.refresh) - 1] = 0;
        copy.service[sizeof(copy.service) - 1] = 0;
        if ((!strcmp(copy.service, audiobookshelf.id) ||
             (!strcmp(copy.service, bookorbit.id) && !*copy.refresh)) &&
            valid_url(copy.url) && valid_key(copy.token) && (!*copy.refresh || valid_key(copy.refresh)))
            a->account = copy;
        if (!strcmp(copy.storage, "internal") || !strcmp(copy.storage, "sd"))
            memcpy(a->account.storage, copy.storage, sizeof(copy.storage));
        else
            *a->account.storage = 0;
        explicit_bzero(&copy, sizeof(copy));
    }
    if (bytes)
        explicit_bzero(bytes, size);
    free(bytes);
    if (!*a->account.storage)
        memcpy(a->account.storage, "internal", sizeof("internal"));
    session = a->account;
}

static void save(App *a) {
    if (y2_save(a->p, "account-v2", &a->account, sizeof(Account)))
        a->error = "Could not save changes. Check free space on the player.";
    else
        session = a->account;
}

void persist(App *a) {
    pthread_mutex_lock(&rotation);
    if (*session.token) {
        memcpy(a->account.token, session.token, sizeof(session.token));
        memcpy(a->account.refresh, session.refresh, sizeof(session.refresh));
    }
    save(a);
    pthread_mutex_unlock(&rotation);
}

void forget(App *a) {
    snapshot(a);
    const Service *provider = service(a);
    Account old = a->account;
    explicit_bzero(&a->account, sizeof(a->account));
    pthread_mutex_lock(&rotation);
    save(a);
    pthread_mutex_unlock(&rotation);
    if (a->error)
        a->account = old;
    else {
        memcpy(a->account.storage, "internal", sizeof("internal"));
        discard_resume(a->p);
        if (*old.refresh && provider && provider->logout)
            provider->logout(a, &old);
    }
    explicit_bzero(&old, sizeof(old));
}

y2_json *request(App *a, const char *route, const y2_ask *ask, int *status) {
    char url[1600], *body = NULL;
    if (snprintf(url, sizeof(url), "%s%s", a->account.url, route) >= (int)sizeof(url)) {
        a->error = "Address too long.";
        return NULL;
    }
    *status = y2_request(a->p, url, ask, &body, NULL);
    y2_json *result = *status == 200 && body ? y2_json_read(body) : NULL;
    if (body)
        explicit_bzero(body, strlen(body));
    free(body);
    if (!result) {
        if (*status == 401 || *status == 403)
            a->error = "Access denied. Check the account or sign in again.";
        else if (*status < 0)
            a->error = "Check Wi-Fi, the address and TLS certificate.";
        else
            a->error = "Check the server address including any server path.";
    }
    return result;
}

// Encode the printable keyboard input for JSON, including quotes and backslashes.
char *quote(char *out, const char *text) {
    *out++ = '"';
    for (; *text; text++) {
        if (*text == '"' || *text == '\\')
            *out++ = '\\';
        *out++ = *text;
    }
    *out++ = '"';
    *out = 0;
    return out;
}

bool refresh_session(App *a) {
    if (!service(a) || !service(a)->refresh || !*a->account.refresh)
        return false;
    const Service *provider = service(a);
    pthread_mutex_lock(&rotation);
    bool ok = *session.token && !strcmp(a->account.url, session.url) &&
              !strcmp(a->account.service, session.service);
    if (ok && strcmp(a->account.token, session.token))
        a->account = session;
    else if (ok) {
        ok = provider->refresh(a);
        if (ok)
            save(a);
    }
    pthread_mutex_unlock(&rotation);
    return ok && !a->error;
}

y2_json *api(App *a, const char *route, const char *body) {
    const Service *provider = service(a);
    if (!provider) {
        a->error = "Unknown service.";
        return NULL;
    }
    for (int attempt = 0; attempt < 2; attempt++) {
        char auth[4140];
        snprintf(auth, sizeof(auth), "Authorization: Bearer %s", a->account.token);
        const char *headers[] = {auth, body ? "Content-Type: application/json" : NULL, NULL};
        int status = 0;
        y2_json *reply = request(
            a, route, &(y2_ask){.headers = headers, .data = body, .size = body ? strlen(body) : 0},
            &status);
        if (status != 401 || attempt || !provider->refresh || !*a->account.refresh)
            return reply;
        a->error = NULL;
        if (!(a->authenticating ? provider->refresh(a) : refresh_session(a))) {
            if (!a->error)
                a->error = "Sign in again.";
            return NULL;
        }
    }
    return NULL;
}

void label(char *out, const char *text) {
    size_t n = strnlen(text, 191);
    while (n && ((unsigned char)text[n] & 192U) == 128U)
        n--;
    memcpy(out, text, n);
    out[n] = 0;
}

y2_json *fetch_parts(App *a, PartSource source, const y2_json **items) {
    char route[160];
    snprintf(route, sizeof(route), "%s%s%s", source.prefix, a->book.id, source.suffix);
    y2_json *response = api(a, route, NULL);
    if (!response)
        return NULL;
    if (strcmp(y2_json_text(response, source.id_key), a->book.id)) {
        a->error = source.mismatch;
        y2_json_free(response);
        return NULL;
    }
    const y2_json *list = y2_json_at(response, source.list_key);
    int n = 0;
    for (const y2_json *p = y2_json_first(list); p; p = y2_json_next(p))
        n++;
    if (!n) {
        a->error = "No downloadable audio.";
        y2_json_free(response);
        return NULL;
    }
    a->parts = calloc((size_t)n, sizeof(Part));
    if (!a->parts) {
        a->error = "Out of memory.";
        y2_json_free(response);
        return NULL;
    }
    *items = list;
    return response;
}

void list_libraries(App *a) {
    if (!a->authenticating)
        snapshot(a);
    a->libraries = calloc(1, sizeof(Libraries));
    if (!a->libraries)
        a->error = "Out of memory.";
    else if (service(a))
        service(a)->libraries(a);
    else
        a->error = "Unknown service.";
}

void list_books(App *a) {
    snapshot(a);
    a->books = calloc(1, sizeof(Books));
    if (!a->books)
        a->error = "Out of memory.";
    else if (service(a))
        service(a)->books(a);
    else
        a->error = "Unknown service.";
}

void load_book(App *a) {
    snapshot(a);
    a->length = 0;
    if (service(a))
        service(a)->parts(a);
    else
        a->error = "Unknown service.";
    if (!a->error && !a->length)
        a->error = "No downloadable audio.";
}

void authenticate(App *a) {
    const Service *provider = service(a);
    const Credentials *c = a->credentials;
    if (!provider || !valid_url(a->account.url)) {
        a->error = "Invalid server.";
        return;
    }
    if (c->key)
        memcpy(a->account.token, c->secret, sizeof(c->secret));
    else if (!provider->login) {
        a->error = "Use an API key for this service.";
        return;
    } else if (!provider->login(a, c))
        return;
    if (!valid_key(a->account.token)) {
        a->error = "Enter a valid API key.";
        return;
    }
    a->authenticating = true;
    list_libraries(a);
    a->authenticating = false;
    free(a->libraries);
    a->libraries = NULL;
    if (!a->error)
        persist(a);
}
