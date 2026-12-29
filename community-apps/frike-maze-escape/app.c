#define TURN_BASED
#define LEVELS 6
#include "arcade.h"
const char *app_title = "Maze Escape";
static const char *mission = "Find the key. Escape through the portal.";
static const char *steer_hint = "Aim", *action_hint = "Go";
enum { STRIDE = 24, CELLS = STRIDE * 16 };
static const int dir4[4] = {1, STRIDE, -1, -STRIDE};
static int w, h, unit, ox, oy, start, exitway, key, player, aim, travel, moves, got, gemcount,
    treasure, lockout;
static unsigned char open_tile[CELLS], visited[CELLS], gems[CELLS];
static int distances[CELLS];
static uint32_t dungeon[W * H];
static int px(int k) { return ox + (k % STRIDE) * unit; }
static int py(int k) { return oy + (k / STRIDE) * unit; }
static int search(int from) {
    int q[CELLS], n = 0;
    for (int i = 0; i < CELLS; i++)
        distances[i] = -1;
    q[n++] = from;
    distances[from] = 0;
    for (int j = 0; j < n; j++)
        for (int d = 0; d < 4; d++) {
            int p = q[j] + dir4[d];
            if (open_tile[p] && distances[p] < 0) {
                distances[p] = distances[q[j]] + 1;
                q[n++] = p;
            }
        }
    return q[n - 1];
}
static void generate(void) {
    memset(open_tile, 0, sizeof open_tile);
    int stack[CELLS], n = 0;
    stack[n++] = start;
    open_tile[start] = 1;
    // Carve a connected tree, then open a few shortcuts between corridors.
    while (n) {
        int p = stack[n - 1], opts[4], count = 0;
        for (int d = 0; d < 4; d++) {
            int k = p + 2 * dir4[d];
            if (k > 0 && k / STRIDE < h - 1 && k % STRIDE > 0 && k % STRIDE < w - 1 &&
                !open_tile[k])
                opts[count++] = dir4[d];
        }
        if (!count) {
            n--;
            continue;
        }
        int step = opts[roll(count)];
        open_tile[p + step] = open_tile[p + 2 * step] = 1;
        stack[n++] = p + 2 * step;
    }
    int shortcuts = level + 1;
    for (int i = 0; i < 220 && shortcuts; i++) {
        int x = 1 + roll(w - 2), y = 1 + roll(h - 2), k = y * STRIDE + x;
        if (!open_tile[k] && (x + y) % 2) {
            open_tile[k] = 1;
            shortcuts--;
        }
    }
    key = search(start);
    search(key);
    exitway = start;
    for (int k = 0; k < CELLS; k++) {
        if (!open_tile[k] || k == key || k % STRIDE + k / STRIDE < 8)
            continue;
        if (exitway == start || distances[k] > distances[exitway])
            exitway = k;
    }
    memset(gems, 0, sizeof gems);
    gemcount = 0;
    for (int tries = 0; tries < 500 && gemcount < 2 + level; tries++) {
        int k = (1 + roll(h - 2)) * STRIDE + 1 + roll(w - 2);
        if (k != start && k != key && k != exitway && open_tile[k] && !gems[k]) {
            gems[k] = 1;
            gemcount++;
        }
    }
}
static void stone(int x, int y, int width, int height, unsigned n) {
    unsigned c = mix(0x986039, 0xe7ba76, 80 + n % 103);
    rect(x, y, width, height, 0x613c29);
    rect(x + 1, y + 1, width - 2, height - 5, c);
    rect(x + 1, y + 1, width - 2, 2, mix(c, PAPER, 96));
    if (n % 4 == 0) {
        rect(x + 4, y + 6, 4, 3, mix(c, INK, 70));
        rect(x + 8, y + 9, 3, 2, mix(c, INK, 70));
    }
    if (n % 6 == 0) {
        rect(x, y, width - 3, 4, 0x4a772e);
        rect(x + 4, y, 4, 9, 0x4a772e);
        rect(x + 6, y + 6, 5, 6, 0x74923e);
        rect(x, y, width / 2, 2, 0x9eb94b);
    }
}
static void explorer(int x, int y, int size, int has_key) {
    const unsigned colors[] = {INK, 0xe53e1b, RED, PAPER, has_key ? TEAL : GOLD};
    sprite(x - size * 5, y - size * 5, size,
           "..222222..\n.23332222.\n2222222221\n2200000001\n2100300300\n"
           "1100300300\n.10000000.\n.44444444.\n.10022001.\n..11..11..", colors);
}
#define TITLE_SCENE
static void title_scene(void) {
    for (int j = 0; j < 9; j++)
        for (int i = 0; i < 10; i++)
            stone(i * 56 - (j % 2) * 28, j * 32, 56, 32, hash32(10 * j + i));
    for (int i = 0; i < 3; i++) {
        int r = 104 - 14 * i;
        unsigned c = i == 0 ? 0x583926 : i == 1 ? 0xedb460 : INK;
        disk(240, 179, r, c);
        rect(240 - r, 179, r * 2 + 1, 84, c);
    }
    rect(0, 241, W, 22, 0x664127);
    for (int i = 0; i < 10; i++)
        stone(i * 50, 241, 50, 24, hash32(i));
    for (int i = 0; i < 2; i++) {
        int x = i ? 390 : 90;
        const unsigned colors[] = {INK, RED, GOLD, PAPER, 0x412f1e};
        sprite(x - 25, 115, 5,
               "....1.....\n...11.....\n...121.1..\n..1121.11.\n.11221121.\n.12221221.\n"
               ".12232221.\n..233322..\n..223322..\n.00000000.\n..444444..\n...0000...\n"
               "....44....\n....44....\n....00....", colors);
    }
    explorer(205, 200, 8, 0);
    const unsigned colors[] = {GOLD, PAPER, 0xd27521};
    sprite(241, 155, 5, ".......000.\n......01000\n......0..00\n......00000\n"
                        ".....00022.\n....002....\n...002.....\n..000......\n.00200.....\n"
                        "000.02.....\n.200.......", colors);
    star(259, 141, 5, PAPER);
    star(303, 187, 4, PAPER);
    wordmark(240, 38, &maze_title, GOLD);
    rect(186, 64, 108, 22, INK);
    middle(240, 80, SMALL, "by A.Smalko", PAPER);
}
static void paint_maze(void) {
    rect(0, 35, W, 303, 0x443325);
    int r = unit / 2;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int k = j * STRIDE + i, x = px(k) - r, y = py(k) - r;
            unsigned n = hash32(k + level * 13);
            if (open_tile[k]) {
                rect(x, y, unit, unit, 0x182b29);
                if (n % 2)
                    rect(x + 4, y + 6, 3, 2, 0x28413a);
            } else
                stone(x, y, unit, unit, n);
        }
    memcpy(dungeon, fb, sizeof fb);
}
static int choose(int k, int a, int sign) {
    for (int i = 0; i < 4; i++) {
        a = (a + sign + 4) % 4;
        if (open_tile[k + dir4[a]])
            return a;
    }
    return a;
}
static void start_level(void) {
    w = 11 + level * 2;
    h = 9 + 2 * ((level - 1) / 2);
    unit = 2 * clamp(230 / w, 1, 147 / h);
    ox = (W - w * unit) / 2 + unit / 2;
    oy = 187 - (h / 2) * unit;
    start = player = STRIDE + 1;
    generate();
    paint_maze();
    memset(visited, 0, sizeof visited);
    visited[player] = 1;
    moves = got = treasure = lockout = travel = 0;
    aim = choose(player, 3, 1);
}
static void steer(int turns, bool wheel) {
    if (!travel && (!wheel || !lockout)) {
        aim = choose(player, aim, turns > 0 ? 1 : -1);
        if (wheel)
            lockout = 14;
    }
}
static void special(void) {
    if (!travel) {
        travel = 1;
        moves++;
        lockout = 0;
    }
}
// Glide through bends. Stop at forks, treasures that change the goal, and dead ends.
static int continuation(int k, int heading) {
    int next = -1;
    for (int i = 0; i < 4; i++)
        if (i != (heading ^ 2) && open_tile[k + dir4[i]]) {
            if (next >= 0)
                return -1;
            next = i;
        }
    return next;
}
static void advance(void) {
    if (lockout)
        lockout--;
    if (!travel || ++travel <= 14)
        return;
    player += dir4[aim];
    visited[player] = 1;
    travel = 0;
    if (gems[player]) {
        treasure++;
        gems[player] = 0;
        earn(40);
        burst(px(player), py(player), ICE);
        shout(px(player), py(player), treasure == gemcount ? "Full set!" : "+40", ICE);
    }
    bool pause = false;
    if (player == key && !got) {
        got = 1;
        earn(100);
        burst(px(player), py(player), GOLD);
        shout(px(player), py(player), "Key found!", GOLD);
        pause = true;
    }
    if (player == exitway && got) {
        earn(150 + clamp(150 - 4 * moves, 0, 150) + (treasure == gemcount ? 250 : 0));
        finish();
        return;
    }
    int next = continuation(player, aim);
    if (next >= 0 && !pause) {
        aim = next;
        travel = 1;
        return;
    }
    if (!open_tile[player + dir4[aim]]) {
        int a = choose(player, aim, 1);
        if (a == (aim ^ 2))
            a = choose(player, aim, -1);
        aim = a;
    }
}
static void draw_game(void) {
    memcpy(fb, dungeon, sizeof fb);
    for (int k = 0; k < CELLS; k++) {
        if (visited[k])
            disk(px(k), py(k), 2, 0x957e53);
        if (gems[k])
            jewel(px(k), py(k), 6, ICE);
    }
    int x = px(exitway), y = py(exitway);
    unsigned c = got ? TEAL : GOLD;
    rounded(x - 10, y - 11, 21, 22, 6, c);
    rounded(x - 7, y - 8, 15, 20, 5, 0x493423);
    if (got) {
        for (int i = 0; i < 3; i++)
            rect(x - 5, y - 6 + (i * 5 + frames / 8) % 15, 11, 2, TEAL);
    } else {
        circle(x, y - 2, 4, GOLD);
        disk(x, y - 2, 2, INK);
        rect(x - 5, y - 1, 11, 7, GOLD);
        rect(x, y + 1, 2, 3, INK);
    }
    if (!got) {
        x = px(key);
        y = py(key);
        circle(x - 4, y - 4, 6, GOLD);
        disk(x - 4, y - 4, 3, INK);
        for (int i = 0; i < 9; i++)
            rect(x + i - 1, y + i - 1, 4, 4, GOLD);
        rect(x + 2, y + 7, 4, 3, GOLD);
        star(x - 8, y - 7, 3, PAPER);
    }
    x = px(player);
    y = py(player);
    int a = px(player + dir4[aim]) - x, b = py(player + dir4[aim]) - y;
    if (!travel && mode != COMPLETE) {
        int k = player, d = aim;
        for (int i = 0; i < 8; i++) {
            int p = k + dir4[d];
            disk((px(k) + px(p)) / 2, (py(k) + py(p)) / 2, 1, TEAL);
            if (p == exitway || (p == key && !got))
                break;
            if (!gems[p])
                disk(px(p), py(p), 2, TEAL);
            d = continuation(p, d);
            if (d < 0)
                break;
            k = p;
        }
        int u = a / unit, v = b / unit;
        for (int j = -5; j <= 5; j++)
            rect(x + u * (16 - abs(j)) + v * j - 1, y + v * (16 - abs(j)) + u * j - 1, 3, 3, TEAL);
    }
    x += a * travel / 14;
    y += b * travel / 14;
    explorer(x, y, 2, got);
    char info[32];
    snprintf(info, sizeof info, "%d/%d", treasure, gemcount);
    hud(info, -1);
    int gem = 449 - measure(BODY, info);
    jewel(gem, 17, 7, ICE);
    end_label(gem - 19, 24, BODY, got ? "Exit" : "Key", got ? TEAL : GOLD);
}
static bool rules_test(void) {
    for (int goal = 0; goal < 2; goal++) {
        int dest = goal ? exitway : key;
        search(dest);
        for (int steps = 0; steps < CELLS && player != dest; steps++) {
            if (distances[player] < 1)
                return false;
            for (int j = 0; j < 4 && distances[player + dir4[aim]] != distances[player] - 1; j++)
                steer(1, false);
            special();
            for (int j = 0; j < CELLS * 15 && travel; j++)
                advance();
            if (travel)
                return false;
        }
        if (player != dest)
            return false;
    }
    return got && (mode == CLEARED || mode == COMPLETE);
}
#include "arcade_loop.h"
