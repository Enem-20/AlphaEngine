#pragma once

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static inline int isalnum(int c) { return isdigit(c) || isalpha(c); }
static inline int iscntrl(int c) { return (unsigned)c < 32 || c == 127; }
static inline int strcoll(const char* l, const char* r) { return strcmp(l, r); }
static inline size_t strcspn(const char* text, const char* reject) {
    const char* end = strpbrk(text, reject);
    return end ? (size_t)(end - text) : strlen(text);
}
static inline unsigned long strtoul(const char* s, char** end, int base) {
    return (unsigned long)strtoll(s, end, base);
}

#define EXIT_FAILURE 1
static inline void exit(int code) { (void)code; abort(); }

double strtod(const char* text, char** end);
