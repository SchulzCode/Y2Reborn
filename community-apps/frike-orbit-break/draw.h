// Original pixel graphics. Internal pixels use 0xAABBGGRR for direct Canvas ImageData.
static uint32_t fb[WIDTH * HEIGHT], sky[WIDTH * HEIGHT];
static int skyReady;
#include "pocket.h"
#include <stdbool.h>
static const unsigned palette[] = {RED, 0xff8837, GOLD, PAPER, 0x80dbc0, 0x36b6bc, 0x3296ab};
static unsigned noise(unsigned x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}
static void backdrop(void) {
    for (int y = 0; y < HEIGHT; y++)
        rect(0, y, WIDTH, 1, mix(0x0d2932, 0x246673, y * 204 / HEIGHT));
    for (int i = 0; i < 160; i++) {
        int x = 9 + noise(17 * i) % 462, y = 36 + noise(i * 31) % 260;
        star(x, y, i % 23 ? 0 : 2, i % 7 ? 0x50898a : PAPER);
    }
    disk(388, 270, 50, 0xf4863a);
    for (int i = 0; i < 10; i++) {
        int h = i < 4 ? 1 : i - 2;
        rect(331, 233 + i * 8, 114, h, 0x20515c);
    }
    for (int i = 0; i < 3; i++)
        for (int x = 0; x < WIDTH; x++) {
            int u = x / 43 + i * 46;
            int rise = ((int)(noise(u) % 36) * (43 - x % 43) + (int)(noise(u + 1) % 36) * (x % 43)) / 43;
            int y = 297 + i * 18 - rise - (int)absf(x - 240) / 14 - noise(x / 4) % 4;
            rect(x, y, 1, HEIGHT - y, i == 0 ? 0x133b43 : i == 1 ? 0x0d2f35 : 0x091e22);
            if (!i && noise(u) % 36 < noise(u + 1) % 36)
                rect(x, y, 1, 2, 0xda7435);
        }
    for (int i = 0; i < 2; i++) {
        int x = i ? RIGHT : 4;
        rect(x, TOP, 5, 302, 0x113539);
        for (int j = 42; j < PADDLE; j += 24)
            rect(x + 1, j, 3, 12, 0x43888a);
    }
    memcpy(sky, fb, sizeof sky);
    skyReady = 1;
}
static void draw_brick(int x, int y, int c) {
    unsigned p = palette[c - 1];
    rect(x, y + 2, BW, BH, 0x071e22);
    rect(x, y, BW, BH, mix(p, INK, 95));
    rect(x, y, BW, BH - 4, p);
    rect(x, y, 3, BH - 4, mix(p, PAPER, 115));
    rect(x + BW - 3, y + BH - 4, 3, 4, INK);
}
static void hud(void) {
    score_readout(g.points);
    level_readout(g.stage + 1, LEVELS);
    life_readout(g.life, g.life > 3 ? g.life : 3);
}
static void controls(void) {
    const char *action = g.mode == READY    ? "Launch"
                         : g.mode == PLAY   ? "Pause"
                         : g.mode == PAUSED ? "Resume"
                         : g.mode == CLEAR  ? "Next"
                                            : "Replay";
    strip("Move", action, 0);
}
static void panel(void) {
    if (g.mode == READY) {
        if (!g.points && !g.stage && g.life == 3) {
            wordmark(240, 195, &orbit_title, PAPER);
            middle(240, 232, SMALL, "by A.Smalko", ICE);
        }
        start_prompt(254, BODY);
        for (int i = 1; i <= 5; i++) {
            int x = g.x + i * 4 * g.launchSide;
            if (x > RIGHT - R)
                x = 2 * (RIGHT - R) - x;
            if (x < LEFT + R)
                x = 2 * (LEFT + R) - x;
            disk(x, g.y - i * 9, 2, GOLD);
        }
    } else if (g.mode != PLAY) {
        const char *title = g.mode == PAUSED  ? "Paused"
                            : g.mode == CLEAR ? "Level clear!"
                            : g.mode == LOST  ? "Game over"
                                              : "You win!";
        result_strip("Orbit Break", g.stage + 1, LEVELS, title, g.points, g.best,
                     g.mode == PAUSED  ? "Break the bricks. Keep the ball in play."
                     : g.mode == CLEAR ? "Keep your score and continue"
                                       : "Play a fresh run",
                     g.mode == PAUSED ? GOLD : g.mode == LOST ? RED : TEAL);
    }
    if (g.mode != PLAY)
        controls();
}

