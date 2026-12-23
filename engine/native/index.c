#define _GNU_SOURCE
#include "files.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/* The index is the serialized form of an array of (ayyutxsay): path, kind, mode, size, time, digest and link target. */

typedef struct {
    FILE *file;
    uint64_t body;
    uint64_t *ends;
    size_t count;
    size_t room;
} writer;

typedef struct {
    const unsigned char *data;
    size_t length;
    int width;
    uint64_t body;
    uint32_t count;
    uint32_t *slots;
    uint32_t mask;
    uint32_t *next;
    uint32_t *heads;
    uint32_t *tails;
} index_file;

typedef struct {
    const unsigned char *path;
    const unsigned char *digest;
    const unsigned char *target;
    size_t path_size;
    size_t digest_size;
    size_t target_size;
    unsigned char kind;
    uint32_t mode;
    uint64_t size;
    int64_t mtime;
} record;

typedef struct {
    FILE *items;
    FILE *table;
    int width;
    uint64_t body;
    uint64_t count;
    uint64_t at;
    uint64_t start;
    unsigned char *buffer;
    size_t room;
} digests;

static int width_for(uint64_t body, uint64_t offsets)
{
    if (body + offsets <= UINT8_MAX)
        return 1;
    if (body + 2 * offsets <= UINT16_MAX)
        return 2;
    return body + 4 * offsets <= UINT32_MAX ? 4 : 8;
}

static int width_of(uint64_t total) { return total <= UINT8_MAX ? 1 : total <= UINT16_MAX ? 2 : total <= UINT32_MAX ? 4 : 8; }

static uint64_t read_number(const unsigned char *data, int width)
{
    uint64_t value = 0;
    for (int i = 0; i < width; i++)
        value |= (uint64_t)data[i] << (8 * i);
    return value;
}

static void write_number(unsigned char *data, uint64_t value, int width)
{
    for (int i = 0; i < width; i++)
        data[i] = (unsigned char)(value >> (8 * i));
}

static uint64_t aligned(uint64_t at, uint64_t step) { return (at + step - 1) / step * step; }

static int zeros(const unsigned char *data, uint64_t from, uint64_t to)
{
    while (from < to)
        if (data[from++])
            return 0;
    return 1;
}

/* Takes an item apart. Returns 0 when it is not in the one form a writer makes. */
static int parse(const unsigned char *data, uint64_t length, record *item)
{
    if (length < 4)
        return 0;
    int width = width_of(length);
    if (length < (uint64_t)width * 2)
        return 0;
    uint64_t rest = length - (uint64_t)width * 2;
    uint64_t path_end = read_number(data + length - width, width);
    uint64_t digest_end = read_number(data + rest, width);
    if (path_end >= rest || digest_end > rest || width_for(rest, 2) != width)
        return 0;
    uint64_t mode_at = aligned(path_end + 1, 4), size_at = aligned(mode_at + 4, 8), digest_at = size_at + 16;
    if (digest_at >= digest_end || !zeros(data, path_end + 1, mode_at) || !zeros(data, mode_at + 4, size_at))
        return 0;
    if (memchr(data + digest_at, 0, digest_end - digest_at) != data + digest_end - 1)
        return 0;
    item->path = data;
    item->path_size = path_end;
    item->kind = data[path_end];
    item->mode = (uint32_t)read_number(data + mode_at, 4);
    item->size = read_number(data + size_at, 8);
    item->mtime = (int64_t)read_number(data + size_at + 8, 8);
    item->digest = data + digest_at;
    item->digest_size = digest_end - digest_at - 1;
    item->target = data + digest_end;
    item->target_size = rest - digest_end;
    return 1;
}

/* A byte string without a zero at its end counts as empty. */
static size_t text_size(const unsigned char *data, size_t length)
{
    return length && data[length - 1] == 0 ? strlen((const char *)data) : 0;
}

uint64_t backups_index_new(const fdn_string *path)
{
    char *name = backups_path(path);
    FILE *file = fopen(name, "we");
    free(name);
    if (!file)
        return 0;
    writer *w = calloc(1, sizeof *w);
    if (!w)
        abort();
    w->file = file;
    return (uint64_t)(uintptr_t)w;
}

