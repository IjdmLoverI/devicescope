/* libxlsxwriter keeps the rows in temporary files and ignores the errors of writing them: with a
 * full temporary folder it makes a damaged workbook and reports success. Every temporary file goes
 * through rewind() before it is read, so two files of the library are compiled with this header in
 * front, and rewind() looks for an error first. */
#pragma once

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

void ds_checked_rewind(FILE* file);
/* Not zero when writing failed in this thread since the last call. */
int ds_take_rewind_failure(void);

#ifdef __cplusplus
}
#elif defined(DS_REPLACE_REWIND)
#define rewind ds_checked_rewind
#endif
