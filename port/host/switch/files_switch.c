/* files.h on the Switch: the same guarantees as files_win.c -- a save file is written so that it
 * is always either the whole old one or the whole new one, whatever stops the process. The paths
 * are UTF-8 (the FAT volume's), as everywhere in the port outside Windows' wide strings. */
#include "../app/files.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Creates the folders above `path` that are missing. */
static void make_folders(const char *path)
{
    char copy[1024];
    size_t length = strlen(path);
    if (length >= sizeof(copy)) {
        return;
    }
    memcpy(copy, path, length + 1);
    for (char *c = copy + 1; *c != '\0'; ++c) {
        if (*c == '/' || *c == '\\') {
            const char keep = *c;
            *c = '\0';
            mkdir(copy, 0777);
            *c = keep;
        }
    }
}

int khdays_host_write_file_atomic(const char *path, const void *data, size_t size)
{
    char temp[1024];
    FILE *file;
    const unsigned char *at = (const unsigned char *)data;
    size_t left = size;
    int ok;
    if (strlen(path) + 32 >= sizeof(temp)) {
        fprintf(stderr, "host: the file name %s cannot be used\n", path);
        return 0;
    }
    /* the temporary file is beside it, named after this process, so two copies never share one */
    snprintf(temp, sizeof(temp), "%s.%lu.tmp", path, (unsigned long)getpid());
    make_folders(path);
    file = fopen(temp, "wb");
    if (file == NULL) {
        fprintf(stderr, "host: cannot write beside %s (%s)\n", path, strerror(errno));
        return 0;
    }
    while (left > 0) {
        const size_t done = fwrite(at, 1, left, file);
        if (done == 0) {
            break;
        }
        at += done;
        left -= done;
    }
    fflush(file);
    ok = left == 0 && fsync(fileno(file)) == 0;
    fclose(file);
    if (ok && rename(temp, path) != 0) {
        fprintf(stderr, "host: cannot put the new %s in place (%s)\n", path, strerror(errno));
        ok = 0;
    }
    if (!ok) {
        remove(temp);
    }
    return ok;
}

long khdays_host_read_file(const char *path, void *data, size_t room)
{
    FILE *file = fopen(path, "rb");
    size_t read;
    if (file == NULL) {
        return -1;
    }
    read = fread(data, 1, room, file);
    fclose(file);
    return (long)read;
}

void khdays_host_local_time(int *hour, int *minute, int *second)
{
    time_t now = time(NULL);
    struct tm local;
    if (localtime_r(&now, &local) == NULL) {
        *hour = *minute = *second = 0;
        return;
    }
    *hour = local.tm_hour;
    *minute = local.tm_min;
    *second = local.tm_sec;
}
