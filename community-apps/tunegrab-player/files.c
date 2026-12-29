#define _GNU_SOURCE
#include "files.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

char app_dir[256], data_dir[256];
static y2_program *program;

bool files_start(y2_program *p) {
    const char *data = getenv("Y2_PROGRAM_DATA");
    program = p;
    return data && getcwd(app_dir, sizeof(app_dir)) && snprintf(data_dir, sizeof(data_dir), "%s", data) < (int)sizeof(data_dir);
}
static bool again(int *tries) {
    struct timespec t = {.tv_nsec = 10000000};
    if (errno != EAGAIN || ++*tries > 200) return false;
    nanosleep(&t, NULL);
    return true;
}
int files_open(const char *name) {
    int fd, tries = 0;
    do fd = y2_open_file(program, name); while (fd < 0 && again(&tries));
    return fd;
}
int files_list(const char *name, y2_entry **entries) {
    int count, tries = 0;
    do count = y2_list(program, name, entries); while (count < 0 && again(&tries));
    return count;
}
bool files_stored(const char *name) { return !strncmp(name, "sd/", 3) || !strncmp(name, "internal/", 9); }
int files_cover(const char *song) {
    static const char *const names[] = {"cover.jpg", "folder.jpg", "Cover.jpg", "Folder.jpg", "cover.png", "front.jpg"};
    char path[500];
    const char *slash = strrchr(song, '/');
    int fd = -1;
    for (size_t i = 0; slash && fd < 0 && i < sizeof(names) / sizeof(*names); i++) {
        if (snprintf(path, sizeof(path), "%.*s/%s", (int)(slash - song), song, names[i]) < (int)sizeof(path)) fd = files_open(path);
    }
    return fd;
}
bool files_read(const char *name, size_t most, bytes *to) {
    struct stat s;
    int fd = files_stored(name) ? files_open(name) : open(name, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return false;
    bool good = !fstat(fd, &s) && S_ISREG(s.st_mode) && s.st_size >= 0 && (uint64_t)s.st_size <= most;
    char part[16384];
    for (ssize_t n; good && (n = read(fd, part, sizeof(part))) != 0;) {
        if (n < 0) { if (errno != EINTR) good = false; continue; }
        good = to->size + (size_t)n <= most && bytes_add(to, part, (size_t)n);
    }
    close(fd);
    return good && to->data;
}
