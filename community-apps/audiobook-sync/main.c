// SPDX-License-Identifier: MIT
#include "shelf.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int answer(App *a, int choice) {
    if (choice == Y2_MUST_END)
        a->end = true;
    return choice;
}

static void message(App *a, const char *title, const char *text) {
    if (!a->end)
        answer(a, y2_message(a->p, title, text));
}

typedef struct {
    App *app;
    void (*task)(App *);
} Job;
static void *work(void *data) {
    Job *job = data;
    job->task(job->app);
    atomic_store(&job->app->done, true);
    return NULL;
}

// Only the input thread touches the display. Read task results after joining.
static bool run(App *a, void (*task)(App *), const char *label) {
    Job job = {a, task};
    pthread_t thread;
    a->error = NULL;
    atomic_store(&a->cancel, false);
    atomic_store(&a->done, false);
    if (pthread_create(&thread, NULL, work, &job)) {
        message(a, "Unavailable", "Cannot start worker. Reopen the app.");
        return false;
    }
    bool shown = false;
    while (!atomic_load(&a->done)) {
        if (!shown && y2_lit(a->p)) {
            y2_working(a->p, label, -1);
            shown = true;
        }
        y2_event e = y2_wait(a->p, 40);
        if (e.kind == Y2_REDRAW)
            shown = false;
        if (e.kind == Y2_END)
            a->end = true;
        if (a->end) {
            atomic_store(&a->cancel, true);
            break;
        }
    }
    pthread_join(thread, NULL);
    if (a->error)
        message(a, "Audiobook Sync", a->error);
    return !a->end && !a->error;
}

static void choose(App *a) {
    if (pending()) {
        message(a, "Storage", "Finish downloads before changing storage.");
        return;
    }
    if (!run(a, locations, "Checking storage"))
        return;
    char notes[2][40];
    y2_item items[2];
    int start = 0;
    for (int i = 0; i < a->count; i++) {
        y2_storage *s = &a->places[i];
        char size[24];
        y2_size_text(s->free, size, sizeof(size));
        snprintf(notes[i], sizeof(notes[i]), "%s free", size);
        items[i] = (y2_item){s->name, s->problem ? "Unavailable" : notes[i]};
        if (!strcmp(s->id, a->account.storage))
            start = i;
    }
    int at = answer(a, menu(a->p, "Save books to", items, a->count, start));
    if (at < 0)
        return;
    if (a->places[at].problem) {
        message(a, "Storage", a->places[at].problem);
        return;
    }
    if (!strcmp(a->account.storage, a->places[at].id))
        return;
    char previous[sizeof(a->account.storage)];
    memcpy(previous, a->account.storage, sizeof(previous));
    snprintf(a->account.storage, sizeof(a->account.storage), "%s", a->places[at].id);
    if (run(a, persist, "Saving choice"))
        clear_history();
    else
        memcpy(a->account.storage, previous, sizeof(previous));
}

static bool credentials(App *a, Credentials *c) {
    const y2_item methods[] = {
        {"Username and password", NULL}, {"API key", NULL}, {"Connect with phone", "QR"}};
    if (!service(a))
        return false;
    int first = service(a)->login ? 0 : 1;
    int method = answer(a, menu(a->p, service(a)->name, methods + first, 3 - first, 0));
    if (method < 0)
        return false;
    method += first;
    if (method == 2)
        return phone_setup(a, c);
    c->key = method == 1;
    if (answer(a, y2_enter_text(a->p, "Server address", c->address, sizeof(c->address))) < 0)
        return false;
    if (!c->key &&
        (answer(a, y2_enter_text(a->p, "Username", c->user, sizeof(c->user))) < 0 || !*c->user))
        return false;
    return answer(a, enter_secret(a->p, c->key ? "API key" : "Password", c->secret,
                                  sizeof(c->secret))) >= 0 &&
           *c->secret;
}

static void connect_server(App *a) {
    Credentials c = {0};
    const Service *choices[] = {&audiobookshelf, &bookorbit};
    const y2_item services[] = {{choices[0]->name, "Password or API key"},
                                {choices[1]->name, "API key"}};
    int at = answer(a, menu(a->p, "Choose service", services, 2, 0));
    if (at < 0)
        return;
    snprintf(a->account.service, sizeof(a->account.service), "%s", choices[at]->id);
    if (!credentials(a, &c))
        goto clear;
    if (!server_address(a->account.url, sizeof(a->account.url), c.address)) {
        message(a, "Server", "Use HTTPS or a private IPv4 address for HTTP.");
        goto clear;
    }
    if (!strncmp(a->account.url, "http://", 7)) {
        char warning[128], host[24];
        snprintf(host, sizeof(host), "%.23s", a->account.url + 7);
        host[strcspn(host, "/")] = 0;
        snprintf(warning, sizeof(warning), "%s\nLogin sent unencrypted. Use only on trusted Wi-Fi.",
                 host);
        if (answer(a, y2_confirm(a->p, "Insecure HTTP", warning, "Use HTTP")) != 1)
            goto clear;
    }
    a->credentials = &c;
    bool ok = run(a, authenticate, "Checking account");
    a->credentials = NULL;
    if (ok) {
        explicit_bzero(&c, sizeof(c));
        return;
    }
clear:
    explicit_bzero(a->account.token, sizeof(a->account.token));
    explicit_bzero(a->account.refresh, sizeof(a->account.refresh));
    explicit_bzero(a->account.url, sizeof(a->account.url));
    explicit_bzero(a->account.service, sizeof(a->account.service));
    explicit_bzero(&c, sizeof(c));
}

