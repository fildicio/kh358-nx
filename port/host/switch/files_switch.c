/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* files.h on the Switch: the same guarantees as files_win.c -- a save file is written so that it
 * is always either the whole old one or the whole new one, whatever stops the process. The paths
 * are UTF-8 (the FAT volume's), as everywhere in the port outside Windows' wide strings.
 *
 * The card's FAT renames a file only to a name that is free: it does not rename over the old one,
 * as Windows' MoveFileEx does. So the new file, once whole on the disk, is renamed under
 * "<path>.new" (a free name), the old one is removed, and the new one takes its name. Should the
 * process stop between the last two, the whole new one waits beside the missing file, and is put
 * in its place by the next read or write of it (finish_save). The ".tmp" is the file being
 * written: possibly half of it, and never renamed in. */
#include "../app/files.h"

#include <switch.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* present_deko3d.cpp: on the Switch stderr reaches no console, this reaches the SD card */
void log_present(const char *format, ...);
void khdays_rom_file_cache_written(const char *path); /* runtime/core/rom.cpp: the file cache */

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

/* Whether a file is there. */
static int exists(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return 0;
    }
    fclose(file);
    return 1;
}

/* The whole new file of a save that stopped between the old one's removal and the new one's
 * taking its name (khdays_host_write_file_atomic), put in its place. */
static void finish_save(const char *path)
{
    char whole[1024];
    if (strlen(path) + 8 >= sizeof(whole)) {
        return;
    }
    snprintf(whole, sizeof(whole), "%s.new", path);
    if (exists(path) || !exists(whole)) {
        return;
    }
    if (rename(whole, path) == 0) {
        log_present("host: the new %s, left beside it by a save that stopped, is in its place", path);
    }
}

int khdays_host_write_file_atomic(const char *path, const void *data, size_t size)
{
    static int told_replace;
    char temp[1024], whole[1024];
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
    snprintf(whole, sizeof(whole), "%s.new", path);
    make_folders(path);
    finish_save(path);
    file = fopen(temp, "wb");
    if (file == NULL) {
        fprintf(stderr, "host: cannot write beside %s (%s)\n", path, strerror(errno));
        log_present("host: cannot write beside %s (%s)", path, strerror(errno));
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
    /* whole on the disk: under the name the last step renames in (an earlier save's ".new" is
     * whole too; finish_save has put it in its place were its file missing) */
    if (ok) {
        remove(whole);
        if (rename(temp, whole) != 0) {
            fprintf(stderr, "host: cannot set the new %s beside it (%s)\n", path, strerror(errno));
            log_present("host: cannot set the new %s beside it (%s)", path, strerror(errno));
            ok = 0;
        }
    }
    if (ok && rename(whole, path) != 0) {
        const int reason = errno;
        /* the old file is what the card would not let the new one replace: it goes first, and the
         * new one is renamed in after it */
        if (!told_replace) {
            told_replace = 1;
            log_present("host: the card's FAT does not rename the new %s over the old one (%s): the old one is removed first",
                        path, strerror(reason));
        }
        remove(path);
        if (rename(whole, path) != 0) {
            fprintf(stderr, "host: cannot put the new %s in place (%s)\n", path, strerror(errno));
            log_present("host: cannot put the new %s in place (%s)", path, strerror(errno));
            ok = 0; /* the whole new one stays beside it: finish_save's */
        }
    }
    if (ok) {
        /* the FAT keeps what it changed in its folders until the card is told: a save's name and
         * length are on the card before the game is told it is saved */
        fsdevCommitDevice("sdmc");
        khdays_rom_file_cache_written(path); /* FILECACHE: a written file is never read kept */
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
        finish_save(path);
        file = fopen(path, "rb");
        if (file == NULL) {
            return -1;
        }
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
