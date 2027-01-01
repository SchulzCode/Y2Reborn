/* Listening Stats: what was played on this player, from Reborn's listening history. SPDX-License-Identifier: MIT */
#include "app.h"
#include "cutout.h"
#include "terminal.h"
#include <stdlib.h>
#include <time.h>

#define OLD_LOG "internal/.scrobbler.log"        /* for the time before there was a history */
#define YEAR_2027 1798761600                     /* when this was written: a clock before it has lost the time */
#define YEAR_2100 4102444800
enum { DAY = 86400 };

static const char not_read[] = "Your listening history couldn't be read.\n \nClose the app and open it again.";
static const char none_yet[] = "Play a song for half its length, or for 4 minutes, then open this app again.\n \n"
                               "Reborn writes down what you play by itself.";
static const char not_recording[] = "Reborn isn't writing down what you play, so new plays are missing here. Switch it on:\n \n"
                                    "Settings > Music & Storage > Listening History > Learn from What I Play";

/* NULL, or what is wrong, in words for the owner. There may be plays all the same. */
static const char *load_plays(app *a) {
    y2_listening *from = y2_listening_read(a->p);
    if (!from) return not_read;
    bool recording = from->recording;
    int log = y2_open_file(a->p, OLD_LOG);
    int64_t utc = time(NULL), latest = utc >= YEAR_2027 ? utc + DAY : YEAR_2100;
    a->now = utc + from->zone;
    if (!history_read(&a->plays, from, log < 0 ? NULL : y2_read(log, NULL), latest)) return not_read;
    if (!a->plays.count) return recording ? none_yet : not_recording;
    /* A player that lost the time would show everything as still to come. */
    int64_t last = a->plays.all[a->plays.count - 1].at;
    if (last > a->now) a->now = last;
    return recording ? NULL : not_recording;
}

int main(void) {
    static app a;                                                 /* with a cover in it, large for the stack */
    a = (app){.p = y2_open()};
    if (!a.p) return 1;
    cutout_open();
    terminal_open();
    settings_load(&a);
    y2_working(a.p, "Reading your plays …", -1);
    const char *problem = load_plays(&a);
    const char *title = problem == not_read ? "Can't Read the Plays" : problem == none_yet ? "No Plays Yet" : "Recording Is Off";
    int answer = problem ? y2_message(a.p, title, problem) : 0;
    if (a.plays.count && answer != Y2_MUST_END) {
        covers_load(&a);
        home_page(&a);
        covers_save(&a);
    }
    history_free(&a.plays);
    free(a.covers.all);
    cutout_close();
    terminal_close();
    y2_close(a.p);
    return 0;
}
