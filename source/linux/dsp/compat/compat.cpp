/* FxSound for Linux - runtime shims for the original DSP engine. AGPL-3.0. */
#include "windows.h"
#include "reg.h"
#include "compat.h"
#include "pstr.h"

/* 24-bit packed I/O (Comwave.cpp): fxdsp always feeds 32-bit float, so never reached. */
int pwav24BitToFloat(char *, float *, long, int) { return NOT_OKAY_NO_BREAK; }
int pwavFloatTo24Bit(float *, char *, long, int) { return NOT_OKAY_NO_BREAK; }

/* Used by mth helpers that fxdsp never calls; plain C conversions are enough. */
int pstrConvertToWideCharString(char *s, wchar_t *w, int n) { return mbstowcs(w, s, n) == (size_t)-1 ? NOT_OKAY_NO_BREAK : OKAY; }
int pstrConvertWideCharStringToAnsiCharString(wchar_t *w, char *s, int n) { return wcstombs(s, w, n) == (size_t)-1 ? NOT_OKAY_NO_BREAK : OKAY; }

/* Only used to detect Windows media players in dfxpUniversalCheckParentCompatibility(). */
int pstrCalcLocationOfStrInStr_Wide(wchar_t *, wchar_t *, int, int *ip_location, int *ip_found)
{
	*ip_location = -1;
	*ip_found = IS_FALSE;
	return OKAY;
}

/* MS-style wide printf on glibc: %s/%c take wchar_t (-> %ls/%lc), %S/%C take char,
 * and "l" before an integer conversion is dropped because long is int in the engine. */
int pt_vswprintf(wchar_t *buf, size_t n, const wchar_t *fmt, va_list ap)
{
	wchar_t f[512];
	size_t j = 0;
	for (size_t i = 0; fmt[i] && j < 500; i++) {
		f[j++] = fmt[i];
		if (fmt[i] != L'%')
			continue;
		if (fmt[i + 1] == L'%') {
			f[j++] = fmt[++i];
			continue;
		}
		while (fmt[i + 1] && wcschr(L"-+ #0123456789.*", fmt[i + 1]) && j < 500)
			f[j++] = fmt[++i];
		wchar_t c = fmt[i + 1];
		if (c == L'l' && fmt[i + 2] && wcschr(L"diouxX", fmt[i + 2])) {
			i++; /* drop the l */
		} else if (c == L's' || c == L'c') {
			f[j++] = L'l';
		} else if (c == L'S' || c == L'C') {
			f[j++] = c == L'S' ? L's' : L'c';
			i++;
		}
	}
	f[j] = 0;
	return vswprintf(buf, n, f, ap);
}

/* In-memory registry. The engine keeps its "session" (knob/button values, EQ) in the
 * Windows registry and reads it on every buffer, so this must be allocation-free.
 * One table per fxdsp instance, selected per thread by pt_reg_use(). */
static thread_local pt_reg *cur __attribute__((tls_model("initial-exec")));

void pt_reg_use(pt_reg *r) { cur = r; }

static pt_reg_entry *find(const wchar_t *key)
{
	for (int i = 0; cur && i < cur->n; i++)
		if (!wcscmp(cur->e[i].key, key))
			return &cur->e[i];
	return NULL;
}

int regCreateKey_Wide(int, wchar_t *key, wchar_t *data)
{
	if (!cur || !key || !data || wcslen(key) >= PT_REG_KEY || wcslen(data) >= PT_REG_VAL)
		return NOT_OKAY_NO_BREAK;
	pt_reg_entry *e = find(key);
	if (!e) {
		if (cur->n == PT_REG_MAX)
			return NOT_OKAY_NO_BREAK;
		e = &cur->e[cur->n++];
		wcscpy(e->key, key);
	}
	wcscpy(e->val, data);
	return OKAY;
}

int regReadKey_Wide(int, wchar_t *key, int *exists, wchar_t *data, unsigned long size)
{
	pt_reg_entry *e = key ? find(key) : NULL;
	*exists = e != NULL && size > wcslen(e->val);
	if (*exists)
		wcscpy(data, e->val);
	return OKAY;
}
