/* A part of this program in a process of its own. Songs, pictures and skins come from anywhere: a damaged one can end
 * that process, never the app. */
#ifndef WORK_H
#define WORK_H
#include <stdbool.h>
#include <sys/types.h>
typedef struct { pid_t pid; int out; } work;
/* `input` becomes its stdin, `second` (or -1) its descriptor 3; `out` is what it writes. `aside`: others go first. */
bool work_start(work *, char *const args[], int input, int second, bool aside);
int work_end(work *);                    /* waits; its exit status, -1 when it was killed */
void work_kill(work *);
#endif
