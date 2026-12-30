// SPDX-License-Identifier: MIT
#include "web.hpp"
#include <algorithm>

namespace reelay {
namespace {
void edit_title(y2_program *p, const Entry &entry) {
    auto queue = load_queue(p);
    auto it = std::find_if(queue.begin(), queue.end(), [&](const Entry &e) { return e.matches(entry); });
    const bool saved = it != queue.end();
    const string info = entry.source + "  /  " + entry.detail;
    vector<Row> actions{{saved ? "Move to top" : "Add to queue", entry.source}, {"Title details", entry.detail}};
    if (saved) actions.push_back({"Remove from queue", ""});
    int at = 0;
    for (;;) {
        at = choose(p, entry.title, actions, at);
        if (at == 1) {
            message(p, "Title details", entry.title + "\n\n" + info);
            continue;
        }
        if (at == 2) {
            if (!confirm(p, "Remove from queue?", entry.title, "Remove")) continue;
            queue.erase(it);
        } else if (saved) {
            std::rotate(queue.begin(), it, it + 1);
        } else {
            queue.push_back(entry);
        }
        save_queue(p, queue);
        return;
    }
}

void saved_queue(y2_program *p) {
    int cursor = 0;
    for (;;) {
        auto entries = load_queue(p);
        if (entries.empty()) {
            message(p, "Saved queue", "Your queue is empty.\n\nChoose Plex or Jellyfin, open a movie or episode and "
                    "select Add to queue. Your list stays available offline.");
            return;
        }
        vector<Row> rows;
        for (auto &e : entries) rows.push_back({e.title, e.source});
        cursor = choose(p, "Saved queue", rows, std::min(cursor, int(entries.size()) - 1));
        try { edit_title(p, entries[cursor]); } catch (const Back &) {}
    }
}

struct Level {
    string id, title;
    Page page;
    int cursor = 0;
    vector<int> offsets{0};
};

vector<Row> page_rows(const Level &level) {
    vector<Row> rows;
    if (level.offsets.size() > 1) rows.push_back({"Previous page", ""});
    for (auto &item : level.page.items) rows.push_back({item.title, item.detail});
    if (level.page.next) rows.push_back({"Next page", ""});
    return rows;
}

void browse(y2_program *p, const Service &service, const Login &a) {
    vector<Level> stack{{"", service.name, service.list(p, a, "", 0)}};
    while (!stack.empty()) {
        auto &level = stack.back();
        auto rows = page_rows(level);
        if (rows.empty()) {
            message(p, level.title, "No movies or shows found here. Check your library access.");
            stack.pop_back();
            continue;
        }
        try {
            level.cursor = choose(p, level.title, rows, level.cursor);
        } catch (const Back &) {
            stack.pop_back();
            continue;
        }
        try {
            int index = level.cursor - (level.offsets.size() > 1 ? 1 : 0);
            if (index < 0 || index >= int(level.page.items.size())) {
                auto &history = level.offsets;
                int offset = index < 0 ? history[history.size() - 2] : level.page.next;
                if (offset > 1000000) throw Error("Library too large. Try a smaller folder.");
                level.page = service.list(p, a, level.id, offset);
                if (index < 0) history.pop_back();
                else history.push_back(offset);
                level.cursor = history.size() > 1 && !level.page.items.empty() ? 1 : 0;
                continue;
            }
            const auto &item = level.page.items[index];
            if (item.folder) {
                if (stack.size() >= 16) throw Error("Too many nested folders.");
                stack.push_back({item.id, item.title, service.list(p, a, item.id, 0)});
            } else {
                edit_title(p, {service.name, a.server, a.user, item.id, item.title, item.detail});
            }
        } catch (const Back &) {
            // Keep the current page when the next request or title action is cancelled.
        } catch (const Error &e) {
            message(p, service.name, e.what());
        }
    }
}

Login sign_in(y2_program *p, const Service &service) {
    auto login = service.connect(p, device_id(p, service));
    save_login(p, service, login);
    return login;
}

void account(y2_program *p, const Service &service) {
    Login login;
    try {
        login = load_login(p, service);
    } catch (const Error &) {
        if (!confirm(p, service.name, "Cannot read saved login. Clear it and sign in again?", "Clear login")) return;
        save_login(p, service, {});
    }
    if (login.token.empty()) login = sign_in(p, service);
    int cursor = 0;
    for (;;) {
        cursor = choose(p, login.label, {{"Browse libraries", service.name}, {"Change account or server", ""},
                                         {"Log out", ""}}, cursor);
        try {
            if (cursor == 0) browse(p, service, login);
            else if (cursor == 1) {
                login = sign_in(p, service);
                cursor = 0;
            } else if (confirm(p, "Log out?", "Clear this login on your Y2? Saved titles stay in the queue.", "Log out")) {
                save_login(p, service, {});
                return;
            }
        } catch (const Back &) {
        } catch (const Error &e) {
            message(p, service.name, e.what());
        }
    }
}

void guide(y2_program *p) {
    int at = 0;
    for (;;) {
        at = choose(p, "Using Reelay", {{"Connect Plex", "Link code"}, {"Connect Jellyfin", "Quick Connect"},
                                        {"Your watchlist", "Offline"}, {"Privacy", ""}}, at);
        if (at == 0) message(p, "Connect Plex", "Open Plex here. On your phone visit plex.tv/link, sign in and enter "
            "the code on your Y2. Pick a server with secure connections enabled.");
        if (at == 1) message(p, "Connect Jellyfin", "Enter your server address. A private IP alone uses HTTP on port "
            "8096. On another signed-in device open your profile, choose Quick Connect and enter the code.");
        if (at == 2) message(p, "Your watchlist", "Add movies and episodes from either service. Select a saved title "
            "to move it to the top or remove it. Reelay keeps up to 150 titles locally. It does not download or play video.");
        if (at == 3) message(p, "Privacy", "Plex uses plex.tv for pairing and clients.plex.tv for discovery. "
            "Jellyfin pairs directly. Each service receives a random device ID and app version. "
            "Your chosen server receives its token and library requests. Log out clears the local login. "
            "Saved titles stay on this Y2 until removed. No analytics.");
    }
}

void home(y2_program *p) {
    int cursor = 0;
    for (;;) {
        string count;
        try { count = std::to_string(load_queue(p).size()); } catch (const Error &) { count = "Check"; }
        cursor = choose(p, "Reelay", {{"Plex", "Libraries"}, {"Jellyfin", "Libraries"},
                                      {"Saved queue", count}, {"Using Reelay", "Help"}}, cursor);
        try {
            if (cursor == 2) saved_queue(p);
            else if (cursor == 3) guide(p);
            else account(p, cursor == 0 ? plex : jellyfin);
        } catch (const Back &) {
        } catch (const Error &e) {
            message(p, "Reelay", e.what());
        }
    }
}
}
}

int main() {
    auto p = y2_open();
    if (!p) return 1;
    y2_style = {0x0b0d16, 0xf8f9ff, 0xb4b9d3, 0x4b3dd1, 0xffffff};
    int status = 0;
    try {
        reelay::home(p);
    } catch (const reelay::Back &) {
    } catch (const reelay::Exit &) {
    } catch (const std::exception &) {
        y2_message(p, "Reelay", "Could not continue. Please restart Reelay.");
        status = 1;
    }
    reelay::finish_requests();
    y2_close(p);
    return status;
}
