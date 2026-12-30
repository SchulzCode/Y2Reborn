#include "y2program.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SEGMENTS 12
#define RINGS 3
#define MAX_TARGETS (SEGMENTS * RINGS)
#define CX 240.0f
#define CY 192.0f
#define R_NEAR 154.0f
#define R_FAR 34.0f
#define SAMPLE_RATE 44100
#define MAX_LEVEL 999

typedef enum { SCREEN_TITLE, SCREEN_PLAYING, SCREEN_PAUSED, SCREEN_LEVEL_CLEAR, SCREEN_GAME_OVER } ScreenState;
typedef struct { const char *name; uint32_t bg, bar, tunnel_line, tunnel_ring, accent, bottle_a, bottle_b, bottle_c; } LevelTheme;
typedef struct { int seg; float z; bool alive; uint32_t color; } Target;
typedef struct { float angle, z, vz, va; } Ball;

static const LevelTheme THEMES[] = {
    {"BLUE",0x040A14,0x0F2544,0x162A4C,0x1E3A5F,0x38BDF8,0x38BDF8,0x60A5FA,0x93C5FD},
    {"YELLOW",0x141004,0x3B2E08,0x4A3A0E,0x6B5414,0xFACC15,0xFACC15,0xF59E0B,0xFDE047},
    {"GREEN",0x04140A,0x0A361C,0x104726,0x166534,0x22C55E,0x22C55E,0x4ADE80,0x86EFAC},
    {"CYAN",0x041214,0x0A3238,0x10454D,0x155E75,0x06B6D4,0x06B6D4,0x22D3EE,0x67E8F9},
    {"VIOLET",0x0E0618,0x261042,0x341759,0x4C1D95,0xA855F7,0xA855F7,0xC084FC,0xE879F9},
    {"CORAL",0x16060A,0x3D101B,0x521625,0x7F1D1D,0xFB7185,0xFB7185,0xF43F5E,0xFDA4AF}
};
#define NUM_THEMES ((int)(sizeof(THEMES) / sizeof(THEMES[0])))

static Target targets[MAX_TARGETS];
static Ball ball;
static ScreenState state = SCREEN_TITLE;
static float paddle_angle = (float)(M_PI * 1.5);
static int selected_start_level = 1, score = 0, highscore = 0, lives = 3, level = 1;
static y2_sound *snd = NULL;
static bool sound_enabled = true;
static int volume_percent = -1;
static int sfx_timer = 0;
static float sfx_freq = 0.0f;
static float lead_phase = 0.0f;
static float bass_phase = 0.0f;
static float sfx_phase = 0.0f;
static uint64_t audio_sample_idx = 0;

