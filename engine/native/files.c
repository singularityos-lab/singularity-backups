#define _GNU_SOURCE
#include "files.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/xattr.h>
#include <unistd.h>

char *backups_path(const fdn_string *text)
{
    char *copy = strndup(text->data ? text->data : "", text->length);
    if (!copy)
        abort();
    return copy;
}

void backups_give(fdn_string *result, const char *data, size_t length)
{
    fdn_string view = fdn_string_static(data, length);
    fdn_string fresh = foundation_runtime_string_copy(&view);
    fdn_string_drop(result);
    *result = fresh;
}

int backups_write_all(int fd, const void *data, size_t length)
{
    size_t offset = 0;
    while (offset < length) {
        ssize_t n = write(fd, (const char *)data + offset, length - offset);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return errno;
        }
        offset += (size_t)n;
    }
    return 0;
}

int64_t backups_read_full(int fd, void *data, size_t length)
{
    size_t got = 0;
    while (got < length) {
        ssize_t n = read(fd, (char *)data + got, length - got);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -(int64_t)errno;
        if (n == 0)
            break;
        got += (size_t)n;
    }
    return (int64_t)got;
}

/* Reads what a path is. The kind is 1 for a file, 2 for a folder, 3 for a link and 0 for the rest. */
int32_t backups_stat(const fdn_string *path, int32_t follow, int32_t *kind, uint32_t *mode, uint64_t *size, int64_t *mtime,
                     uint64_t *links, uint64_t *blocks, uint64_t *inode, uint32_t *owner)
{
    struct stat st;
    char *name = backups_path(path);
    int failed = follow ? stat(name, &st) : lstat(name, &st);
    int code = failed ? errno : 0;
    free(name);
    if (failed)
        return code;
    *kind = S_ISREG(st.st_mode) ? 1 : S_ISDIR(st.st_mode) ? 2 : S_ISLNK(st.st_mode) ? 3 : 0;
    *mode = (uint32_t)(st.st_mode & 07777);
    *size = (uint64_t)st.st_size;
    *mtime = (int64_t)st.st_mtim.tv_sec * 1000000000 + (int64_t)st.st_mtim.tv_nsec;
    *links = (uint64_t)st.st_nlink;
    *blocks = (uint64_t)st.st_blocks;
    *inode = (uint64_t)st.st_ino;
    *owner = (uint32_t)st.st_uid;
    return 0;
}

int32_t backups_mkdir(const fdn_string *path, uint32_t mode)
{
    char *name = backups_path(path);
    int code = mkdir(name, (mode_t)mode) == 0 ? 0 : errno;
    free(name);
    return code;
}

int32_t backups_mkdirs(const fdn_string *path, uint32_t mode)
{
    char *name = backups_path(path);
    int code = 0;
    struct stat st;
    for (char *at = name + 1; *name && code == 0; at++) {
        if (*at != '/' && *at != 0)
            continue;
        char kept = *at;
        *at = 0;
        if (mkdir(name, (mode_t)mode) != 0 && errno != EEXIST)
            code = errno;
        *at = kept;
        if (!kept)
            break;
    }
    if (code != 0 && stat(name, &st) == 0 && S_ISDIR(st.st_mode))
        code = 0;
    if (code == 0 && (stat(name, &st) != 0 || !S_ISDIR(st.st_mode)))
        code = ENOTDIR;
    free(name);
    return code;
}

int32_t backups_symlink(const fdn_string *target, const fdn_string *path)
{
    char *to = backups_path(target), *name = backups_path(path);
    int code = symlink(to, name) == 0 ? 0 : errno;
    free(to);
    free(name);
    return code;
}

int32_t backups_link(const fdn_string *from, const fdn_string *to)
{
    char *source = backups_path(from), *name = backups_path(to);
    int code = link(source, name) == 0 ? 0 : errno;
    free(source);
    free(name);
    return code;
}

int32_t backups_rename(const fdn_string *from, const fdn_string *to)
{
    char *source = backups_path(from), *name = backups_path(to);
    int code = rename(source, name) == 0 ? 0 : errno;
    free(source);
    free(name);
    return code;
}

