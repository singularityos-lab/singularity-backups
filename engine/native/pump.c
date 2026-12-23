#define _GNU_SOURCE
#include "files.h"

#include <errno.h>
#include <fcntl.h>
#include <sodium.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHUNK (1024 * 1024)
#define EXTRA crypto_secretstream_xchacha20poly1305_ABYTES
#define HEADER crypto_secretstream_xchacha20poly1305_HEADERBYTES
#define FINAL crypto_secretstream_xchacha20poly1305_TAG_FINAL
#define MESSAGE crypto_secretstream_xchacha20poly1305_TAG_MESSAGE

typedef crypto_secretstream_xchacha20poly1305_state stream_state;

static const unsigned char magic[4] = {'S', 'B', 'K', '1'};

typedef struct {
    unsigned char data_key[32];
    unsigned char name_key[32];
} keys;

/* How a step or an opening ended. */
enum { GOOD, READ_FAILED, WRITE_FAILED, DAMAGED };

enum { PLAIN, SEAL, UNSEAL };

typedef struct {
    int input;
    int output;
    int kind;
    int done;
    int last;
    stream_state state;
    crypto_hash_sha256_state sum;
    unsigned char *buffer;
    unsigned char *other;
} pump;

static keys *keys_of(uint64_t handle) { return (keys *)(uintptr_t)handle; }

static pump *pump_of(uint64_t handle) { return (pump *)(uintptr_t)handle; }

static void hex_text(const unsigned char *data, size_t length, fdn_string *text)
{
    char room[129];
    sodium_bin2hex(room, sizeof room, data, length);
    backups_give(text, room, strlen(room));
}

int32_t backups_crypto_ready(void) { return sodium_init() >= 0; }

int32_t backups_salt_size(void) { return crypto_pwhash_SALTBYTES; }

uint64_t backups_default_ops(void) { return crypto_pwhash_OPSLIMIT_INTERACTIVE; }

uint64_t backups_default_memory(void) { return crypto_pwhash_MEMLIMIT_INTERACTIVE; }

void backups_random(void *data, uint64_t length) { randombytes_buf(data, length); }

/* Makes the keys of a repository from its passphrase, 0 when there is not enough memory. */
uint64_t backups_keys_derive(const fdn_string *passphrase, const void *salt, uint64_t ops, uint64_t memory)
{
    static const char context[crypto_kdf_CONTEXTBYTES + 1] = "sbackups";
    unsigned char master[32];
    keys *made = sodium_malloc(sizeof *made);
    if (!made)
        return 0;
    if (crypto_pwhash(master, sizeof master, passphrase->data ? passphrase->data : "", passphrase->length, salt, ops, (size_t)memory,
                      crypto_pwhash_ALG_ARGON2ID13) != 0) {
        sodium_free(made);
        return 0;
    }
    crypto_kdf_derive_from_key(made->data_key, 32, 1, context, master);
    crypto_kdf_derive_from_key(made->name_key, 32, 2, context, master);
    sodium_memzero(master, sizeof master);
    return (uint64_t)(uintptr_t)made;
}

void backups_keys_free(uint64_t handle)
{
    if (handle)
        sodium_free(keys_of(handle));
}

void backups_object_name(uint64_t handle, const fdn_string *digest, fdn_string *name)
{
    unsigned char hash[32];
    crypto_generichash(hash, sizeof hash, (const unsigned char *)digest->data, digest->length, keys_of(handle)->name_key, 32);
    hex_text(hash, sizeof hash, name);
}

uint64_t backups_sealed_size(uint64_t length)
{
    uint64_t chunks = length ? (length + CHUNK - 1) / CHUNK : 1;
    return sizeof magic + HEADER + length + chunks * EXTRA;
}

/* Seals the bytes into a buffer of backups_sealed_size bytes. */
void backups_seal(uint64_t handle, const void *plain, uint64_t length, void *sealed)
{
    stream_state state;
    unsigned char *out = sealed;
    const unsigned char *in = plain;
    memcpy(out, magic, sizeof magic);
    out += sizeof magic;
    crypto_secretstream_xchacha20poly1305_init_push(&state, out, keys_of(handle)->data_key);
    out += HEADER;
    uint64_t offset = 0;
    for (;;) {
        uint64_t n = length - offset < CHUNK ? length - offset : CHUNK;
        int last = offset + n >= length;
        crypto_secretstream_xchacha20poly1305_push(&state, out, NULL, n ? in + offset : NULL, n, NULL, 0, last ? FINAL : MESSAGE);
        out += n + EXTRA;
        offset += n;
        if (last)
            break;
    }
    sodium_memzero(&state, sizeof state);
}

