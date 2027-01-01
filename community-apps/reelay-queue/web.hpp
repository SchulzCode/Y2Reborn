// SPDX-License-Identifier: MIT
#pragma once
#include "app.hpp"
#include "y2json.h"
#include <memory>

namespace reelay {
using Document = std::unique_ptr<y2_json, decltype(&y2_json_free)>;
using Node = const y2_json *;
string field(Node, const char *path, size_t limit = 256);
string identifier(Node, const char *path);
string episode(const string &show, const string &title, int64_t season, int64_t number);
string duration(int64_t seconds);
bool valid_id(const string &);
bool valid_token(const string &);
bool safe_base(const string &, bool allow_lan);
bool private_ip(const string &host);
struct Request {
    string url;
    vector<string> headers;
    string method = "GET", body = "";
    bool creating_pin = false;
};
Document request(y2_program *, const char *task, Request, bool quiet = false);
void finish_requests();
}
