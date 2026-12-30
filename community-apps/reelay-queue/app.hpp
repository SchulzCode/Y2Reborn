// SPDX-License-Identifier: MIT
#pragma once
#include "y2ui.h"
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace reelay {
using std::string;
using std::vector;
using Error = std::runtime_error;

struct Exit {};
struct Back {};
struct Login {
    string base, device, server, user, token, label;
};
struct Item {
    string id, title, detail;
    bool folder;
};
struct Page {
    vector<Item> items;
    int next = 0;
};
struct Entry {
    string source, server, user, id, title, detail;
    bool matches(const Entry &other) const;
};
using Queue = vector<Entry>;
struct Service {
    const char *name;
    const char *key;
    Login (*connect)(y2_program *, const string &device);
    Page (*list)(y2_program *, const Login &, const string &parent, int offset);
    bool allow_lan;
};
extern const Service plex;
extern const Service jellyfin;

struct Row { string text, note; };
int choose(y2_program *, const string &, const vector<Row> &, int start = 0);
bool confirm(y2_program *, const string &, const string &, const char *);
void message(y2_program *, const string &, const string &);
string ask(y2_program *, const char *prompt);
void authorize(y2_program *, const string &service, const string &code,
               const char *instructions, int seconds, const std::function<bool()> &approved);

string device_id(y2_program *, const Service &);
Login load_login(y2_program *, const Service &);
void save_login(y2_program *, const Service &, const Login &);
Queue load_queue(y2_program *);
void save_queue(y2_program *, const Queue &);
constexpr int page_size = 24;
constexpr size_t queue_limit = 150;
}
