/* FxSound for Linux - per-instance in-memory registry for the engine. AGPL-3.0. */
#ifndef PT_COMPAT_H
#define PT_COMPAT_H
#include <wchar.h>

enum { PT_REG_MAX = 128, PT_REG_KEY = 128, PT_REG_VAL = 32 };
struct pt_reg_entry { wchar_t key[PT_REG_KEY], val[PT_REG_VAL]; };
struct pt_reg { int n; pt_reg_entry e[PT_REG_MAX]; };

/* Select the registry for engine calls made by this thread. */
void pt_reg_use(pt_reg *r);
#endif
