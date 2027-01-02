#define LEVELS 5
#include "arcade.h"
#include <math.h>
const char *app_title = "Space Courier";
static const char *mission = "Grab the box. Dock at the green beacon.";
static const char *steer_hint = "Orbit", *action_hint = "Switch";
enum { CYCLE = 1440, CX = 240, CY = 188, INNER = 104, OUTER = 177 };
typedef struct {
    int x, y;
} Pt;
typedef struct {
    int angle, lane, step;
} Rock;
static int sn[CYCLE], angle, target, radius, lane, cargo, packages, lives, grace, parcel, dock,
    pickup, remaining, goal, rocks, clean;
static Rock hazards[5];
static uint32_t sky[W * H];
static int wrap(int a) { return (a % CYCLE + CYCLE) % CYCLE; }
static int delta(int a, int b) { return wrap(a - b + CYCLE / 2) - CYCLE / 2; }
static int rad(int n) { return n ? OUTER : INNER; }
static Pt pos(int a, int r) {
    return (Pt){CX + r * sn[wrap(a)] / 4096, CY - r * sn[wrap(a + 360)] / 5620};
}
static void planet(int cx, int cy, int size) {
    for (int y = -58; y <= 58; y++)
        for (int x = -82; x <= 82; x++) {
            int d = x * x + y * y, u = x - y / 4, v = y + x / 4, r = u * u + v * v * 14;
            unsigned c = 0;
            if (d <= 43 * 43) {
                int k = (v + 64) % 18;
                c = k < 4 ? 0xf58d32 : k < 7 ? 0xffdf7c : GOLD;
                if ((x + 15) * (x + 15) + (y + 11) * (y + 11) > 43 * 43)
                    c = k < 4 ? 0x983f22 : 0xd96424;
            }
            if (((r >= 3400 && r <= 5080) || (r >= 5400 && r <= 5870)) && (d > 43 * 43 || v >= 0))
                c = v >= 0 ? PAPER : 0xbe733d;
            if (c)
                rect(cx + x * size, cy + y * size, size, size, c);
        }
}
static void space(void) {
    rect(0, 0, W, H, 0x0d303c);
    for (int i = 0; i < 245; i++) {
        unsigned n = hash32(i + 197);
        star(n % W, (n >> 11) % H, i % 23 ? 0 : 3, i % 5 ? 0x57999d : PAPER);
    }
}
#define TITLE_SCENE
static void title_scene(void) {
    space();
    for (int i = 0; i < 14; i++)
        for (int j = 0; j < 20 + i * 5; j++)
            rect(hash32(i + 8) % W - j, (hash32(i) % 224) + j / 2, 2, 2, 0x1b5763);
    planet(86, 260, 2);
    for (int i = 0; i < 148; i++) {
        int x = 356 + i * 2 / 3, y = 152 - i * 4 / 5;
        int w = (148 - i) * (148 + i) / 640;
        for (int j = -w; j <= w; j++)
            rect(x + j, y + j * 4 / 5, 3, 3, i > 113 ? RED : j < w / 3 ? PAPER : 0xa2beb2);
    }
    for (int i = 0; i < 88; i++) {
        int x = 356 - i * 2 / 3, y = 152 + i * 4 / 5;
        int w = (88 - i) / 4;
        for (int j = -w; j <= w; j++)
            rect(x + j, y + j * 4 / 5, 3, 3, abs(j) < w / 2 ? PAPER : ICE);
    }
    for (int i = -1; i <= 1; i += 2)
        for (int j = 0; j < 54; j++) {
            int a = 340 + j, b = 171 - j * 6 / 5;
            for (int k = 23 + abs(j - 29) / 3; k < 55 - j * 3 / 5; k++)
                rect(a + k * i, b + k * i * 4 / 5, 2, 2, i < 0 ? RED : 0xd83c23);
        }
    disk(408, 89, 22, INK);
    disk(408, 89, 16, 0x409999);
    disk(402, 83, 6, PAPER);
    wordmark(141, 65, &space_title, GOLD);
    wordmark(140, 132, &courier_title, PAPER);
    middle(140, 170, SMALL, "by A.Smalko", ICE);
}
static void background_space(void) {
    for (int i = 0; i < CYCLE; i++)
        sn[i] = (int)(4096 * sin(i * 6.28318530718 / CYCLE));
    space();
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < CYCLE; j++) {
            Pt p = pos(j, rad(i));
            rect(p.x - 1, p.y - 1, 3, 3, 0x164452);
            if ((j / 15) % 2)
                rect(p.x, p.y, 2, 2, 0x659ca1);
        }
    disk(436, 73, 11, 0x76a7a5);
    disk(440, 71, 10, 0x0d303c);
    disk(433, 69, 2, 0xa6d9cd);
    planet(CX, CY, 1);
    memcpy(sky, fb, sizeof fb);
}
static void route(void) {
    pickup = packages % 2;
    parcel = packages ? wrap(angle + (roll(2) ? -1 : 1) * (230 + roll(270))) : 270;
    dock = wrap(parcel + 480 + roll(440));
    remaining = 1200;
}
static void start_level(void) {
    angle = target = lane = cargo = packages = grace = clean = 0;
    radius = INNER;
    lives = 3;
    goal = level + 1;
    rocks = level;
    background_space();
    for (int i = 0; i < rocks; i++)
        hazards[i] =
            (Rock){wrap(730 + i * 355), (i + 1) % 2, (i % 2 ? -1 : 1) * (1 + (i + level) / 6)};
    route();
}
static void steer(int turns, bool wheel) {
    target = wrap(target + turns * (wheel ? 55 : 74));
    target = wrap(angle + clamp(delta(target, angle), -465, 465));
}
static void special(void) { lane ^= 1; }
static bool touches(int a, int circle, int margin) {
    return abs(radius - rad(circle)) <= 22 && abs(delta(angle, a)) < margin;
}
static void advance(void) {
    if (grace)
        grace--;
    if (remaining)
        remaining--;
    target = wrap(target + 5 * (right - left));
    angle = wrap(angle + clamp(delta(target, angle), -8, 8));
    radius += clamp(rad(lane) - radius, -4, 4);
    Pt ship = pos(angle, radius);
    for (int i = 0; i < rocks; i++) {
        Rock *r = &hazards[i];
        r->angle = wrap(r->angle + r->step);
        if (!grace && touches(r->angle, r->lane, r->lane ? 26 : 42)) {
            grace = 240;
            clean = remaining = 0;
            burst(ship.x, ship.y, RED);
            shout(ship.x, ship.y, "Shield on", RED);
            if (!--lives) {
                stop("Hull breached");
                return;
            }
        }
    }
    if (!cargo && touches(parcel, pickup, pickup ? 32 : 48)) {
        earn(25);
        cargo = 1;
        burst(ship.x, ship.y, GOLD);
        shout(ship.x, ship.y, "Cargo +25", GOLD);
    } else if (cargo && touches(dock, 1 - pickup, pickup ? 52 : 35)) {
        earn(100 + remaining / 8);
        burst(ship.x, ship.y, TEAL);
        cargo = 0;
        shout(ship.x, ship.y, "Delivered!", TEAL);
        if (remaining && ++clean == 2) {
            clean = 0;
            if (lives < 3) {
                lives++;
                shout(ship.x, ship.y, "Heart +1", RED);
            } else {
                earn(100);
                shout(ship.x, ship.y, "Bonus +100", GOLD);
            }
        }
        if (++packages == goal) {
            earn(lives * 100);
            finish();
        } else
            route();
    }
}
static void asteroid(Pt p, int n) {
    int x = p.x, y = p.y;
    disk(x, y + 1, 13, 0x071d24);
    disk(x - 3, y - 2, 10, 0xdb5735);
    disk(x + 3, y + 1, 9, 0xa33e28);
    disk(x + 1, y + 1, 6, 0x733225);
    disk(x - 3, y - 4, 5, 0xfd8c6b);
    disk(x - 3, y - 4, 3, 0x983a1f);
    disk(x + 5, y - 3, 2, 0xf57b68);
    rect(x - 7, y + 5, 4, 2, 0xff886c);
    for (int i = 0; i < 4; i++)
        rect(x - 9 + i * 5, y + 15 + (n + i) % 2, 3, 2, RED);
}
static void draw_game(void) {
    memcpy(fb, sky, sizeof fb);
    int wave = abs((frames / 4) % 24 - 12) / 3;
    Pt pad = pos(dock, rad(!pickup)), boxpos = pos(parcel, rad(pickup)), p = pos(angle, radius);
    int x = pad.x, y = pad.y;
    circle(x, y, 18 + wave, cargo ? TEAL : 0x457787);
    circle(x, y, 15 + wave, 0x0f3934);
    for (int i = -1; i <= 1; i += 2) {
        rect(x + 12 * i - 2, y - 9, 5, 19, 0x469b9d);
        rect(x + 12 * i - 2, y - 10, 5, 4, TEAL);
        rect(x + 12 * i - 2, y + 7, 5, 4, TEAL);
    }
    for (int j = -5; j <= 5; j++)
        rect(x + j, y + 1 - abs(j), 1, 4, TEAL);
    if (cargo) {
        for (int i = 0; i < 4; i++) {
            Pt dot = pos(frames * 4 + 360 * i, 29);
            star(x + dot.x - CX, y + dot.y - CY, 2, TEAL);
        }
    }
    if (!cargo) {
        x = boxpos.x;
        y = boxpos.y;
        circle(x, y, 16 + wave, 0x795432);
        rounded(x - 11, y - 10, 23, 22, 4, 0xbf572b);
        rect(x - 10, y - 9, 21, 17, GOLD);
        rect(x - 10, y - 9, 21, 4, 0xffefb4);
        rect(x - 2, y - 9, 5, 17, 0xf8813c);
        star(x + 9, y - 9, 3, PAPER);
    }
    for (int i = 0; i < rocks; i++)
        asteroid(pos(hazards[i].angle, rad(hazards[i].lane)), i);
    x = p.x;
    y = p.y;
    if (grace && (frames / 10) % 2) {
        circle(x, y, 19, RED);
        circle(x, y, 17, INK);
    }
    // A compact winged shuttle. Its exhaust grows while moving between rings.
    int fire = 6 + (frames / 5) % 5 + (radius != rad(lane) ? 7 : 0);
    for (int i = 0; i < fire; i++)
        rect(x - 4 + i * 4 / fire, y + 8 + i, 9 - 2 * i * 4 / fire, 1, i < fire / 2 ? PAPER : ICE);
    for (int j = 0; j < 12; j++)
        rect(x - 6 - j, y - 1 + j, 13 + 2 * j, 1, j < 9 ? 0xff5938 : 0xbf391d);
    for (int j = 0; j < 24; j++) {
        int w = clamp(1 + j / 2, 1, 8);
        rect(x - w, y - 15 + j, 2 * w + 1, 1, j < 5 ? RED : j > 19 ? 0x99c9c4 : PAPER);
    }
    disk(x, y - 3, 6, 0x163439);
    disk(x, y - 4, 4, ICE);
    rect(x - 2, y - 6, 3, 2, PAPER);
    if (cargo) {
        rect(x - 6, y + 5, 13, 7, 0xf88f39);
        rect(x - 5, y + 5, 11, 4, GOLD);
    }
    char info[48];
    snprintf(info, sizeof info, "%s    %d / %d", cargo ? "Dock" : "Pick up", packages, goal);
    hud(info, lives);
    rect(0, 335, 480, 3, 0x164452);
    rect(0, 335, remaining * 480 / 1200, 3, cargo ? TEAL : GOLD);
}
static bool rules_test(void) {
    steer(5, true);
    for (int i = 0; i < 45; i++)
        advance();
    if (!cargo || points != 25)
        return false;
    special();
    target = dock;
    for (int i = 0; i < 105; i++)
        advance();
    return packages == 1 && !cargo && radius == OUTER && points >= 125;
}
#include "arcade_loop.h"
