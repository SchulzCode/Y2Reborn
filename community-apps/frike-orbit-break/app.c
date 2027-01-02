#include "platform.h"
#include "orbit.h"
const char *app_title = "Orbit Break";
static int left, right;
void app_init(void) { init_game(0); }
static void select_action(void) {
    int previous = state();
    action();
    if ((previous == CLEAR || previous == LOST || previous == WON) && state() == READY)
        action();
}
void app_event(Event e) {
    switch (e.key) {
    case PREV:
        left = e.x;
        if (left)
            steer(-8);
        break;
    case NEXT:
        right = e.x;
        if (right)
            steer(8);
        break;
    case TAP:
        if (e.y >= 340 && e.x >= 355)
            close_requested = 1;
        else
            select_action();
        break;
    case PLAY_KEY:
    case SELECT:
        if (e.x)
            select_action();
        break;
    case RESET:
        break;
    case BACK:
        if (e.x)
            close_requested = 1;
        break;
    case TURN:
        steer(14 * e.x);
        break;
    case MOTION:
        if (state() == PLAY)
            aim(e.x);
        break;
    case BLUR:
        left = right = 0;
        pause_game();
        break;
    }
}
bool app_animating(void) {
    return state() == PLAY || (state() == READY && (left || right || paddle_moving()));
}
void app_step(void) { tick(right - left); }
uint32_t *app_pixels(void) { return render(); }
int app_test(void) {
    app_init();
    app_event((Event){SELECT, 1, 0});
    for (int i = 0; i < 140; i++)
        app_step();
    if (score() <= 0 || state() != PLAY || !app_pixels())
        return 1;
    app_event((Event){BLUR, 0, 0});
    if (state() != PAUSED)
        return 1;
    app_event((Event){BACK, 1, 0});
    puts("Orbit Break: bounce, pause and exit OK");
    return !close_requested;
}
