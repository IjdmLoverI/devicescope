#include "xlsx_checked_rewind.h"

#ifdef _MSC_VER
static __declspec(thread) int failed = 0;
#else
static __thread int failed = 0;
#endif

void ds_checked_rewind(FILE* file) {
    /* rewind() would clear the error. */
    if (fflush(file) != 0 || ferror(file)) {
        failed = 1;
    }
    rewind(file);
}

int ds_take_rewind_failure(void) {
    const int result = failed;
    failed = 0;
    return result;
}