void backups_index_add(uint64_t handle, const fdn_string *path, uint8_t kind, uint32_t mode, uint64_t size, int64_t mtime,
                       const fdn_string *digest, const fdn_string *target)
{
    writer *w = (writer *)(uintptr_t)handle;
    uint64_t path_end = path->length + 1, mode_at = aligned(path_end + 1, 4), size_at = aligned(mode_at + 4, 8);
    uint64_t digest_at = size_at + 16, digest_end = digest_at + digest->length + 1, rest = digest_end + target->length + 1;
    int width = width_for(rest, 2);
    unsigned char *item = calloc(1, rest + (uint64_t)width * 2);
    if (!item)
        abort();
    if (path->length)
        memcpy(item, path->data, path->length);
    item[path_end] = kind;
    write_number(item + mode_at, mode, 4);
    write_number(item + size_at, size, 8);
    write_number(item + size_at + 8, (uint64_t)mtime, 8);
    if (digest->length)
        memcpy(item + digest_at, digest->data, digest->length);
    if (target->length)
        memcpy(item + digest_end, target->data, target->length);
    write_number(item + rest, digest_end, width);
    write_number(item + rest + width, path_end, width);
    for (; w->body % 8; w->body++)
        fputc(0, w->file);
    fwrite(item, 1, rest + (uint64_t)width * 2, w->file);
    w->body += rest + (uint64_t)width * 2;
    free(item);
    if (w->count == w->room) {
        w->room = w->room ? w->room * 2 : 256;
        w->ends = realloc(w->ends, w->room * sizeof *w->ends);
        if (!w->ends)
            abort();
    }
    w->ends[w->count++] = w->body;
}

uint64_t backups_index_added(uint64_t handle) { return ((writer *)(uintptr_t)handle)->count; }

/* Ends the file and frees the writer. Returns whether all was written. */
int32_t backups_index_finish(uint64_t handle)
{
    writer *w = (writer *)(uintptr_t)handle;
    int width = width_for(w->body, w->count);
    unsigned char cell[8];
    for (size_t i = 0; i < w->count; i++) {
        write_number(cell, w->ends[i], width);
        fwrite(cell, 1, (size_t)width, w->file);
    }
    int good = fflush(w->file) == 0 && !ferror(w->file);
    if (fclose(w->file) != 0)
        good = 0;
    free(w->ends);
    free(w);
    return good;
}

static uint32_t hash_text(const unsigned char *text, size_t length)
{
    uint32_t hash = 5381;
    for (size_t i = 0; i < length; i++)
        hash = hash * 33 + text[i];
    return hash;
}

static void item_at(const index_file *f, uint32_t i, record *item)
{
    uint64_t start = i ? aligned(read_number(f->data + f->body + (uint64_t)(i - 1) * f->width, f->width), 8) : 0;
    uint64_t end = read_number(f->data + f->body + (uint64_t)i * f->width, f->width);
    parse(f->data + start, end - start, item);
}

static int whole(index_file *f)
{
    if (f->length == 0)
        return 1;
    f->width = width_of(f->length);
    if (f->length < (size_t)f->width)
        return 0;
    f->body = read_number(f->data + f->length - f->width, f->width);
    if (f->body > f->length || (f->length - f->body) % (uint64_t)f->width || f->body == f->length)
        return 0;
    uint64_t count = (f->length - f->body) / (uint64_t)f->width, start = 0;
    if (count > INT32_MAX || width_for(f->body, count) != f->width)
        return 0;
    for (uint64_t i = 0; i < count; i++) {
        uint64_t end = read_number(f->data + f->body + i * (uint64_t)f->width, f->width), at = aligned(start, 8);
        record item;
        if (end < at || end > f->body || !zeros(f->data, start, at) || !parse(f->data + at, end - at, &item))
            return 0;
        start = end;
    }
    f->count = (uint32_t)count;
    return 1;
}

