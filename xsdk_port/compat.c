#include "krnl_usbd.h"
#include <stdarg.h>

extern int _vsnprintf(char* buffer, size_t count, const char* format, va_list args);
extern ULONGLONG KeQueryInterruptTime(VOID);
extern VOID ExTerminateThread(DWORD exit_code);

/* This plugin's notification worker uses only kernel/XAM calls, with no CRT
 * thread-local state to initialize. The kernel supplies (routine, context). */
VOID XapiThreadStartup(PTHREAD_START_FN_K routine, PVOID context) {
    routine(context);
    ExTerminateThread(0);
}

/* Minimal freestanding helpers; avoid pulling newlib's POSIX layer into the
 * Xbox kernel plugin. */
void* memcpy(void* destination, const void* source, size_t count) {
    unsigned char* dst = (unsigned char*)destination;
    const unsigned char* src = (const unsigned char*)source;
    for (size_t i = 0; i < count; ++i) dst[i] = src[i];
    return destination;
}

void* memmove(void* destination, const void* source, size_t count) {
    unsigned char* dst = (unsigned char*)destination;
    const unsigned char* src = (const unsigned char*)source;
    if (dst < src) {
        for (size_t i = 0; i < count; ++i) dst[i] = src[i];
    } else if (dst > src) {
        while (count) { --count; dst[count] = src[count]; }
    }
    return destination;
}

int memcmp(const void* left, const void* right, size_t count) {
    const unsigned char* a = (const unsigned char*)left;
    const unsigned char* b = (const unsigned char*)right;
    for (size_t i = 0; i < count; ++i) {
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    }
    return 0;
}

int strcmp(const char* left, const char* right) {
    while (*left && *left == *right) { ++left; ++right; }
    return (unsigned char)*left < (unsigned char)*right ? -1 :
           (unsigned char)*left > (unsigned char)*right ? 1 : 0;
}

char* strstr(const char* text, const char* needle) {
    const char* start = text;
    if (!*needle) return (char*)text;
    while (*start) {
        const char* a = start;
        const char* b = needle;
        while (*a && *b && *a == *b) { ++a; ++b; }
        if (!*b) return (char*)start;
        ++start;
    }
    return NULL;
}

size_t strlen(const char* text) {
    const char* end = text;
    while (*end) ++end;
    return (size_t)(end - text);
}

int vsnprintf(char* buffer, size_t count, const char* format, va_list args) {
    return _vsnprintf(buffer, count, format, args);
}

void* memset(void* destination, int value, size_t count) {
    unsigned char* bytes = (unsigned char*)destination;
    while (count != 0u) {
        *bytes++ = (unsigned char)value;
        --count;
    }
    return destination;
}

int RtlVsnprintf(char* buffer, size_t count, const char* format, va_list args) {
    return _vsnprintf(buffer, count, format, args);
}

int RtlSnprintf(char* buffer, size_t count, const char* format, ...) {
    int result;
    va_list args;
    va_start(args, format);
    result = RtlVsnprintf(buffer, count, format, args);
    va_end(args);
    return result;
}

VOID RtlInitAnsiString(PANSI_STRING destination, const char* source) {
    size_t length = 0;
    while (source[length] != '\0' && length < 0xFFFFu) {
        ++length;
    }
    destination->Length = (USHORT)length;
    destination->MaximumLength = (USHORT)(length + 1u);
    destination->Buffer = (PCHAR)source;
}

DWORD GetTickCount(VOID) {
    /* Monotonic uptime, unaffected by changing the dashboard's clock. */
    return (DWORD)(KeQueryInterruptTime() / 10000u);
}

int strncmp(const char* left, const char* right, size_t count) {
    while (count != 0u) {
        unsigned char a = (unsigned char)*left++;
        unsigned char b = (unsigned char)*right++;
        if (a != b) return a < b ? -1 : 1;
        if (a == 0u) return 0;
        --count;
    }
    return 0;
}
