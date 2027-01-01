// SPDX-License-Identifier: MIT
#include "web.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <future>

namespace reelay {
namespace {
bool letter(char ch) {
    return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

bool segment(const string &s) {
    return !s.empty() && s != "." && s != ".." && std::all_of(s.begin(), s.end(), [](char ch) {
        return letter(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~';
    });
}

struct Reply {
    int status;
    std::unique_ptr<char, decltype(&free)> body;
    size_t size;
};

// Only the SDK request runs on the worker. Back discards the result without
// holding up navigation. Keep at most one outstanding request on the Y2.
std::future<Reply> pending;

Reply perform(y2_program *p, Request r) {
    vector<const char *> headers{"Accept: application/json"};
    if (!r.body.empty()) headers.push_back("Content-Type: application/json");
    for (auto &h : r.headers) headers.push_back(h.c_str());
    headers.push_back(nullptr);
    y2_ask options{r.method.c_str(), headers.data(), r.method == "POST" ? r.body.c_str() : nullptr,
                   r.body.size()};
    size_t length = 0;
    char *data = nullptr;
    int status = y2_request(p, r.url.c_str(), &options, &data, &length);
    return {status, {data, free}, length};
}

bool ready() {
    return pending.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready;
}

void check_status(const Request &r, int code, const char *task) {
    if (code == 200 || (code == 201 && r.creating_pin)) return;
    string reason;
    if (code < 0) reason = "Check Wi-Fi, the server address and the device clock.";
    else if (code == 401 || code == 403) reason = "Access denied. Check this account or sign in again.";
    else if (code == 404) reason = "Check the server address or request a new code.";
    else if (code == 429) reason = "Too many requests. Wait a minute and try again.";
    else if (code >= 300 && code < 400) reason = "Redirect refused. Use the final server address.";
    else reason = "Server returned HTTP " + std::to_string(code) + ". Try again later.";
    throw Error(string(task) + " failed. " + reason);
}
}

string field(Node j, const char *path, size_t limit) {
    string s = y2_json_text(j, path);
    if (s == "null") return {};
    if (s.size() > limit) {
        while (limit && (s[limit] & 0xc0) == 0x80) --limit;
        s.resize(limit);
    }
    for (char &ch : s) if (static_cast<unsigned char>(ch) < 32 || ch == 127) ch = ' ';
    return s;
}

bool valid_id(const string &s) {
    return !s.empty() && s.size() <= 100 && s != "null" && std::all_of(s.begin(), s.end(), [](char ch) {
        return letter(ch) || ch == '-' || ch == '_';
    });
}

string identifier(Node j, const char *path) {
    string s = y2_json_text(j, path);
    if (!valid_id(s)) throw Error("The server returned an invalid identifier.");
    return s;
}

bool valid_token(const string &s) {
    return !s.empty() && s.size() <= 8192 && s != "null" && std::all_of(s.begin(), s.end(), [](char ch) {
        return letter(ch) || (ch && std::strchr("-._~+/=", ch));
    });
}

bool private_ip(const string &host) {
    in_addr ip{};
    if (inet_pton(AF_INET, host.c_str(), &ip) != 1) return false;
    const uint32_t n = ntohl(ip.s_addr);
    return n >> 24 == 10 || n >> 20 == 0xac1 || n >> 16 == 0xc0a8;
}

bool safe_base(const string &url, bool allow_lan) {
    const bool http = url.rfind("http://", 0) == 0;
    if (url.size() > 320 || url.find('\0') != string::npos) return false;
    if (http ? !allow_lan : url.rfind("https://", 0) != 0) return false;
    const size_t pos = http ? 7 : 8;
    auto slash = url.find('/', pos);
    auto host = url.substr(pos, slash - pos);
    const auto colon = host.find(':');
    if (colon != string::npos) {
        auto port = host.substr(colon + 1);
        if (port.empty() || port.size() > 5 || port.find_first_not_of("0123456789") != string::npos ||
            !std::stoul(port) || std::stoul(port) > 65535) return false;
        host.resize(colon);
    }
    if (host.empty() || host.size() > 253 || host.back() == '.' || (http && !private_ip(host))) return false;
    for (size_t start = 0; start < host.size();) {
        auto end = host.find('.', start);
        auto part = host.substr(start, end - start);
        if (part.empty() || part.size() > 63 || part.front() == '-' || part.back() == '-') return false;
        for (char ch : part) if (!letter(ch) && ch != '-') return false;
        if (end == string::npos) break;
        start = end + 1;
    }
    while (slash != string::npos) {
        const auto next = url.find('/', slash + 1);
        if (!segment(url.substr(slash + 1, next - slash - 1))) return false;
        slash = next;
    }
    return true;
}

string episode(const string &show, const string &title, int64_t season, int64_t number) {
    string prefix = show.empty() ? "" : show + " ";
    if (season >= 0 && season <= 9999 && number > 0 && number <= 99999)
        prefix += "S" + std::to_string(season) + " E" + std::to_string(number) + " ";
    return prefix + title;
}

string duration(int64_t seconds) {
    if (seconds <= 0 || seconds > 7 * 86400) return {};
    auto mins = (seconds + 59) / 60;
    if (mins < 60) return std::to_string(mins) + " min";
    auto label = std::to_string(mins / 60) + " hr";
    return mins % 60 ? label + " " + std::to_string(mins % 60) + " min" : label;
}

Document request(y2_program *p, const char *task, Request r, bool quiet) {
    if (pending.valid() && !ready()) throw Error("Finishing the previous request. Try again shortly.");
    if (!quiet && y2_lit(p)) y2_working(p, task, -1);
    pending = std::async(std::launch::async, perform, p, r);
    while (!ready()) {
        auto e = y2_wait(p, 30);
        if (e.kind == Y2_END) throw Exit{};
        if (e.kind == Y2_RELEASED && e.button == Y2_BACK) throw Back{};
        if (e.kind == Y2_REDRAW && !quiet && y2_lit(p)) y2_working(p, task, -1);
    }
    auto reply = pending.get();
    check_status(r, reply.status, task);
    if (!reply.body || reply.size > 2 * 1024 * 1024 || std::memchr(reply.body.get(), 0, reply.size))
        throw Error("Invalid or oversized server response.");
    Document parsed(y2_json_read(reply.body.get()), y2_json_free);
    if (!parsed) throw Error("Expected a JSON response. Check the server address.");
    return parsed;
}

void finish_requests() {
    if (pending.valid()) pending.wait();
}
}