static void build_slots(index_file *f)
{
    uint32_t capacity = 16;
    while (capacity < f->count * 2)
        capacity <<= 1;
    f->slots = calloc(capacity, sizeof *f->slots);
    if (!f->slots)
        abort();
    f->mask = capacity - 1;
    for (uint32_t i = 0; i < f->count; i++) {
        record item;
        item_at(f, i, &item);
        uint32_t h = hash_text(item.path, text_size(item.path, item.path_size)) & f->mask;
        while (f->slots[h])
            h = (h + 1) & f->mask;
        f->slots[h] = i + 1;
    }
}

/* Opens an index. Returns 0, an errno, or -1 when it is damaged. */
int32_t backups_index_open(const fdn_string *path, uint64_t *handle)
{
    char *name = backups_path(path);
    int fd = open(name, O_RDONLY | O_CLOEXEC);
    struct stat st;
    int code = fd < 0 || fstat(fd, &st) != 0 ? errno : 0;
    free(name);
    if (code) {
        if (fd >= 0)
            close(fd);
        return code;
    }
    index_file *f = calloc(1, sizeof *f);
    if (!f)
        abort();
    f->length = (size_t)st.st_size;
    if (f->length) {
        void *data = mmap(NULL, f->length, PROT_READ, MAP_PRIVATE, fd, 0);
        if (data == MAP_FAILED)
            code = errno;
        else
            f->data = data;
    }
    close(fd);
    if (!code && !whole(f))
        code = -1;
    if (code) {
        if (f->data)
            munmap((void *)f->data, f->length);
        free(f);
        return code;
    }
    build_slots(f);
    *handle = (uint64_t)(uintptr_t)f;
    return 0;
}

void backups_index_close(uint64_t handle)
{
    index_file *f = (index_file *)(uintptr_t)handle;
    if (!f)
        return;
    if (f->data)
        munmap((void *)f->data, f->length);
    free(f->slots);
    free(f->next);
    free(f->heads);
    free(f->tails);
    free(f);
}

int32_t backups_index_size(uint64_t handle) { return (int32_t)((index_file *)(uintptr_t)handle)->count; }

int32_t backups_index_find(uint64_t handle, const fdn_string *path)
{
    index_file *f = (index_file *)(uintptr_t)handle;
    const unsigned char *wanted = (const unsigned char *)path->data;
    uint32_t h = hash_text(wanted, path->length) & f->mask;
    for (; f->slots[h]; h = (h + 1) & f->mask) {
        record item;
        item_at(f, f->slots[h] - 1, &item);
        if (text_size(item.path, item.path_size) == path->length && memcmp(item.path, wanted, path->length) == 0)
            return (int32_t)f->slots[h] - 1;
    }
    return -1;
}

void backups_index_fields(uint64_t handle, int32_t i, uint8_t *kind, uint32_t *mode, uint64_t *size, int64_t *mtime)
{
    record item;
    item_at((index_file *)(uintptr_t)handle, (uint32_t)i, &item);
    *kind = item.kind;
    *mode = item.mode;
    *size = item.size;
    *mtime = item.mtime;
}

/* Gives the path with 0, the digest with 1 and the link target with 2. */
void backups_index_text(uint64_t handle, int32_t i, int32_t which, fdn_string *text)
{
    record item;
    item_at((index_file *)(uintptr_t)handle, (uint32_t)i, &item);
    if (which == 0)
        backups_give(text, (const char *)item.path, text_size(item.path, item.path_size));
    else if (which == 1)
        backups_give(text, (const char *)item.digest, item.digest_size);
    else
        backups_give(text, (const char *)item.target, text_size(item.target, item.target_size));
}

static size_t parent_size(const unsigned char *path, size_t length)
{
    const unsigned char *slash = length ? memrchr(path, '/', length) : NULL;
    return slash ? (size_t)(slash - path) : 0;
}

static uint32_t child_slot(const index_file *f, const unsigned char *folder, size_t length)
{
    uint32_t h = hash_text(folder, length) & f->mask;
    for (; f->heads[h]; h = (h + 1) & f->mask) {
        record item;
        item_at(f, f->heads[h] - 1, &item);
        size_t size = parent_size(item.path, text_size(item.path, item.path_size));
        if (size == length && memcmp(item.path, folder, length) == 0)
            break;
    }
    return h;
}