static void inspect_book(App *a) {
    load_book(a);
    if (!a->error && !atomic_load(&a->cancel) && !pending() && state_for(a->book.id) == ABSENT)
        check_book(a);
}

static void book(App *a, const Book *selected) {
    a->book = *selected;
    a->downloaded = false;
    a->summary = calloc(1, sizeof(Summary));
    if (run(a, inspect_book, "Loading book") && details(a) && !enqueue(selected->id, a->book.title))
        message(a, "Queue", "Already queued or queue full.");
    free(a->summary);
    a->summary = NULL;
    free(a->parts);
    a->parts = NULL;
}

static bool browse_page(App *a, Books *list, const char *title, char *query, size_t capacity,
                        int *page) {
    y2_item rows[53] = {{*query ? "Clear search" : "Search", NULL}};
    const Book *entries[51];
    int count = 1;
    for (int i = 0; i < list->count; i++) {
        Book *b = &list->items[i];
        entries[count] = b;
        rows[count++] = (y2_item){b->title, b->author};
    }
    int last = count, next = -1;
    if (last > 1 && list->more && *page < INT32_MAX) {
        next = count;
        rows[count++].label = "Next page";
    }
    if (*page > 0)
        rows[count++].label = "Previous page";
    if (last == 1)
        message(a, "Books", "No books found.");
    int at = last > 1 ? 1 : 0;
    while (!a->end) {
        at = answer(a, book_rows(a, title, rows, entries, count, last, at));
        if (at < 0)
            break;
        if (at == 0) {
            if (*query || answer(a, y2_enter_text(a->p, "Search books", query, capacity)) < 0)
                *query = 0;
            *page = 0;
            break;
        }
        if (at >= last) {
            *page += at == next ? 1 : -1;
            break;
        }
        book(a, &list->items[at - 1]);
    }
    return at >= 0;
}

static void books(App *a, const char *library, const char *title) {
    if (!valid_id(library)) {
        message(a, "Library", "Invalid library ID.");
        return;
    }
    int page = 0;
    char query[128] = "";
    while (!a->end) {
        a->page = page;
        a->library = library;
        a->query = query;
        bool ok = run(a, list_books, "Loading books");
        Books *list = a->books;
        a->books = NULL;
        if (!ok) {
            free(list);
            return;
        }
        bool more = browse_page(a, list, title, query, sizeof(query), &page);
        free(list);
        if (!more)
            return;
    }
}

static void browse(App *a) {
    bool ok = run(a, list_libraries, "Loading libraries");
    Libraries *list = a->libraries;
    a->libraries = NULL;
    if (!ok) {
        free(list);
        return;
    }
    y2_item rows[128];
    int count = list->count, at = 0;
    for (int i = 0; i < count; i++)
        rows[i] = (y2_item){list->items[i].name, NULL};
    if (!count)
        message(a, "Libraries", "No book libraries available.");
    while (count && !a->end) {
        at = answer(a, menu(a->p, "Book libraries", rows, count, at));
        if (at < 0)
            break;
        books(a, list->items[at].id, rows[at].label);
    }
    free(list);
}

static int home_menu(App *a, bool known, int at) {
    const char *target = !strcmp(a->account.storage, "sd") ? "SD card" : "Internal";
    y2_item rows[] = {{known ? "Browse libraries" : "Sign in",
                       known ? service(a)->name : "Connect your audiobook server"},
                      {"Save books to", target},
                      {"Offline listening", known ? NULL : "How to listen in Reborn"},
                      {"Download queue", pending() ? "Active" : NULL},
                      {"Forget account", NULL}};
    return answer(a, menu(a->p, "Audiobook Sync", rows, known ? 5 : 3, at));
}

static bool sign_out(App *a) {
    if (pending()) {
        message(a, "Downloads", "Finish downloads before signing out.");
        return false;
    }
    if (answer(a, y2_confirm(a->p, "Forget account", "Clear credentials on this player? Downloads stay.",
                             "Forget")) == 1) {
        art_reset();
        clear_history();
        run(a, forget, "Signing out");
        return true;
    }
    return false;
}

int main(void) {
    App a = {.p = y2_open()};
    if (!a.p)
        return 1;
    y2_style = (y2_look){0x0c1522, 0xfffbf2, 0xbacbdf, 0xffc47e, 0x201709};
    if (!queue_start(a.p)) {
        y2_close(a.p);
        return 1;
    }
    if (!art_start(a.p)) {
        queue_stop();
        y2_close(a.p);
        return 1;
    }
    run(&a, restore, "Opening Audiobook Sync");
    for (int at = 0; !a.end;) {
        bool known = *a.account.token != 0;
        at = home_menu(&a, known, at);
        if (at == Y2_WENT_BACK && pending()) {
            queue_page(&a);
            at = 0;
            continue;
        }
        if (at < 0)
            break;
        if (at == 0) {
            if (known)
                browse(&a);
            else
                connect_server(&a);
        }
        if (at == 1)
            choose(&a);
        if (at == 2)
            message(&a, "Offline listening",
                    "Choose a book and add it to the queue. Keep browsing while it downloads. Press "
                    "Play for the queue. Back stops the active book. Play returns to browsing.\n\nExit "
                    "before removing the SD card. Listen in Reborn.");
        if (at == 3)
            queue_page(&a);
        if (at == 4 && sign_out(&a))
            at = 0;
    }
    queue_stop();
    art_stop();
    explicit_bzero(&a.account, sizeof(a.account));
    y2_close(a.p);
    return 0;
}
