#include <stddef.h>

void *memset(void *dst, int value, size_t n)
{
    unsigned char *p = dst;

    while (n--)
        *p++ = (unsigned char)value;

    return dst;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;

    while (n--)
        *d++ = *s++;

    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a;
    const unsigned char *q = b;

    while (n--) {
        if (*p != *q)
            return (int)*p - (int)*q;

        ++p;
        ++q;
    }

    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0;

    while (s[n])
        ++n;

    return n;
}