// libc.c: the C library of brayer's web demos (wasm32, no C library):
// what brayer's core calls (web/free/libc.h). Memory and strings in C; the
// functions wasm has as instructions (sqrt, floor, ceil, trunc, fabs)
// through avcc's builtins; the rest is JavaScript's Math, by number,
// through one import (env.br_math), in the order of Core3's c3w_math.
//   avcc -target wasm32-wasi -ffreestanding -nostdlib -Iweb/free -c web/free/libc.c
#include "libc.h"

double br_math(int32_t op, double x, double y);
enum { M_SIN, M_COS, M_TAN, M_ASIN, M_ACOS, M_ATAN, M_ATAN2, M_EXP, M_LOG, M_LOG2, M_LOG10, M_POW,
       M_CBRT, M_HYPOT, M_SINH, M_COSH, M_TANH, M_EXPM1, M_LOG1P, M_FMOD, M_SQRT };

void *memcpy(void *d, void const *s, size_t n)
{
    unsigned char *a = d;
    unsigned char const *b = s;
    if (!(((uintptr_t)a | (uintptr_t)b | n) & 3)) {   // words, when everything is aligned
        uint32_t *wa = (uint32_t *)a;
        uint32_t const *wb = (uint32_t const *)b;
        for (n /= 4; n--;) *wa++ = *wb++;
        return d;
    }
    while (n--) *a++ = *b++;
    return d;
}

void *memmove(void *d, void const *s, size_t n)
{
    unsigned char *a = d;
    unsigned char const *b = s;
    if (a < b) while (n--) *a++ = *b++;
    else for (a += n, b += n; n--;) *--a = *--b;
    return d;
}

void *memset(void *d, int c, size_t n)
{
    unsigned char *a = d;
    if (!c && !(((uintptr_t)a | n) & 3)) {
        uint32_t *w = (uint32_t *)a;
        for (n /= 4; n--;) *w++ = 0;
        return d;
    }
    while (n--) *a++ = (unsigned char)c;
    return d;
}

int memcmp(void const *x, void const *y, size_t n)
{
    unsigned char const *a = x, *b = y;
    for (; n; n--, a++, b++)
        if (*a != *b) return *a - *b;
    return 0;
}

size_t strlen(char const *s)
{
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(char const *a, char const *b)
{
    while (*a && *a == *b) a++, b++;
    return (unsigned char)*a - (unsigned char)*b;
}

char *strcat(char *d, char const *s)
{
    char *p = d + strlen(d);
    while ((*p++ = *s++)) {}
    return d;
}

char *strstr(char const *h, char const *n)
{
    size_t k = strlen(n);
    for (; *h; h++)
        if (!memcmp(h, n, k)) return (char *)h;
    return k ? 0 : (char *)h;
}

double sqrt(double x) { return __builtin_sqrt(x); }
double floor(double x) { return __builtin_floor(x); }
double ceil(double x) { return __builtin_ceil(x); }
double fabs(double x) { return __builtin_fabs(x); }
float sqrtf(float x) { return __builtin_sqrtf(x); }
float floorf(float x) { return __builtin_floorf(x); }
float ceilf(float x) { return __builtin_ceilf(x); }
float truncf(float x) { return __builtin_truncf(x); }
float fabsf(float x) { return __builtin_fabsf(x); }
float fminf(float a, float b) { return a < b ? a : b; }
float fmaxf(float a, float b) { return a > b ? a : b; }
float roundf(float x) { return x < 0 ? -floorf(-x + 0.5f) : floorf(x + 0.5f); }
// to nearest, ties to even (wasm rounds so): 2^23 added and taken away
long lrintf(float x)
{
    float a = fabsf(x);
    if (a >= 8388608.0f) return (long)x;
    float r = (a + 8388608.0f) - 8388608.0f;
    return (long)(x < 0 ? -r : r);
}

double sin(double x) { return br_math(M_SIN, x, 0); }
double cos(double x) { return br_math(M_COS, x, 0); }
double tan(double x) { return br_math(M_TAN, x, 0); }
double acos(double x) { return br_math(M_ACOS, x, 0); }
double atan2(double y, double x) { return br_math(M_ATAN2, y, x); }
double exp(double x) { return br_math(M_EXP, x, 0); }
double log(double x) { return br_math(M_LOG, x, 0); }
double pow(double x, double y) { return br_math(M_POW, x, y); }
double fmod(double x, double y) { return br_math(M_FMOD, x, y); }
float sinf(float x) { return (float)br_math(M_SIN, x, 0); }
float cosf(float x) { return (float)br_math(M_COS, x, 0); }
float tanf(float x) { return (float)br_math(M_TAN, x, 0); }
float asinf(float x) { return (float)br_math(M_ASIN, x, 0); }
float acosf(float x) { return (float)br_math(M_ACOS, x, 0); }
float atanf(float x) { return (float)br_math(M_ATAN, x, 0); }
float atan2f(float y, float x) { return (float)br_math(M_ATAN2, y, x); }
float expf(float x) { return (float)br_math(M_EXP, x, 0); }
float exp2f(float x) { return (float)br_math(M_POW, 2, x); }
float logf(float x) { return (float)br_math(M_LOG, x, 0); }
float log2f(float x) { return (float)br_math(M_LOG2, x, 0); }
float powf(float x, float y) { return (float)br_math(M_POW, x, y); }
float fmodf(float x, float y) { return (float)br_math(M_FMOD, x, y); }