/* Returns the first entry of a folder, -1 for none. */
int32_t backups_index_first(uint64_t handle, const fdn_string *folder)
{
    index_file *f = (index_file *)(uintptr_t)handle;
    if (!f->heads) {
        f->heads = calloc((size_t)f->mask + 1, sizeof *f->heads);
        f->tails = calloc((size_t)f->mask + 1, sizeof *f->tails);
        f->next = calloc((size_t)f->count + 1, sizeof *f->next);
        if (!f->heads || !f->tails || !f->next)
            abort();
        for (uint32_t i = 0; i < f->count; i++) {
            record item;
            item_at(f, i, &item);
            uint32_t h = child_slot(f, item.path, parent_size(item.path, text_size(item.path, item.path_size)));
            if (f->heads[h])
                f->next[f->tails[h] - 1] = i + 1;
            else
                f->heads[h] = i + 1;
            f->tails[h] = i + 1;
        }
    }
    return (int32_t)f->heads[child_slot(f, (const unsigned char *)folder->data, folder->length)] - 1;
}

/* Returns the entry after another one in the same folder, -1 at the end. */
int32_t backups_index_next(uint64_t handle, int32_t i) { return (int32_t)((index_file *)(uintptr_t)handle)->next[i] - 1; }

static void digests_free(digests *d)
{
    if (d->items)
        fclose(d->items);
    if (d->table)
        fclose(d->table);
    free(d->buffer);
    free(d);
}

/* Walks the digests of an index without keeping it in memory. Returns 0 when the file is damaged. */
uint64_t backups_digests_open(const fdn_string *path)
{
    char *name = backups_path(path);
    digests *d = calloc(1, sizeof *d);
    unsigned char cell[8];
    if (!d)
        abort();
    d->items = fopen(name, "rbe");
    d->table = fopen(name, "rbe");
    free(name);
    if (!d->items || !d->table || fseeko(d->items, 0, SEEK_END) != 0)
        goto damaged;
    off_t total = ftello(d->items);
    if (total > 0) {
        d->width = width_of((uint64_t)total);
        if (total < d->width || fseeko(d->table, total - d->width, SEEK_SET) != 0 || fread(cell, 1, (size_t)d->width, d->table) != (size_t)d->width)
            goto damaged;
        d->body = read_number(cell, d->width);
        if (d->body > (uint64_t)total || ((uint64_t)total - d->body) % (uint64_t)d->width)
            goto damaged;
        d->count = ((uint64_t)total - d->body) / (uint64_t)d->width;
        fseeko(d->table, (off_t)d->body, SEEK_SET);
        fseeko(d->items, 0, SEEK_SET);
    }
    d->room = 4096;
    d->buffer = malloc(d->room);
    if (!d->buffer)
        abort();
    return (uint64_t)(uintptr_t)d;
damaged:
    digests_free(d);
    return 0;
}

/* Gives the next digest. Returns 1, 0 at the end or -1 when the file is damaged. */
int32_t backups_digests_next(uint64_t handle, fdn_string *digest)
{
    digests *d = (digests *)(uintptr_t)handle;
    unsigned char cell[8];
    record item;
    if (d->at == d->count)
        return 0;
    if (fread(cell, 1, (size_t)d->width, d->table) != (size_t)d->width)
        return -1;
    uint64_t end = read_number(cell, d->width), skip = aligned(d->start, 8) - d->start;
    if (end < d->start + skip || end > d->body)
        return -1;
    if (skip)
        fseeko(d->items, (off_t)skip, SEEK_CUR);
    size_t length = (size_t)(end - d->start - skip);
    if (length > d->room) {
        free(d->buffer);
        d->room = length;
        d->buffer = malloc(length);
        if (!d->buffer)
            abort();
    }
    if (fread(d->buffer, 1, length, d->items) != length || !parse(d->buffer, length, &item))
        return -1;
    backups_give(digest, (const char *)item.digest, item.digest_size);
    d->start = end;
    d->at++;
    return 1;
}

void backups_digests_close(uint64_t handle) { digests_free((digests *)(uintptr_t)handle); }
