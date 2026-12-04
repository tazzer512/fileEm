/* bzip2 built with BZ_NO_STDIO (cmake/Libarchive.cmake) leaves this to the program. bzip2 calls it only when its own
 * state is inconsistent (an assertion; damaged input is reported to libarchive as BZ_DATA_ERROR instead), and going
 * on from there is unsafe: stop, as bzip2's stdio build does (it prints a message and exits). */
#include <stdlib.h>

void bz_internal_error(int errcode);

void bz_internal_error(int errcode) {
    (void)errcode;
    abort();
}
