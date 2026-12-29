/* The pages, the wheel goes through lists, Select goes in, Back goes out, Play and Next work everywhere. */
#ifndef PAGES_H
#define PAGES_H
#include "look.h"
#include "y2ui.h"
scene new_scene(int layout, const char *title);
int list_page(y2_program *, scene *);                /* the row chosen, Y2_WENT_BACK or Y2_MUST_END; also below */
int menu_page(y2_program *, scene *under, const char *title, const char *body, const char *const *items, int count);
int text_page(y2_program *, const char *title, const char *text);
int playing_page(y2_program *);
/* The covers in a row; `row` names what stands there. */
int flow_page(y2_program *, int count, int start, void (*row)(void *, int, look_row *, char *detail, size_t), void *of);
#endif
