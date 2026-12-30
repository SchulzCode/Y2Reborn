// SPDX-License-Identifier: MIT
#include "app.hpp"
#include <algorithm>

namespace reelay {
namespace {
int result(int choice) {
    if (choice == Y2_MUST_END) throw Exit{};
    return choice;
}

void center(y2_program *p, int y, const string &text, uint32_t color, y2_size size) {
    const int width = y2_text_width(text.c_str(), size);
    y2_text_sized(p, (y2_width(p) - width) / 2, y, text.c_str(), color, size);
}

void show_code(y2_program *p, const string &service, const string &code, const char *where) {
    int w = y2_width(p), h = y2_height(p);
    y2_fill(p, 0, 0, w, h, y2_style.background);
    center(p, 16, "Connect " + service, y2_style.text, Y2_NORMAL);
    center(p, h / 4, where, y2_style.dim, Y2_NORMAL);
    const int row = y2_line_height(Y2_LARGE);
    y2_fill(p, 20, (h - row) / 2 - 10, w - 40, row + 20, y2_style.accent);
    center(p, (h - row) / 2, code, y2_style.on_accent, Y2_LARGE);
    center(p, h * 7 / 10, "Waiting for approval", y2_style.text, Y2_NORMAL);
    center(p, h - 34, "Select to check   /   Back to cancel", y2_style.dim, Y2_SMALL);
    y2_present(p);
}
}

int choose(y2_program *p, const string &title, const vector<Row> &rows, int start) {
    vector<y2_item> items;
    for (auto &row : rows) items.push_back({row.text.c_str(), row.note.empty() ? nullptr : row.note.c_str()});
    int choice = result(y2_menu(p, title.c_str(), items.data(), static_cast<int>(items.size()), start));
    if (choice == Y2_WENT_BACK) throw Back{};
    return choice;
}

void message(y2_program *p, const string &title, const string &text) {
    result(y2_message(p, title.c_str(), text.c_str()));
}

bool confirm(y2_program *p, const string &title, const string &text, const char *yes) {
    return result(y2_confirm(p, title.c_str(), text.c_str(), yes)) == 1;
}

string ask(y2_program *p, const char *prompt) {
    char address[321]{};
    if (result(y2_enter_text(p, prompt, address, sizeof(address))) != 0 || !address[0]) throw Back{};
    return address;
}

// A pairing code has to stay visible while the app checks approval.
void authorize(y2_program *p, const string &service, const string &code, const char *instructions,
               int seconds, const std::function<bool()> &approved) {
    if (code.size() < 4 || code.size() > 10 || y2_text_width(code.c_str(), Y2_LARGE) > y2_width(p) - 48)
        throw Error("Invalid sign-in code. Please try again.");
    auto expires = y2_ms() + seconds * 1000;
    auto next = y2_ms() + 4000;
    if (y2_lit(p)) show_code(p, service, code, instructions);
    while (y2_ms() < expires) {
        auto event = y2_wait(p, 200);
        if (event.kind == Y2_END) throw Exit{};
        if (event.kind == Y2_RELEASED && event.button == Y2_BACK) throw Back{};
        if (event.kind == Y2_REDRAW && y2_lit(p)) show_code(p, service, code, instructions);
        bool check = event.kind == Y2_PRESSED && event.button == Y2_SELECT;
        if (check || y2_ms() >= next) {
            if (approved()) return;
            next = y2_ms() + 4000;
            if (y2_lit(p)) show_code(p, service, code, instructions);
        }
    }
    throw Error("Code expired. Sign in again for a new one.");
}
}