int32_t backups_unlink(const fdn_string *path)
{
    char *name = backups_path(path);
    int code = unlink(name) == 0 ? 0 : errno;
    free(name);
    return code;
}

int32_t backups_chmod(const fdn_string *path, uint32_t mode)
{
    char *name = backups_path(path);
    int code = chmod(name, (mode_t)mode) == 0 ? 0 : errno;
    free(name);
    return code;
}

int32_t backups_set_mtime(const fdn_string *path, int64_t moment, int32_t follow)
{
    struct timespec time = {.tv_sec = moment / 1000000000, .tv_nsec = moment % 1000000000};
    struct timespec times[2] = {time, time};
    char *name = backups_path(path);
    int code = utimensat(AT_FDCWD, name, times, follow ? 0 : AT_SYMLINK_NOFOLLOW) == 0 ? 0 : errno;
    free(name);
    return code;
}

int32_t backups_read_link(const fdn_string *path, fdn_string *target)
{
    char *name = backups_path(path);
    size_t room = 256;
    int code = 0;
    while (code == 0) {
        char *data = malloc(room);
        if (!data)
            abort();
        ssize_t n = readlink(name, data, room);
        if (n < 0)
            code = errno;
        else if ((size_t)n < room)
            backups_give(target, data, (size_t)n);
        free(data);
        if (n < 0 || (size_t)n < room)
            break;
        room *= 2;
    }
    free(name);
    return code;
}

static int by_name(const void *left, const void *right)
{
    return strcmp(*(char *const *)left, *(char *const *)right);
}

/* Lists the names of a folder, in byte order when sorted, each one followed by a slash. */
int32_t backups_names(const fdn_string *path, int32_t sorted, fdn_string *names)
{
    char *name = backups_path(path);
    DIR *folder = opendir(name);
    int code = folder ? 0 : errno;
    free(name);
    if (!folder)
        return code;
    char **found = NULL;
    size_t count = 0, room = 0, total = 0;
    struct dirent *item;
    while ((item = readdir(folder))) {
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, ".."))
            continue;
        if (count == room) {
            room = room ? room * 2 : 64;
            found = realloc(found, room * sizeof *found);
            if (!found)
                abort();
        }
        found[count] = strdup(item->d_name);
        if (!found[count])
            abort();
        total += strlen(found[count++]) + 1;
    }
    closedir(folder);
    if (sorted && count > 1)
        qsort(found, count, sizeof *found, by_name);
    char *joined = malloc(total + 1), *at = joined;
    if (!joined)
        abort();
    for (size_t i = 0; i < count; i++) {
        size_t length = strlen(found[i]);
        memcpy(at, found[i], length);
        at[length] = '/';
        at += length + 1;
        free(found[i]);
    }
    backups_give(names, joined, total);
    free(joined);
    free(found);
    return 0;
}

static void remove_path(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0)
        return;
    if (!S_ISDIR(st.st_mode)) {
        unlink(path);
        return;
    }
    chmod(path, (st.st_mode & 07777) | 0700);
    DIR *folder = opendir(path);
    if (!folder)
        return;
    struct dirent *item;
    while ((item = readdir(folder))) {
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, ".."))
            continue;
        char *child = NULL;
        if (asprintf(&child, "%s/%s", path, item->d_name) < 0)
            abort();
        remove_path(child);
        free(child);
    }
    closedir(folder);
    rmdir(path);
}

/* Removes a file or a folder with all it holds, also what is read only. */
void backups_remove_tree(const fdn_string *path)
{
    char *name = backups_path(path);
    remove_path(name);
    free(name);
}

