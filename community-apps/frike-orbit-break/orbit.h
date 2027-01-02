#ifndef ORBIT_H
#define ORBIT_H
#include <stdint.h>
enum { WIDTH = 480, HEIGHT = 360, LEVELS = 6, COLS = 11, ROWS = 7 };
enum { READY, PLAY, PAUSED, CLEAR, LOST, WON };
enum { START = 1, BAT = 2, BRICK = 4, BONUS = 8, MISS = 16, WIN = 32, WALL = 64 };
void init_game(int record);
void action(void);
void pause_game(void);
void steer(int delta);
void aim(int x);
void tick(int direction);
int state(void);
int score(void);
int record(void);
int level(void);
int sound_events(void);
uint32_t *render(void);
void frame_span(int y,int *lo,int *hi);
int paddle_moving(void);
#endif
