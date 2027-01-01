// SPDX-License-Identifier: MIT
#include "web.hpp"

namespace reelay {
namespace {
vector<string> headers(const Login &a) {
    string auth = "Authorization: MediaBrowser Client=\"Reelay\", Device=\"Innioasis Y2\", DeviceId=\""
                  + a.device + "\", Version=\"1.0.1\"";
    if (!a.token.empty()) auth += ", Token=\"" + a.token + "\"";
    return {auth};
}

string server_address(y2_program *p) {
    auto base = ask(p, "Jellyfin server or IP");
    while (!base.empty() && base.back() == '/') base.pop_back();
    if (base.find("://") == string::npos) {
        if (private_ip(base.substr(0, base.find_first_of(":/")))) {
            size_t end = base.find('/');
            if (base.substr(0, end).find(':') == string::npos)
                base.insert(end == string::npos ? base.size() : end, ":8096");
            base = "http://" + base;
        } else base = "https://" + base;
    }
    if (!safe_base(base, true))
        throw Error("Enter an HTTPS address or private IPv4 address. Leave out passwords and query strings.");
    if (base.rfind("http://", 0) == 0 && !confirm(p, "Unencrypted login",
        "Login and titles are sent unencrypted. Only use trusted Wi-Fi.\n" + base,
        "Use HTTP")) throw Back{};
    return base;
}

Login connect(y2_program *p, const string &device) {
    Login a{server_address(p), device, {}, {}, {}, {}};
    auto start = request(p, "Start Quick Connect", {a.base + "/QuickConnect/Initiate", headers(a), "POST"});
    auto code = identifier(start.get(), "Code");
    auto secret = identifier(start.get(), "Secret");
    authorize(p, "Jellyfin", code, "Profile > Quick Connect", 300, [&] {
        auto poll = request(p, "Check Quick Connect",
                            {a.base + "/QuickConnect/Connect?secret=" + secret, headers(a)}, true);
        return y2_json_number(poll.get(), "Authenticated") == 1;
    });
    auto session = request(p, "Sign in to Jellyfin", {a.base + "/Users/AuthenticateWithQuickConnect",
                           headers(a), "POST", "{\"Secret\":\"" + secret + "\"}"});
    a.token = y2_json_text(session.get(), "AccessToken");
    a.user = identifier(session.get(), "User.Id");
    a.label = field(session.get(), "User.Name", 150);
    a.server = identifier(session.get(), "ServerId");
    if (!valid_token(a.token) || a.label.empty()) throw Error("Invalid Jellyfin session. Try again.");
    return a;
}

Page list(y2_program *p, const Login &a, const string &parent, int offset) {
    const bool root = parent.empty();
    string path = root ? "/UserViews?userId=" + a.user :
        "/Items?userId=" + a.user + "&parentId=" + parent + "&recursive=false&startIndex=" +
        std::to_string(offset) + "&limit=" + std::to_string(page_size) +
        "&enableImages=false&enableUserData=false"
        "&includeItemTypes=Folder,Series,Season,Movie,Episode,Video,BoxSet,Trailer,CollectionFolder";
    auto data = request(p, "Browse Jellyfin", {a.base + path, headers(a)});
    auto rows = y2_json_at(data.get(), "Items");
    if (!rows) throw Error("Invalid Jellyfin library response. Check the server address.");
    Page page;
    int count = 0;
    for (auto r = y2_json_first(rows); r; r = y2_json_next(r)) {
        if (++count > (root ? 500 : page_size)) throw Error("Jellyfin returned too many titles.");
        auto category = field(r, "CollectionType");
        if (root && (category == "music" || category == "books" || category == "photos" ||
                     category == "livetv" || category == "playlists" || category == "musicvideos")) continue;
        auto type = field(r, "Type");
        bool folder = root || y2_json_number(r, "IsFolder") || type == "Series" ||
                      type == "Season" || type == "Folder" || type == "BoxSet";
        if (!folder && type != "Movie" && type != "Episode" && type != "Video" && type != "Trailer") continue;
        auto title = field(r, "Name", 450);
        if (title.empty()) continue;
        if (type == "Episode") title = episode(field(r, "SeriesName", 120), title,
                                               y2_json_number(r, "ParentIndexNumber"), y2_json_number(r, "IndexNumber"));
        auto note = folder ? (root ? "Library" : "Browse") : duration(y2_json_number(r, "RunTimeTicks") / 10000000);
        page.items.push_back({identifier(r, "Id"), title, note.empty() ? "Video" : note, folder});
    }
    if (!root && count > 0 && offset + count < y2_json_number(data.get(), "TotalRecordCount"))
        page.next = offset + count;
    return page;
}
}

const Service jellyfin{"Jellyfin", "jellyfin", connect, list, true};
}