// Each scanline records the previous and current areas occupied by moving objects.
// Never read the physical framebuffer. Redraw it from our own memory after a full refresh.
typedef struct {
    int16_t lo, hi;
} Span;
static Span changed[HEIGHT], moving[HEIGHT];
static uint32_t field[WIDTH * HEIGHT];
static int cached, stage, hits, points, lives;
static inline void cover(Span *s, int a, int b) {
    if (a < s->lo)
        s->lo = a;
    if (b > s->hi)
        s->hi = b;
}
static void damage(int x, int y, int w, int h) {
    int end = x + w > WIDTH ? WIDTH : x + w;
    if (x < 0)
        x = 0;
    if (x >= end)
        return;
    for (int j = y < 0 ? 0 : y; j < y + h && j < HEIGHT; j++) {
        cover(&moving[j], x, end);
        cover(&changed[j], x, end);
    }
}
void frame_span(int y, int *lo, int *hi) {
    *lo = changed[y].lo;
    *hi = changed[y].hi;
}
static void scene(void) {
    if (!skyReady)
        backdrop();
    bool redraw = !cached || stage != g.stage || hits != g.hits || points != g.points ||
                  lives != g.life || g.mode != PLAY;
    if (redraw) {
        memcpy(fb, sky, sizeof sky);
        for (int j = 0; j < ROWS; j++)
            for (int i = 0; i < COLS; i++)
                if (g.bricks[j][i])
                    draw_brick(BX + i * DX, BY + j * DY, g.bricks[j][i]);
        hud();
        cached = g.mode == PLAY;
        if (cached) {
            controls();
            memcpy(field, fb, sizeof fb);
            stage = g.stage;
            hits = g.hits;
            points = g.points;
            lives = g.life;
        }
    }
    for (int y = 0; y < HEIGHT; y++) {
        Span old = moving[y];
        if (!redraw && old.hi > old.lo) {
            int offset = y * WIDTH + old.lo;
            memcpy(fb + offset, field + offset, (old.hi - old.lo) * sizeof *fb);
        }
        changed[y] = redraw ? (Span){0, WIDTH} : old;
        moving[y] = (Span){WIDTH, 0};
    }
}
uint32_t *render(void) {
    scene();
    for (int i = 0; i < 64; i++) {
        Particle *p = &g.sparks[i];
        if (p->age && p->y >= 35 && p->y < 339) {
            damage(p->x, p->y, 3, 2);
            rect(p->x, p->y, p->age > 15 ? 3 : 2, 2, palette[p->color]);
        }
    }
    for (int i = 0; i < 6; i++) {
        Drop *p = &g.drops[i];
        if (!p->kind)
            continue;
        int x = p->x, y = p->y;
        damage(x - 11, y - 7, 22, 14);
        rect(x - 11, y - 7, 22, 14, p->kind == 2 ? RED : TEAL);
        if (p->kind == 2) {
            disk(x - 2, y - 2, 2, PAPER);
            disk(x + 2, y - 2, 2, PAPER);
            for (int j = 0; j < 5; j++)
                rect(x - 4 + j, y + j - 1, 9 - 2 * j, 1, PAPER);
        } else {
            rect(x - 7, y, 15, 1, INK);
            for (int k = -1; k <= 1; k += 2)
                for (int j = 0; j < 4; j++)
                    rect(x + (7 - j) * k, y - j, 1, j * 2 + 1, INK);
        }
    }
    int w = g.batWidth, x = (int)g.pad - w / 2;
    damage(x, PADDLE, w, 16);
    rect(x, PADDLE, w, 12, 0x5ca7a1);
    rect(x, PADDLE, w, 8, PAPER);
    for (int j = 0; j < 2; j++) {
        int a = x + (w - 14) * j;
        rect(a, PADDLE, 14, 12, g.wide ? TEAL : RED);
        rect(a + 5, PADDLE, 4, 12, INK);
    }
    if (g.wide)
        rect(x, PADDLE + 14, w * g.wide / 1200, 2, TEAL);
    for (int i = g.dust - 1; i >= 0; i--) {
        damage((int)g.trailX[i] - 4, (int)g.trailY[i] - 4, 9, 9);
        disk(g.trailX[i], g.trailY[i], 4 - i / 3, mix(RED, 0x13404c, i * 29));
    }
    damage((int)g.x - 6, (int)g.y - 6, 13, 13);
    disk(g.x, g.y, 6, GOLD);
    disk(g.x, g.y, 4, 0xffffef);
    if (g.combo > 1 && g.flash) {
        damage(216, 35, 48, 21);
        char s[16];
        snprintf(s, sizeof s, "x%d", g.combo);
        middle(240, 51, SMALL, s, GOLD);
    }
    // A missed ball may cross the footer for a few ticks.
    if (g.mode == PLAY && g.y >= 333) {
        memcpy(fb + 338 * WIDTH, field + 338 * WIDTH, 22 * WIDTH * sizeof *fb);
    }
    panel();
    return fb;
}
