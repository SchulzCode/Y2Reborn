#include "orbit.h"
// Fixed 120 Hz simulation. Positions are in logical screen pixels.
enum {
    LEFT = 9,
    RIGHT = 471,
    TOP = 36,
    PADDLE = 323,
    R = 5,
    BX = 22,
    BY = 56,
    DX = 40,
    DY = 19,
    BW = 36,
    BH = 15
};
static float bound(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float absf(float v) { return v < 0 ? -v : v; }
static unsigned seed = 123456;
static unsigned random_u(void) {
    seed = 1664525u * seed + 1013904223u;
    return seed >> 8;
}
static float root(float x) {
    float y = 1;
    for (int i = 0; i < 6; i++)
        y = (y + x / y) * .5f;
    return y;
}

typedef struct {
    float x, y, vx, vy;
    int age, color;
} Particle;
typedef struct {
    float x, y;
    int kind;
} Drop;
typedef struct {
    int mode, life, stage, points, best, remaining, combo, wide, batWidth, flash;
    int hits, fx, next, dust, serve, launchSide, idle;
    unsigned clock;
    float x, y, vx, vy, pad, target, trailX[9], trailY[9];
    unsigned char bricks[ROWS][COLS];
    Particle sparks[64];
    Drop drops[6];
} Game;
static Game g;
static const char shapes[LEVELS][ROWS][COLS + 1] = {
    {"..#######..", ".#########.", "###########", "###########", ".#########.", "..##...##..",
     "..........."},
    {"##...#...##", "###.###.###", ".#########.", "..#######..", "...#####...", "....###....",
     ".....#....."},
    {"..#.....#..", "...#...#...", "..#######..", ".##.###.##.", "###########", "#.#######.#",
     "#.#.....#.#"},
    {"....###....", "..#######..", ".###...###.", "###.....###", ".###...###.", "..#######..",
     "....###...."},
    {"#....#....#", "##..###..##", "##.#####.##", "###########", ".####.####.", "..##...##..",
     "..##...##.."},
    {"...#####...", "..#######..", ".###...###.", "###..#..###", ".#########.", "..###.###..",
     "..#.#.#.#.."}};
static void serve(void) {
    g.pad = g.target = g.x = 240;
    g.y = PADDLE - R - 1;
    g.vx = g.vy = 0;
    g.mode = READY;
    g.combo = g.wide = g.flash = g.dust = g.idle = 0;
    g.batWidth = 82;
    for (int i = 0; i < 6; i++)
        g.drops[i].kind = 0;
    for (int i = 0; i < 64; i++)
        g.sparks[i].age = 0;
}
static void load_stage(void) {
    g.hits = g.remaining = 0;
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) {
            int on = shapes[g.stage][y][x] == '#';
            g.bricks[y][x] = on ? (1 + (y + g.stage) % 7) : 0;
            g.remaining += on;
        }
    serve();
}
void init_game(int best) {
    g.points = g.stage = g.fx = g.next = g.serve = 0;
    g.launchSide = 1;
    g.best = best;
    g.life = 3;
    g.clock = 0;
    load_stage();
}
int score(void) { return g.points; }
int record(void) { return g.best; }
int level(void) { return g.stage + 1; }
int state(void) { return g.mode; }
int sound_events(void) {
    int e = g.fx;
    g.fx = 0;
    return e;
}
static void award(int pts) {
    g.points += pts;
    if (g.points > g.best)
        g.best = g.points;
}
static void bounce(float offset) {
    float speed = 1.98f + .115f * g.stage + .012f * bound(g.hits, 0, 26);
    float k = bound(offset, -1, 1) * .86f;
    if (absf(k) < .13f)
        k = g.vx < 0 ? -.13f : .13f;
    g.vx = k * speed;
    g.vy = -speed * root(1 - k * k);
}
void pause_game(void) {
    if (g.mode == PLAY)
        g.mode = PAUSED;
}
void action(void) {
    switch (g.mode) {
    case READY:
        g.mode = PLAY;
        bounce(g.launchSide * .51f);
        g.launchSide = -g.launchSide;
        g.fx |= START;
        break;
    case PLAY:
        pause_game();
        break;
    case PAUSED:
        g.mode = PLAY;
        break;
    case CLEAR:
        g.stage++;
        load_stage();
        break;
    case LOST:
    case WON:
        init_game(g.best);
        break;
    }
}
void aim(int x) {
    if (g.mode == PLAY || g.mode == READY)
        g.target = bound(x, LEFT + g.batWidth / 2, RIGHT - g.batWidth / 2);
}
void steer(int delta) { aim((int)g.target + delta); }
static void burst(int x, int y, int c) {
    for (int i = 0; i < 9; i++) {
        Particle *p = &g.sparks[g.next++ % 64];
        p->x = x;
        p->y = y;
        p->vx = ((int)(random_u() % 41) - 20) * .093f;
        p->vy = ((int)(random_u() % 32) - 21) * .084f;
        p->color = c;
        p->age = 22 + random_u() % 27;
    }
}
static void destroy(int row, int col) {
    int cx = BX + col * DX + BW / 2, cy = BY + row * DY + BH / 2;
    burst(cx, cy, g.bricks[row][col] - 1);
    g.bricks[row][col] = 0;
    g.hits++;
    if (g.combo < 5)
        g.combo++;
    award(g.combo * 10);
    g.flash = 45;
    g.fx |= BRICK;
    if (g.hits % 6 == 3) {
        for (int i = 0; i < 6; i++)
            if (!g.drops[i].kind) {
                g.drops[i] = (Drop){cx, cy, g.hits % 18 == 15 ? 2 : 1};
                break;
            }
    }
    if (--g.remaining == 0) {
        award(100 * g.life);
        g.mode = g.stage == LEVELS - 1 ? WON : CLEAR;
        g.fx |= WIN;
    }
}
static void step_ball(void) {
    float px = g.x, py = g.y;
    g.x += g.vx;
    g.y += g.vy;
    if (g.x < LEFT + R || g.x > RIGHT - R) {
        g.x = bound(g.x, LEFT + R, RIGHT - R);
        g.vx = -g.vx;
        g.fx |= WALL;
    }
    if (g.y < TOP + R) {
        g.y = TOP + R;
        g.vy = absf(g.vy);
        g.fx |= WALL;
    }
    if (g.vy > 0 && py + R <= PADDLE && g.y + R >= PADDLE &&
        absf(g.x - g.pad) <= g.batWidth * .5f + 3) {
        float offset = 2 * (g.x - g.pad) / g.batWidth;
        g.y = PADDLE - R;
        bounce(offset);
        g.combo = 0;
        g.fx |= BAT;
        g.flash = 0;
        if (++g.idle > 3) {
            bounce(offset + .14f * g.launchSide);
            g.launchSide = -g.launchSide;
            g.idle = 0;
        }
    }
    if (g.y > HEIGHT + R) {
        g.fx |= MISS;
        if (--g.life == 0)
            g.mode = LOST;
        else
            serve();
        return;
    }
    // A single closest-point circle/box contact per step prevents double hits in gaps.
    if (g.y > BY + ROWS * DY + R)
        return;
    for (int j = 0; j < ROWS; j++)
        for (int i = 0; i < COLS; i++) {
            if (!g.bricks[j][i])
                continue;
            float l = BX + i * DX, t = BY + j * DY;
            float dx = g.x - bound(g.x, l, l + BW), dy = g.y - bound(g.y, t, t + BH);
            if (dx * dx + dy * dy > R * R || dx * g.vx + dy * g.vy >= 0)
                continue;
            if (absf(dx) > absf(dy)) {
                g.vx = -g.vx;
                g.x = px;
            } else {
                g.vy = -g.vy;
                g.y = py;
            }
            destroy(j, i);
            g.idle = 0;
            return;
        }
}
void tick(int dir) {
    if (g.mode == PAUSED)
        return;
    ++g.clock;
    if (g.mode != READY && g.mode != PLAY)
        return;
    if (g.wide && !--g.wide)
        g.batWidth = 82;
    steer(4 * dir);
    g.pad += bound(g.target - g.pad, -6, 6);
    if (g.mode == READY) {
        g.x = g.pad;
        return;
    }
    if (g.flash)
        g.flash--;
    if (g.clock % 2 == 0) {
        for (int i = 8; i > 0; i--) {
            g.trailX[i] = g.trailX[i - 1];
            g.trailY[i] = g.trailY[i - 1];
        }
        g.trailX[0] = g.x;
        g.trailY[0] = g.y;
        if (g.dust < 9)
            g.dust++;
    }
    for (int i = 0; i < 64; i++) {
        Particle *p = &g.sparks[i];
        if (p->age) {
            p->age--;
            p->x += p->vx;
            p->y += p->vy;
            p->vy += .063f;
        }
    }
    for (int i = 0; i < 6; i++) {
        Drop *p = &g.drops[i];
        if (!p->kind)
            continue;
        p->y += 1.17f;
        if (p->y >= PADDLE - 5 && p->y <= PADDLE + 7 && absf(p->x - g.pad) < g.batWidth * .5f + 6) {
            if (p->kind == 1) {
                g.wide = 1200;
                g.batWidth = 124;
                aim(g.target);
            } else if (g.life < 5)
                g.life++;
            else
                award(100);
            award(30);
            burst(p->x, p->y, 3);
            p->kind = 0;
            g.fx |= BONUS;
        } else if (p->y > HEIGHT + 6)
            p->kind = 0;
    }
    step_ball();
}
#include "draw.h"
int paddle_moving(void) { return g.pad != g.target; }
