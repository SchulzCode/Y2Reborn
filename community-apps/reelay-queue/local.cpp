// SPDX-License-Identifier: MIT
#include "web.hpp"
#include <cerrno>
#include <cstdlib>
#include <random>
#include <sstream>

namespace reelay {
namespace {
// Fields come from bounded identifiers or display strings with controls removed.
// The queue holds titles and IDs only. Each service has its own login file.
string read(y2_program *p, const string &key) {
    size_t size = 0;
    errno = 0;
    std::unique_ptr<char, decltype(&free)> raw(y2_load(p, key.c_str(), &size), free);
    if (!raw && errno == ENOENT) return {};
    if (!raw || size > 256 * 1024) throw Error("Cannot read saved data. Check storage.");
    return string(raw.get(), size);
}

void save(y2_program *p, const string &key, const string &data) {
    if (y2_save(p, key.c_str(), data.data(), data.size()) != 0)
        throw Error("Could not save changes. Check free space.");
}

void append(string &data, const string &field) {
    if (field.find_first_of("\r\n\0", 0, 3) != string::npos) throw Error("Invalid saved field.");
    data += field + "\n";
}

string line(std::istream &from, size_t limit) {
    string s;
    if (!std::getline(from, s) || s.size() > limit || s.find_first_of("\r\0", 0, 2) != string::npos)
        throw Error("Incomplete saved data.");
    return s;
}

void validate(const Service &service, const Login &a) {
    if (!safe_base(a.base, service.allow_lan) || !valid_id(a.device) || !valid_id(a.server) ||
        !valid_id(a.user) || !valid_token(a.token) || a.label.empty() || a.label.size() > 150)
        throw Error("Incomplete login. Please sign in again.");
}
}

string device_id(y2_program *p, const Service &s) {
    string key = string(s.key) + "-device";
    auto id = read(p, key);
    if (valid_id(id) && id.size() == 32) return id;
    std::random_device source;
    id.clear();
    for (int i = 0; i < 32; ++i) id += "0123456789abcdef"[source() & 15];
    save(p, key, id);
    return id;
}

Login load_login(y2_program *p, const Service &s) {
    auto data = read(p, s.key);
    if (data.empty()) return {};
    std::istringstream source(data);
    Login a{line(source, 320), line(source, 100), line(source, 100), line(source, 100),
            line(source, 8192), line(source, 150)};
    validate(s, a);
    return a;
}

void save_login(y2_program *p, const Service &s, const Login &a) {
    string data;
    if (!a.token.empty()) {
        validate(s, a);
        for (const auto *v : {&a.base, &a.device, &a.server, &a.user, &a.token, &a.label}) append(data, *v);
    }
    save(p, s.key, data);
}

bool Entry::matches(const Entry &other) const {
    return source == other.source && server == other.server && user == other.user && id == other.id;
}

Queue load_queue(y2_program *p) {
    std::istringstream in(read(p, "watchlist"));
    Queue list;
    while (in.peek() != EOF) {
        Entry e{line(in, 40), line(in, 100), line(in, 100), line(in, 100), line(in, 640), line(in, 120)};
        if (list.size() >= queue_limit || !valid_id(e.id) || !valid_id(e.server) ||
            !valid_id(e.user) || e.source.empty() || e.title.empty()) throw Error("Invalid saved queue.");
        list.push_back(std::move(e));
    }
    return list;
}

void save_queue(y2_program *p, const Queue &list) {
    if (list.size() > queue_limit) throw Error("The queue holds 150 titles. Remove one first.");
    string data;
    for (const auto &e : list)
        for (const auto *v : {&e.source, &e.server, &e.user, &e.id, &e.title, &e.detail}) append(data, *v);
    save(p, "watchlist", data);
}
}
