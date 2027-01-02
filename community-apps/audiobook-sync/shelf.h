// SPDX-License-Identifier: MIT
#pragma once
#include "y2json.h"
#include "y2ui.h"
#include <stdatomic.h>

typedef struct {
    char url[320], token[4096], refresh[4096], storage[12], service[24];
} Account;

typedef struct {
    int part, parts;
    bool unknown;
    int64_t total, existing, saved, current, size, started, updated, reused;
} BookProgress;
void publish_progress(BookProgress value);

typedef struct {
    char id[101], title[192], author[192], narrator[192], duration[24];
} Book;
typedef struct {
    char id[101], name[192];
} Library;
typedef struct {
    char id[101], title[192], ext[8];
    int64_t index, size;
    char revision[192];
    bool present;
} Part;
typedef struct {
    Library items[128];
    int count;
} Libraries;
typedef struct {
    Book items[50];
    int count;
    bool more;
} Books;
typedef struct {
    char series[416], text[32768];
    uint16_t starts[32768 + 416];
    int lines, series_lines, top;
} Summary;
void read_summary(Summary *summary, const y2_json *item);
typedef struct {
    y2_program *p;
    Summary *summary;
    Account account;
    const char *error, *library, *query;
    int page;
    Libraries *libraries;
    Books *books;
    Book book;
    Part *parts;
    int length;
    const struct Credentials *credentials;
    y2_storage places[2];
    int count, saved, skipped, failed;
    BookProgress progress;
    atomic_bool cancel, done;
    bool end, authenticating, blocked, downloaded;
} App;

void restore(App *a);
void persist(App *a);
void authenticate(App *a);

void locations(App *a);
void download(App *a);
void check_book(App *a);
bool valid_id(const char *id);
int enter_secret(y2_program *p, const char *title, char *out, size_t capacity);

typedef struct Credentials {
    char address[312], user[128], secret[4096];
    bool key;
} Credentials;
bool phone_setup(App *a, Credentials *input);
typedef enum { ABSENT, WAITING, ACTIVE, SAVED, FAILED } State;
typedef struct {
    char id[101], title[192];
    int failed, missing;
    State state;
    const char *error;
} Entry;
bool queue_start(y2_program *p);
void queue_stop(void);
void clear_history(void);
bool pending(void);
State state_for(const char *id);
bool enqueue(const char *id, const char *title);
void queue_page(App *a);
bool refresh_session(App *a);
void snapshot(App *a);
void forget(App *a);
typedef struct {
    char *data;
    size_t size;
} Picture;
Picture fetch_picture(App *a, const char *id);
void save_picture(App *a, const Picture *art, const char *folder);
int64_t tag_space(size_t picture);
bool tagged_size(int64_t extra);
void discard_resume(y2_program *p);
uint64_t folder_key(const char *url, const char *id);
#define RANGE_BYTES 1048576
int ranged_download(App *a, const char *url, const char *auth, const char *path, const Part *file,
                    const Picture *art);
bool art_start(y2_program *p);
void art_stop(void);
void art_reset(void);
// Fixed-point distance from the centre of the cover browser.
enum { COVER_STEP = 256 };
void flow_cover(y2_program *p, const char *id, int offset);
bool draw_cover(y2_program *p, const char *id, int x, int y, int side);
int art_version(void);
void clipped(int x, int y, int width, const char *text, uint32_t color, y2_size size, y2_program *p);
int book_rows(App *a, const char *title, const y2_item *rows, const Book *const *entries, int count,
              int last, int at);
bool details(App *a);
int queue_version(void);

typedef struct {
    const char *id, *name;
    bool (*login)(App *, const Credentials *);
    bool (*refresh)(App *);
    void (*logout)(App *, const Account *);
    void (*libraries)(App *);
    void (*books)(App *);
    void (*parts)(App *);
    bool (*part_url)(const App *, const Part *, char *, size_t);
    bool (*cover_url)(const App *, const char *, char *, size_t);
} Service;
extern const Service audiobookshelf, bookorbit;
const Service *service(const App *a);
void list_libraries(App *a);
void list_books(App *a);
void load_book(App *a);
bool server_address(char *out, size_t capacity, const char *input);

void panel(y2_program *p, int y, int height, bool focused);
void heading(y2_program *p, const char *title, const char *note);
int menu(y2_program *p, const char *title, const y2_item *items, int count, int at);