static const LevelTheme *current_theme(int lvl) {
    return &THEMES[(lvl - 1) % NUM_THEMES];
}
static void trigger_sfx(float freq, int samples) { sfx_freq = freq; sfx_timer = samples; }
static void close_audio(void) { if (snd) { y2_sound_close(snd); snd = NULL; } }
static void advance_phase(float *phase, float freq) {
    *phase += freq / SAMPLE_RATE;
    if (*phase >= 1.0f) *phase -= 1.0f;
}
static void change_volume(y2_program *p, int steps) {
    int current = y2_volume(p, steps);
    if (current >= 0) volume_percent = current;
}
static void pump_audio(y2_program *p) {
    if (!sound_enabled || !y2_lit(p) || state == SCREEN_PAUSED) { close_audio(); return; }
    if (!snd) snd = y2_sound_open(p, SAMPLE_RATE, 2);
    if (!snd) return;

    static const float lead_notes[16] = {
        329.63f, 0.0f, 392.00f, 440.00f, 493.88f, 0.0f, 440.00f, 392.00f,
        329.63f, 392.00f, 493.88f, 587.33f, 659.25f, 0.0f, 587.33f, 493.88f
    };
    static const float bass_notes[16] = {
        82.41f, 82.41f, 164.81f, 82.41f, 98.00f, 98.00f, 196.00f, 98.00f,
        110.00f, 110.00f, 220.00f, 110.00f, 123.47f, 123.47f, 246.94f, 123.47f
    };
    const int samples_per_step = (int)((SAMPLE_RATE * 60.0f) / (132.0f * 4.0f));
    int16_t buf[2048];
    for (;;) {
        int waiting = y2_sound_waiting(snd);
        if (waiting < 0) { close_audio(); return; }
        if (waiting >= 2646) return;

        int frames = 2646 - waiting;
        if (frames > 1024) frames = 1024;
        float render_lead_phase = lead_phase;
        float render_bass_phase = bass_phase;
        float render_sfx_phase = sfx_phase;
        int render_sfx_timer = sfx_timer;
        for (int i = 0; i < frames; i++) {
            uint64_t t = audio_sample_idx + (uint64_t)i;
            int step = (int)((t / (uint64_t)samples_per_step) % 16);
            float env = 1.0f - ((float)(t % (uint64_t)samples_per_step) / samples_per_step) * 0.45f;
            float lead_freq = lead_notes[step];
            float bass_freq = bass_notes[step];
            float music = 0.0f;
            if (lead_freq > 0.0f) {
                music += (render_lead_phase < 0.5f ? 1.0f : -1.0f) * 0.10f * env;
                advance_phase(&render_lead_phase, lead_freq);
            }
            music += sinf(2.0f * (float)M_PI * render_bass_phase) * 0.10f;
            advance_phase(&render_bass_phase, bass_freq);
            float sfx = 0.0f;
            if (render_sfx_timer > 0) {
                sfx = (render_sfx_phase < 0.5f ? 1.0f : -1.0f) * 0.18f;
                advance_phase(&render_sfx_phase, sfx_freq);
                render_sfx_timer--;
            }
            float sample = music + sfx;
            if (sample > 0.95f) sample = 0.95f;
            if (sample < -0.95f) sample = -0.95f;
            buf[i * 2] = buf[i * 2 + 1] = (int16_t)(sample * 32000.0f);
        }
        int written = y2_sound_write(snd, buf, frames);
        if (written < 0) { close_audio(); return; }
        if (written == 0) return;

        for (int i = 0; i < written; i++) {
            uint64_t t = audio_sample_idx + (uint64_t)i;
            int step = (int)((t / (uint64_t)samples_per_step) % 16);
            float lead_freq = lead_notes[step];
            if (lead_freq > 0.0f) advance_phase(&lead_phase, lead_freq);
            advance_phase(&bass_phase, bass_notes[step]);
            if (sfx_timer > 0) {
                advance_phase(&sfx_phase, sfx_freq);
                sfx_timer--;
            }
        }
        audio_sample_idx += (uint64_t)written;
    }
}
static void draw_centered_text(y2_program *p, int y, const char *text, uint32_t color, y2_size size) {
    int x = (480 - y2_text_width(text, size)) / 2;
    if (x < 4) x = 4;
    y2_text_sized(p, x, y, text, color, size);
}
static void load_highscore(y2_program *p) {
    size_t sz = 0; char *data = y2_load(p, "highscore.txt", &sz);
    if (data) { highscore = atoi(data); free(data); }
}
static void save_highscore(y2_program *p) {
    if (score > highscore) highscore = score;
    char buf[32]; int len = snprintf(buf, sizeof(buf), "%d", highscore);
    if (len > 0) y2_save(p, "highscore.txt", buf, (size_t)len);
}
static int count_remaining_targets(void) {
    int n = 0; for (int i = 0; i < MAX_TARGETS; i++) if (targets[i].alive) n++;
    return n;
}
static void init_level(void) {
    const LevelTheme *th = current_theme(level);
    const uint32_t colors[RINGS] = {th->bottle_a, th->bottle_b, th->bottle_c};
    int idx = 0;
    for (int r = 0; r < RINGS; r++) for (int s = 0; s < SEGMENTS; s++) {
        targets[idx].seg = s; targets[idx].z = 0.68f + r * 0.095f;
        if (level == 1) targets[idx].alive = (r == 0 && s % 2 == 0) || (r == 1 && s % 2 == 1);
        else if (level == 2) targets[idx].alive = ((s + r) % 2 == 0);
        else {
            int pat = level % 4;
            if (pat == 0) targets[idx].alive = true;
            else if (pat == 1) targets[idx].alive = (s % 2 == 0) || (r == 1);
            else if (pat == 2) targets[idx].alive = ((s + r) % 3 != 0);
            else targets[idx].alive = (r != 1) || (s % 2 == 1);
        }
        targets[idx].color = colors[r]; idx++;
    }
}
static void reset_ball(void) {
    ball.angle = paddle_angle; ball.z = 0.14f;
    float bonus = (level - 1) * 0.025f; if (bonus > 0.55f) bonus = 0.55f;
    ball.vz = 0.48f + bonus; ball.va = 0.95f;
}
static void start_at_level(int start_lvl) {
    if (start_lvl < 1) start_lvl = 1; if (start_lvl > MAX_LEVEL) start_lvl = MAX_LEVEL;
    score = 0; lives = 3; level = start_lvl; state = SCREEN_PLAYING;
    init_level(); reset_ball();
}
static void project(float angle, float z, float *ox, float *oy) {
    float r = R_NEAR * (1.0f - z) + R_FAR * z;
    *ox = CX + cosf(angle) * r; *oy = CY + sinf(angle) * r;
}
static float wrap_angle(float a) {
    const float two_pi = (float)(2.0 * M_PI);
    while (a < 0.0f) a += two_pi; while (a >= two_pi) a -= two_pi;
    return a;
}
static float angle_diff(float a, float b) { return atan2f(sinf(a - b), cosf(a - b)); }
static void update_game(y2_program *p, float dt) {
    if (state != SCREEN_PLAYING) return;
    ball.z += ball.vz * dt; ball.angle = wrap_angle(ball.angle + ball.va * dt);
    if (ball.z >= 0.98f) { ball.z = 0.98f; ball.vz = -fabsf(ball.vz); trigger_sfx(320.0f, 1800); }
    float seg_angle = (float)(2.0 * M_PI) / SEGMENTS;
    int ball_seg = (int)(ball.angle / seg_angle) % SEGMENTS;
    for (int i = 0; i < MAX_TARGETS; i++) if (targets[i].alive && targets[i].seg == ball_seg && fabsf(ball.z - targets[i].z) < 0.042f) {
        targets[i].alive = false; ball.vz = -ball.vz; score += 100;
        if (score > highscore) highscore = score;
        trigger_sfx(780.0f, 2600); break;
    }
    if (count_remaining_targets() == 0) { state = SCREEN_LEVEL_CLEAR; trigger_sfx(1046.5f, 5000); save_highscore(p); return; }
    if (ball.z <= 0.07f) {
        float diff = angle_diff(ball.angle, paddle_angle);
        if (fabsf(diff) <= 0.48f) {
            ball.z = 0.07f; ball.vz = fabsf(ball.vz); ball.va += diff * 2.2f;
            if (ball.va > 3.0f) ball.va = 3.0f; if (ball.va < -3.0f) ball.va = -3.0f;
            trigger_sfx(520.0f, 2000);
        } else if (ball.z <= 0.0f) {
            lives--; trigger_sfx(160.0f, 6000);
            if (lives <= 0) { lives = 0; state = SCREEN_GAME_OVER; save_highscore(p); }
            else reset_ball();
        }
    }
}
static void draw_bottle(y2_program *p, int seg, float z, uint32_t color) {
    float a = (seg + 0.5f) * (float)(2.0 * M_PI) / SEGMENTS, bx, by;
    project(a, z, &bx, &by);
    float scale = 1.0f - z * 0.65f, dx = cosf(a), dy = sinf(a), px = -dy, py = dx;
    float w = 8.5f * scale, len = 11.0f * scale, neck = 5.0f * scale;
    y2_line(p, bx-px*w, by-py*w, bx+px*w, by+py*w, len, color);
    y2_line(p, bx-dx*(len*.42f), by-dy*(len*.42f), bx-dx*(len*.42f+neck), by-dy*(len*.42f+neck), 4.2f*scale, 0xE2E8F0);
}
static void draw_tunnel_bg(y2_program *p, const LevelTheme *th) {
    y2_fill(p, 0, 0, 480, 360, th->bg);
    for (int s=0; s<SEGMENTS; s++) {
        float a=(float)s*(float)(2.0*M_PI)/SEGMENTS, x0,y0,x1,y1;
        project(a,0,&x0,&y0); project(a,1,&x1,&y1); y2_line(p,x0,y0,x1,y1,1.0f,th->tunnel_line);
    }
    const float rz[5]={0,.25f,.5f,.75f,1};
    for (int i=0; i<5; i++) y2_ring(p,CX,CY,R_NEAR*(1-rz[i])+R_FAR*rz[i],1,th->tunnel_ring);
}
static void draw_title_screen(y2_program *p) {
    const LevelTheme *th=current_theme(selected_start_level); draw_tunnel_bg(p,th);
    y2_shade(p,36,48,408,250,0xDD08101E); y2_line(p,36,48,444,48,2,th->accent); y2_line(p,36,298,444,298,2,th->accent);
    draw_centered_text(p,68,"TUBE BREAKER 3D",th->accent,Y2_NORMAL);
    char buf[80]; snprintf(buf,sizeof(buf),"HIGHSCORE: %d",highscore); draw_centered_text(p,114,buf,0xCBD5E1,Y2_SMALL);
    snprintf(buf,sizeof(buf),"< START LEVEL %d (%s) >",selected_start_level,th->name); draw_centered_text(p,160,buf,0xFFFFFF,Y2_NORMAL);
    draw_centered_text(p,194,"Wheel: Level | Next/Prev: +/-10",0x94A3B8,Y2_SMALL);
    if (volume_percent >= 0) snprintf(buf,sizeof(buf),"Sound %s | Volume %d%%",sound_enabled?"ON":"OFF",volume_percent);
    else snprintf(buf,sizeof(buf),"Sound %s | Volume unavailable",sound_enabled?"ON":"OFF");
    draw_centered_text(p,224,buf,0x94A3B8,Y2_SMALL);
    draw_centered_text(p,242,"Volume - / +: quieter / louder",0x94A3B8,Y2_SMALL);
    draw_centered_text(p,258,"Press Select to Start",th->accent,Y2_NORMAL); y2_present(p);
}
static void draw_frame(y2_program *p) {
    if (state==SCREEN_TITLE) { draw_title_screen(p); return; }
    const LevelTheme *th=current_theme(level); draw_tunnel_bg(p,th);
    y2_fill(p,0,0,480,26,th->bar); y2_fill(p,0,25,480,1,th->accent);
    char hud[96]; snprintf(hud,sizeof(hud),"TUBE BREAKER LVL %d PTS %d HI %d",level,score,highscore);
    y2_text_sized(p,8,5,hud,th->accent,Y2_SMALL);
    char lives_txt[24]; snprintf(lives_txt,sizeof(lives_txt),"BALLS:%d",lives);
    y2_text_sized(p,472-y2_text_width(lives_txt,Y2_SMALL),5,lives_txt,0xF0F4F8,Y2_SMALL);
    if (volume_percent >= 0) {
        char volume_txt[24]; snprintf(volume_txt,sizeof(volume_txt),"VOL:%d%%",volume_percent);
        y2_text_sized(p,8,28,volume_txt,0xCBD5E1,Y2_SMALL);
    }
    for (int i=0;i<MAX_TARGETS;i++) if (targets[i].alive) draw_bottle(p,targets[i].seg,targets[i].z,targets[i].color);
    for (int i=0;i<8;i++) {
        float a0=paddle_angle-.42f+.84f*i/8, a1=paddle_angle-.42f+.84f*(i+1)/8;
        y2_line(p,CX+cosf(a0)*(R_NEAR-4),CY+sinf(a0)*(R_NEAR-4),CX+cosf(a1)*(R_NEAR-4),CY+sinf(a1)*(R_NEAR-4),11,0xEF4444);
    }
    float bx,by; project(ball.angle,ball.z,&bx,&by); float br=10.5f*(1-ball.z*.65f);
    if (br<3.5f) br=3.5f; y2_disc(p,bx,by,br,0xFFFFFF);
    if (state==SCREEN_GAME_OVER || state==SCREEN_LEVEL_CLEAR || state==SCREEN_PAUSED) {
        y2_shade(p,40,128,400,122,0xE60A192F); y2_line(p,40,128,440,128,2,th->accent); y2_line(p,40,250,440,250,2,th->accent);
        if (state==SCREEN_GAME_OVER) { draw_centered_text(p,146,"GAME OVER",0xEF4444,Y2_LARGE); draw_centered_text(p,206,"Select: Retry | Back: Menu",0xF0F4F8,Y2_SMALL); }
        else if (state==SCREEN_LEVEL_CLEAR) { char msg[32]; snprintf(msg,sizeof(msg),"LEVEL %d CLEAR!",level); draw_centered_text(p,146,msg,0x22C55E,Y2_LARGE); draw_centered_text(p,206,"Press Select for next level",0xF0F4F8,Y2_SMALL); }
        else { draw_centered_text(p,146,"PAUSED",th->accent,Y2_LARGE); draw_centered_text(p,206,"Select: Resume | Back: Menu",0xF0F4F8,Y2_SMALL); }
    }
    y2_present(p);
}
int main(void) {
    y2_program *p=y2_open(); if (!p) return 1;
    volume_percent=y2_volume(p,0);
    load_highscore(p); draw_frame(p); int64_t last_ms=y2_ms();
    bool quit = false;
    for (;;) {
        y2_event e=y2_wait(p,(!y2_lit(p) || state==SCREEN_PAUSED)?-1:16);
        bool button_seen = false;
        bool redraw_seen = e.kind==Y2_REDRAW;
        for (;;) {
            if (e.kind==Y2_END) { quit=true; break; }
            if (e.kind==Y2_PRESSED) {
                button_seen=true;
                if (e.button==Y2_VOLUME_DOWN) change_volume(p,-5);
                else if (e.button==Y2_VOLUME_UP) change_volume(p,5);
                else if (state==SCREEN_TITLE) {
                    if (e.button==Y2_BACK) { quit=true; break; }
                    else if (e.button==Y2_WHEEL_ON && selected_start_level<MAX_LEVEL) selected_start_level++;
                    else if (e.button==Y2_WHEEL_BACK && selected_start_level>1) selected_start_level--;
                    else if (e.button==Y2_NEXT) { selected_start_level+=10; if(selected_start_level>MAX_LEVEL) selected_start_level=MAX_LEVEL; }
                    else if (e.button==Y2_PREVIOUS) { selected_start_level-=10; if(selected_start_level<1) selected_start_level=1; }
                    else if (e.button==Y2_PLAY) { sound_enabled=!sound_enabled; if(!sound_enabled) close_audio(); }
                    else if (e.button==Y2_SELECT) start_at_level(selected_start_level);
                } else if (e.button==Y2_BACK) {
                    if(state==SCREEN_PLAYING) state=SCREEN_PAUSED;
                    else { selected_start_level=level; state=SCREEN_TITLE; close_audio(); }
                } else if ((e.button==Y2_WHEEL_ON || e.button==Y2_NEXT) && state==SCREEN_PLAYING) paddle_angle=wrap_angle(paddle_angle+.19f);
                else if ((e.button==Y2_WHEEL_BACK || e.button==Y2_PREVIOUS) && state==SCREEN_PLAYING) paddle_angle=wrap_angle(paddle_angle-.19f);
                else if (e.button==Y2_SELECT || e.button==Y2_PLAY) {
                    if(state==SCREEN_GAME_OVER) start_at_level(level);
                    else if(state==SCREEN_LEVEL_CLEAR) { level++; if(level>MAX_LEVEL) level=MAX_LEVEL; state=SCREEN_PLAYING; init_level(); reset_ball(); }
                    else if(state==SCREEN_PAUSED) state=SCREEN_PLAYING;
                    else state=SCREEN_PAUSED;
                }
            } else if (e.kind==Y2_REDRAW) redraw_seen=true;
            e=y2_wait(p,0);
            if (e.kind==Y2_NOTHING) break;
        }
        if (quit) break;
        if (!y2_lit(p)) {
            if (state==SCREEN_PLAYING) state=SCREEN_PAUSED;
            close_audio();
            last_ms=y2_ms();
            continue;
        }
        if (state==SCREEN_PAUSED) {
            if (button_seen) draw_frame(p);
        } else if (state==SCREEN_TITLE) {
            pump_audio(p);
            if (button_seen || redraw_seen) draw_frame(p);
        } else {
            int64_t now=y2_ms(); float dt=(float)(now-last_ms)/1000.0f; if(dt>.05f) dt=.05f; last_ms=now;
            pump_audio(p); update_game(p,dt); draw_frame(p);
        }
    }
    close_audio(); save_highscore(p); y2_close(p); return 0;
}