/* Opens sealed bytes into a buffer as large as them. Returns the length, or -1 when they are damaged. */
int64_t backups_unseal(uint64_t handle, const void *sealed, uint64_t length, void *plain)
{
    const unsigned char *in = sealed;
    unsigned char *out = plain;
    stream_state state;
    uint64_t offset = sizeof magic + HEADER;
    if (length < offset + EXTRA || memcmp(in, magic, sizeof magic) != 0)
        return -1;
    if (crypto_secretstream_xchacha20poly1305_init_pull(&state, in + sizeof magic, keys_of(handle)->data_key) != 0)
        return -1;
    int64_t total = 0;
    int whole = 0;
    while (offset < length && !whole) {
        uint64_t n = length - offset < CHUNK + EXTRA ? length - offset : CHUNK + EXTRA;
        unsigned long long made = 0;
        unsigned char tag = 0;
        if (crypto_secretstream_xchacha20poly1305_pull(&state, out + total, &made, &tag, in + offset, n, NULL, 0) != 0)
            break;
        total += (int64_t)made;
        offset += n;
        if (tag == FINAL) {
            whole = offset == length;
            break;
        }
    }
    sodium_memzero(&state, sizeof state);
    return whole ? total : -1;
}

static void pump_free(pump *p)
{
    if (p->input >= 0)
        close(p->input);
    if (p->output >= 0)
        close(p->output);
    sodium_memzero(&p->state, sizeof p->state);
    free(p->buffer);
    free(p->other);
    free(p);
}

static pump *pump_new(int kind)
{
    pump *p = calloc(1, sizeof *p);
    if (!p)
        abort();
    p->input = -1;
    p->output = -1;
    p->kind = kind;
    p->buffer = malloc(CHUNK + EXTRA);
    p->other = kind == PLAIN ? NULL : malloc(CHUNK + EXTRA);
    if (!p->buffer || (kind != PLAIN && !p->other))
        abort();
    crypto_hash_sha256_init(&p->sum);
    return p;
}

/* Prepares to read a file; an empty target only reads. The target is new when exclusive, else it is emptied. Returns 0 and the
   errno when it cannot be opened, with which end failed. */
uint64_t backups_pump_open(const fdn_string *source, int32_t follow, const fdn_string *target, int32_t exclusive, int32_t kind,
                           uint64_t handle, int32_t *stage, int32_t *code)
{
    pump *p = pump_new(kind);
    char *from = backups_path(source), *to = backups_path(target);
    *stage = GOOD;
    p->input = open(from, O_RDONLY | O_CLOEXEC | (follow ? 0 : O_NOFOLLOW));
    if (p->input < 0) {
        *code = errno;
        *stage = READ_FAILED;
    } else if (*to) {
        p->output = open(to, O_WRONLY | O_CREAT | O_CLOEXEC | (exclusive ? O_EXCL : O_TRUNC), 0600);
        if (p->output < 0) {
            *code = errno;
            *stage = WRITE_FAILED;
        }
    }
    if (*stage == GOOD && kind == SEAL) {
        unsigned char header[HEADER];
        crypto_secretstream_xchacha20poly1305_init_push(&p->state, header, keys_of(handle)->data_key);
        int failed = backups_write_all(p->output, magic, sizeof magic);
        if (!failed)
            failed = backups_write_all(p->output, header, sizeof header);
        if (failed) {
            *code = failed;
            *stage = WRITE_FAILED;
        }
    }
    if (*stage == GOOD && kind == UNSEAL) {
        unsigned char head[sizeof magic + HEADER];
        if (backups_read_full(p->input, head, sizeof head) != (int64_t)sizeof head || memcmp(head, magic, sizeof magic) != 0 ||
            crypto_secretstream_xchacha20poly1305_init_pull(&p->state, head + sizeof magic, keys_of(handle)->data_key) != 0)
            *stage = DAMAGED;
    }
    free(from);
    free(to);
    if (*stage != GOOD) {
        pump_free(p);
        return 0;
    }
    return (uint64_t)(uintptr_t)p;
}

/* Goes on with a copy that was cut short: reads what the target holds and gives how much. A target that cannot be used is
   removed and gives -1. */
int64_t backups_pump_resume(uint64_t handle, const fdn_string *target, uint64_t size)
{
    pump *p = pump_of(handle);
    char *to = backups_path(target);
    int done = open(to, O_RDWR | O_CLOEXEC);
    int64_t have = 0, n = 0;
    if (done >= 0) {
        while ((n = backups_read_full(done, p->buffer, CHUNK)) > 0) {
            crypto_hash_sha256_update(&p->sum, p->buffer, (unsigned long long)n);
            have += n;
        }
    }
    if (done >= 0 && have <= (int64_t)size && lseek(p->input, (off_t)have, SEEK_SET) == (off_t)have) {
        p->output = done;
    } else {
        if (done >= 0)
            close(done);
        unlink(to);
        crypto_hash_sha256_init(&p->sum);
        lseek(p->input, 0, SEEK_SET);
        have = -1;
    }
    free(to);
    return have;
}

