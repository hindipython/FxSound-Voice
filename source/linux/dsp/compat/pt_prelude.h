/* FxSound for Linux - forced include for the original DSP engine sources. AGPL-3.0.
 * System headers first, then make "long" 32-bit like on Windows (LLP64): the engine
 * overlays long on float arrays (params, state, audio buffers) and needs sizeof(long) == 4. */
#ifndef PT_PRELUDE_H
#define PT_PRELUDE_H
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <float.h>
#include <limits.h>
#include <time.h>
#include <ctype.h>
#include <wchar.h>
#include <wctype.h>
#include <malloc.h>
#include <sys/types.h>
#include <sys/stat.h>
#ifdef __cplusplus
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cwchar>
#include <string>
#include <new>
#include <atomic>
#endif
#define long int
#endif
