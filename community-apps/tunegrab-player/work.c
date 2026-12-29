#define _GNU_SOURCE
#include "work.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

bool work_start(work *w, char *const args[], int input, int second, bool aside) {
    int ends[2];
    *w = (work){.pid = -1, .out = -1};
    if (pipe2(ends, O_CLOEXEC)) return false;
    w->pid = fork();
    if (w->pid < 0) { close(ends[0]); close(ends[1]); return false; }
    if (!w->pid) {
        signal(SIGTERM, SIG_DFL);
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        struct rlimit none = {0, 0};
        setrlimit(RLIMIT_FSIZE, &none); setrlimit(RLIMIT_CORE, &none);       /* it only reads */
        if (aside) setpriority(PRIO_PROCESS, 0, 10);
        /* Out of the way of 0 to 3 first. */
        int in = fcntl(input, F_DUPFD, 10), out = fcntl(ends[1], F_DUPFD, 10), more = second < 0 ? -1 : fcntl(second, F_DUPFD, 10);
        if (dup2(in, 0) < 0 || dup2(out, 1) < 0) _exit(121);
        if (more < 0) close(3); else if (dup2(more, 3) < 0) _exit(121);
        for (int fd = 4; fd < 512; fd++) close(fd);
        execv("/proc/self/exe", args);
        _exit(127);
    }
    close(ends[1]);
    w->out = ends[0];
    fcntl(w->out, F_SETFL, O_NONBLOCK);
    return true;
}
int work_end(work *w) {
    int status = 0;
    if (w->pid <= 0) return -1;
    while (waitpid(w->pid, &status, 0) < 0 && errno == EINTR) { }
    close(w->out);
    w->pid = w->out = -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}
void work_kill(work *w) {
    if (w->pid <= 0) return;
    kill(w->pid, SIGKILL);
    work_end(w);
}
