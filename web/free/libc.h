// libc.h: the few C library functions brayer and its web demos use, for
// wasm32 without a C library (avcc -ffreestanding -nostdlib -Iweb/free).
// Defined in web/free/libc.c; the math the browser already has comes from
// one import, env.br_math(op, x, y) (the page's: web/demo.js).
#ifndef BR_FREE_LIBC_H
#define BR_FREE_LIBC_H
#include <stddef.h>
#include <stdint.h>
void *memcpy(void *, void const *, size_t);
void *memmove(void *, void const *, size_t);
void *memset(void *, int, size_t);
int memcmp(void const *, void const *, size_t);
size_t strlen(char const *);
int strcmp(char const *, char const *);
char *strcat(char *, char const *);
char *strstr(char const *, char const *);
long lrintf(float);
void *malloc(size_t);   // (the program's: web/demo.c)
void free(void *);
float sqrtf(float), sinf(float), cosf(float), tanf(float), asinf(float), acosf(float), atanf(float);
float atan2f(float, float), expf(float), logf(float), powf(float, float), fmodf(float, float);
float fminf(float, float), fmaxf(float, float);
float floorf(float), ceilf(float), fabsf(float), roundf(float), truncf(float), exp2f(float), log2f(float);
double sqrt(double), sin(double), cos(double), tan(double), acos(double), atan2(double, double);
double exp(double), log(double), pow(double, double), floor(double), ceil(double), fabs(double), fmod(double, double);
#define INFINITY (__builtin_inff())
#define NAN (__builtin_nanf(""))
#define isnan(x) ((x) != (x))
#define isinf(x) ((x) == INFINITY || (x) == -INFINITY)
#define isfinite(x) (!isnan(x) && !isinf(x))
#endif