static double weigh(const char *path)
{
    double total = 0;
    DIR *folder = opendir(path);
    if (!folder)
        return 0;
    struct dirent *item;
    while ((item = readdir(folder))) {
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, ".."))
            continue;
        char *child = NULL;
        struct stat st;
        if (asprintf(&child, "%s/%s", path, item->d_name) < 0)
            abort();
        if (lstat(child, &st) == 0) {
            if (S_ISDIR(st.st_mode))
                total += weigh(child);
            else
                total += (double)st.st_blocks * 512 / (st.st_nlink > 1 ? (double)st.st_nlink : 1);
        }
        free(child);
    }
    closedir(folder);
    return total;
}

/* Adds up the space a folder takes; a file with several names counts once among them. */
double backups_weigh(const fdn_string *path)
{
    char *name = backups_path(path);
    double total = weigh(name);
    free(name);
    return total;
}

int32_t backups_space(const fdn_string *path, uint64_t *available, uint64_t *capacity)
{
    struct statvfs v;
    char *name = backups_path(path);
    int code = statvfs(name, &v) == 0 ? 0 : errno;
    free(name);
    if (code == 0) {
        *available = (uint64_t)v.f_bavail * v.f_frsize;
        *capacity = (uint64_t)v.f_blocks * v.f_frsize;
    }
    return code;
}

/* Takes the lock file of a repository. Returns the descriptor, -1 when it cannot be made or -2 when it is taken. */
int32_t backups_lock(const fdn_string *path)
{
    char *name = backups_path(path);
    int fd = open(name, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    free(name);
    if (fd < 0)
        return -1;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK) {
        close(fd);
        return -2;
    }
    return fd;
}

void backups_unlock(int32_t fd)
{
    flock(fd, LOCK_UN);
    close(fd);
}

void backups_error_text(int32_t code, fdn_string *text)
{
    char room[256] = "";
    const char *found = strerror_r(code, room, sizeof room);
    backups_give(text, found, strlen(found));
}

void backups_raw_text(const void *data, uint64_t length, fdn_string *text) { backups_give(text, length ? data : "", length); }

uint32_t backups_user(void) { return (uint32_t)getuid(); }

int32_t backups_process(void) { return (int32_t)getpid(); }

int64_t backups_list_attributes(const fdn_string *path, void *data, uint64_t length)
{
    char *name = backups_path(path);
    int64_t got = llistxattr(name, data, length);
    free(name);
    return got;
}

int64_t backups_get_attribute(const fdn_string *path, const fdn_string *attribute, void *data, uint64_t length)
{
    char *name = backups_path(path), *key = backups_path(attribute);
    int64_t got = lgetxattr(name, key, data, length);
    free(name);
    free(key);
    return got;
}

int32_t backups_set_attribute(const fdn_string *path, const fdn_string *attribute, const void *data, uint64_t length)
{
    char *name = backups_path(path), *key = backups_path(attribute);
    int code = lsetxattr(name, key, length ? data : "", length, 0) == 0 ? 0 : errno;
    free(name);
    free(key);
    return code;
}

/* Opens a buffered file, 0 when it cannot be opened. */
uint64_t backups_file_open(const fdn_string *path, int32_t writing)
{
    char *name = backups_path(path);
    FILE *file = fopen(name, writing ? "wbe" : "rbe");
    free(name);
    return (uint64_t)(uintptr_t)file;
}

int32_t backups_file_read(uint64_t handle, void *data, uint64_t at, uint64_t length)
{
    return fread((char *)data + at, 1, length, (FILE *)(uintptr_t)handle) == length;
}

int32_t backups_file_write(uint64_t handle, const void *data, uint64_t at, uint64_t length)
{
    return fwrite((const char *)data + at, 1, length, (FILE *)(uintptr_t)handle) == length;
}

/* Closes the file and tells whether all was written. */
int32_t backups_file_close(uint64_t handle)
{
    FILE *file = (FILE *)(uintptr_t)handle;
    if (!file)
        return 1;
    int good = fflush(file) == 0 && !ferror(file);
    return fclose(file) == 0 && good;
}

static int by_digest(const void *left, const void *right) { return memcmp(left, right, 64); }

/* Sorts records of 64 bytes. */
void backups_sort_digests(void *data, uint64_t count) { qsort(data, count, 64, by_digest); }
