// SPDX-License-Identifier: MIT
#include "service.h"
#include <ctype.h>
#include <strings.h>

static char entity(const char **source) {
    static const struct {
        const char *name;
        char value;
    } codes[] = {{"&amp;", '&'},  {"&quot;", '"'}, {"&lt;", '<'}, {"&gt;", '>'},
                 {"&nbsp;", ' '}, {"&apos;", 39},  {"&#39;", 39}, {"&#x27;", 39}};
    for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
        size_t n = strlen(codes[i].name);
        if (!strncmp(*source, codes[i].name, n)) {
            *source += n;
            return codes[i].value;
        }
    }
    (*source)++;
    return '&';
}

static char next_char(const char **source) {
    const char *s = *source;
    if (*s == '&')
        return entity(source);
    if (*s == '<' && (isalpha((unsigned char)s[1]) || s[1] == '/')) {
        const char *end = strchr(s, '>');
        if (end) {
            *source = end + 1;
            if (!strncasecmp(s, "<br", 3) || !strncasecmp(s, "</p>", 4) || !strncasecmp(s, "</li>", 5) ||
                !strncasecmp(s, "</div>", 6))
                return '\n';
            return 0;
        }
    }
    return *(*source)++;
}

// Convert the server's HTML or plain text once, on the book-loading worker.
static void plain_text(char *out, size_t capacity, const char *source) {
    size_t used = 0;
    char gap = 0;
    while (*source && used + 5 < capacity) {
        char c = next_char(&source);
        if (!c)
            continue;
        if (isspace((unsigned char)c)) {
            if (gap != '\n')
                gap = c == '\n' ? '\n' : ' ';
            continue;
        }
        if (used && gap)
            out[used++] = gap;
        gap = 0;
        out[used++] = c;
        while (((unsigned char)*source & 192U) == 128U && used + 1 < capacity)
            out[used++] = *source++;
    }
    out[used] = 0;
}

void read_summary(Summary *summary, const y2_json *item) {
    const char *name = y2_json_text(item, "seriesName");
    const char *number = y2_json_text(item, "seriesIndex");
    const y2_json *series = y2_json_first(y2_json_at(item, "series"));
    if (series) {
        name = y2_json_text(series, "name");
        number = y2_json_text(series, "sequence");
    }
    if (*name) {
        char title[192], index[192];
        label(title, name);
        label(index, number);
        snprintf(summary->series, sizeof(summary->series), "%s%s%s", title, *index ? "  ·  Book " : "",
                 index);
    }
    plain_text(summary->text, sizeof(summary->text), y2_json_text(item, "description"));
}
