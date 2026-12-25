#ifndef TW_FILESYNC_H
#define TW_FILESYNC_H

#include <stdio.h>

/* The two file calls that differ between POSIX and Windows. Both return 0 on
 * success. */
int tw_file_sync(FILE *fh);                             /* push to the disk */
int tw_file_replace(const char *from, const char *to);  /* rename over */

#endif /* TW_FILESYNC_H */
