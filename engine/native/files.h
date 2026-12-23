#ifndef SINGULARITY_BACKUPS_FILES_H
#define SINGULARITY_BACKUPS_FILES_H

#include <foundation/runtime.h>
#include <stddef.h>
#include <stdint.h>

/* Returns the text with a zero at its end; the caller frees it. */
char *backups_path(const fdn_string *text);

/* Gives a copy of the bytes to a text of the program. */
void backups_give(fdn_string *result, const char *data, size_t length);

/* Writes all the bytes, returns 0 or an errno. */
int backups_write_all(int fd, const void *data, size_t length);

/* Reads until the buffer is full or the file ends, returns the count or a negative errno. */
int64_t backups_read_full(int fd, void *data, size_t length);

#endif