/* Makes the target of a copy that did not go on. Returns 0 or an errno. */
int32_t backups_pump_create(uint64_t handle, const fdn_string *target)
{
    pump *p = pump_of(handle);
    char *to = backups_path(target);
    p->output = open(to, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    int code = p->output < 0 ? errno : 0;
    free(to);
    return code;
}

static int64_t step_failed(int32_t *stage, int32_t *code, int how, int error)
{
    *stage = how;
    *code = error;
    return -1;
}

/* Moves one piece and returns how many plain bytes it held, 0 at the end or -1 when it failed. */
int64_t backups_pump_step(uint64_t handle, int32_t *stage, int32_t *code)
{
    pump *p = pump_of(handle);
    int failed;
    if (p->done)
        return 0;
    if (p->kind == PLAIN) {
        ssize_t n;
        do
            n = read(p->input, p->buffer, CHUNK);
        while (n < 0 && errno == EINTR);
        if (n < 0)
            return step_failed(stage, code, READ_FAILED, errno);
        crypto_hash_sha256_update(&p->sum, p->buffer, (unsigned long long)n);
        if (p->output >= 0 && (failed = backups_write_all(p->output, p->buffer, (size_t)n)))
            return step_failed(stage, code, WRITE_FAILED, failed);
        p->done = n == 0;
        return n;
    }
    if (p->kind == SEAL) {
        int64_t n = backups_read_full(p->input, p->buffer, CHUNK);
        if (n < 0)
            return step_failed(stage, code, READ_FAILED, (int)-n);
        int last = n < CHUNK;
        unsigned long long made = 0;
        crypto_hash_sha256_update(&p->sum, p->buffer, (unsigned long long)n);
        crypto_secretstream_xchacha20poly1305_push(&p->state, p->other, &made, p->buffer, (unsigned long long)n, NULL, 0,
                                                   last ? FINAL : MESSAGE);
        if ((failed = backups_write_all(p->output, p->other, (size_t)made)))
            return step_failed(stage, code, WRITE_FAILED, failed);
        p->done = last;
        return n;
    }
    int64_t n = backups_read_full(p->input, p->buffer, CHUNK + EXTRA);
    if (n < (int64_t)EXTRA)
        return step_failed(stage, code, DAMAGED, 0);
    unsigned long long made = 0;
    unsigned char tag = 0;
    if (crypto_secretstream_xchacha20poly1305_pull(&p->state, p->other, &made, &tag, p->buffer, (unsigned long long)n, NULL, 0) != 0)
        return step_failed(stage, code, DAMAGED, 0);
    crypto_hash_sha256_update(&p->sum, p->other, made);
    if (p->output >= 0 && (failed = backups_write_all(p->output, p->other, (size_t)made)))
        return step_failed(stage, code, WRITE_FAILED, failed);
    if (tag == FINAL) {
        unsigned char more;
        if (backups_read_full(p->input, &more, 1) != 0)
            return step_failed(stage, code, DAMAGED, 0);
        p->done = 1;
    } else if (n < (int64_t)(CHUNK + EXTRA)) {
        return step_failed(stage, code, DAMAGED, 0);
    }
    return (int64_t)made;
}

int32_t backups_pump_done(uint64_t handle) { return pump_of(handle)->done; }

int32_t backups_pump_mode(uint64_t handle, uint32_t mode) { return fchmod(pump_of(handle)->output, (mode_t)mode) == 0 ? 0 : errno; }

int32_t backups_pump_mtime(uint64_t handle, int64_t moment)
{
    struct timespec time = {.tv_sec = moment / 1000000000, .tv_nsec = moment % 1000000000};
    struct timespec times[2] = {time, time};
    return futimens(pump_of(handle)->output, times) == 0 ? 0 : errno;
}

int32_t backups_pump_sync(uint64_t handle) { return fsync(pump_of(handle)->output) == 0 ? 0 : errno; }

/* Closes the files; the digest is of the plain bytes that went by. */
void backups_pump_close(uint64_t handle, fdn_string *digest)
{
    unsigned char hash[crypto_hash_sha256_BYTES];
    pump *p = pump_of(handle);
    crypto_hash_sha256_final(&p->sum, hash);
    hex_text(hash, sizeof hash, digest);
    pump_free(p);
}
