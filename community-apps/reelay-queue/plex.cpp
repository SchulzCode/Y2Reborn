// SPDX-License-Identifier: MIT
#include "web.hpp"

namespace reelay {
namespace {
vector<string> headers(const string &device, const string &token = {}) {
    vector<string> values{"X-Plex-Product: Reelay", "X-Plex-Version: 1.0.1", "X-Plex-Platform: Linux",
                          "X-Plex-Device: Innioasis Y2", "X-Plex-Client-Identifier: " + device};
    if (!token.empty()) values.push_back("X-Plex-Token: " + token);
    return values;
}

string pair(y2_program *p, const string &device) {
    const string pins = "https://plex.tv/api/v2/pins";
    auto hello = request(p, "Get Plex code", {pins, headers(device), "POST", "", true});
    auto code = identifier(hello.get(), "code");
    auto id = identifier(hello.get(), "id");
    if (id.find_first_not_of("0123456789") != string::npos) throw Error("Invalid Plex code ID.");
    string token;
    authorize(p, "Plex", code, "Enter this code at plex.tv/link", 300, [&] {
        auto poll = request(p, "Check Plex code", {pins + "/" + id, headers(device)}, true);
        token = y2_json_text(poll.get(), "authToken");
        if (token.empty() || token == "null") return false;
        if (!valid_token(token)) throw Error("Invalid Plex session. Request a new code.");
        return true;
    });
    return token;
}

struct Server {
    Login login;
    vector<string> addresses;
};

vector<Server> servers(y2_program *p, const string &device) {
    auto account = pair(p, device);
    // Only send the account token to Plex discovery. Each server has its own token.
    auto resources = request(p, "Find Plex servers",
        {"https://clients.plex.tv/api/v2/resources?includeHttps=1&includeRelay=1&includeIPv6=0",
         headers(device, account)});
    vector<Server> found;
    for (auto r = y2_json_first(resources.get()); r && found.size() < 60; r = y2_json_next(r)) {
        if (field(r, "provides").find("server") == string::npos) continue;
        string token = y2_json_text(r, "accessToken");
        string machine = y2_json_text(r, "clientIdentifier");
        auto name = field(r, "name", 150);
        if (!valid_token(token) || !valid_id(machine) || name.empty()) continue;
        Server s{{{}, device, machine, machine, token, name}, {}};
        // Local TLS first, then remote, then Plex relay.
        auto connections = y2_json_at(r, "connections");
        for (int tier : {0, 1, 2}) {
            for (auto c = y2_json_first(connections); c && s.addresses.size() < 8; c = y2_json_next(c)) {
                int rank = y2_json_number(c, "relay") ? 2 : y2_json_number(c, "local") ? 0 : 1;
                if (rank != tier) continue;
                string url = y2_json_text(c, "uri");
                while (!url.empty() && url.back() == '/') url.pop_back();
                if (safe_base(url, false)) s.addresses.push_back(url);
            }
        }
        if (!s.addresses.empty()) found.push_back(std::move(s));
    }
    if (found.empty()) throw Error("No secure Plex servers. Check server access and HTTPS.");
    return found;
}

Login connect(y2_program *p, const string &device) {
    auto choices = servers(p, device);
    vector<Row> names;
    for (auto &s : choices) names.push_back({s.login.label, "HTTPS"});
    auto &selected = choices.at(choose(p, "Choose Plex server", names));
    auto &a = selected.login;
    for (auto &base : selected.addresses) {
        try {
            auto check = request(p, "Check Plex server", {base + "/identity", headers(device)});
            if (identifier(check.get(), "MediaContainer.machineIdentifier") != a.server) continue;
            auto test = request(p, "Check Plex access", {base + "/library/sections", headers(device, a.token)});
            if (!y2_json_at(test.get(), "MediaContainer")) continue;
            a.base = base;
            return a;
        } catch (const Error &) {
            // Other secure addresses may still be reachable. Back and End always propagate.
        }
    }
    throw Error("Cannot connect to this Plex server securely. Check Wi-Fi and server access.");
}

Page list(y2_program *p, const Login &a, const string &parent, int offset) {
    const bool root = parent.empty();
    string path = "/library/sections";
    if (!root) {
        path = parent[0] == 's' ? path + "/" + parent.substr(1) + "/all"
                                : "/library/metadata/" + parent.substr(1) + "/children";
        path += "?X-Plex-Container-Start=" + std::to_string(offset) +
                "&X-Plex-Container-Size=" + std::to_string(page_size);
    }
    auto data = request(p, "Browse Plex", {a.base + path, headers(a.device, a.token)});
    auto box = y2_json_at(data.get(), "MediaContainer");
    if (!box) throw Error("Invalid Plex library response. Try signing in again.");
    Page page;
    int count = 0;
    auto rows = y2_json_at(box, root ? "Directory" : "Metadata");
    for (auto r = y2_json_first(rows); r; r = y2_json_next(r)) {
        if (++count > (root ? 500 : page_size)) throw Error("Plex returned too many titles.");
        auto type = field(r, "type");
        if (root && type != "movie" && type != "show") continue;
        bool folder = root || type == "show" || type == "season" || type == "collection";
        if (!folder && type != "movie" && type != "episode" && type != "clip") continue;
        auto title = field(r, "title", 450);
        auto key = field(r, root ? "key" : "ratingKey", 100);
        if (title.empty() || key.empty() || key.size() > 99 || key.find_first_not_of("0123456789") != string::npos) continue;
        if (type == "episode") title = episode(field(r, "grandparentTitle", 120), title,
                                               y2_json_number(r, "parentIndex"), y2_json_number(r, "index"));
        auto note = folder ? (root ? "Library" : "Browse") : duration(y2_json_number(r, "duration") / 1000);
        page.items.push_back({(root ? "s" : "i") + key, title, note.empty() ? "Video" : note, folder});
    }
    if (!root && count > 0 && offset + count < y2_json_number(box, "totalSize")) page.next = offset + count;
    return page;
}
}

const Service plex{"Plex", "plex", connect, list, false};
}
