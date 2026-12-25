#include "filesync.h"

#if defined(_WIN32)

#include <io.h>
#include <windows.h>

int tw_file_sync(FILE *fh)
{
    return _commit(_fileno(fh));
}

/* Windows' rename() refuses when the target exists. */
int tw_file_replace(const char *from, const char *to)
{
    return (MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0)
           ? 0 : -1;
}

#else

#include <unistd.h>

int tw_file_sync(FILE *fh)
{
    return fsync(fileno(fh));
}

int tw_file_replace(const char *from, const char *to)
{
    return rename(from, to);
}

#endif
