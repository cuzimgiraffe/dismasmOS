#include "string.h"

/* Return null-terminated string length */
size_t strlen(const char *str) {
    size_t len = 0;
    while (str[len]) {
        len++;
    }
    return len;
}

/* Compare two strings lexicographically */
int strcmp(const char *s1, const char *s2) {
    while (*s1 && (*s1 == *s2)) {
        s1++;
        s2++;
    }
    return *(const unsigned char *)s1 - *(const unsigned char *)s2;
}

/* Compare up to n characters */
int strncmp(const char *s1, const char *s2, size_t n) {
    while (n && *s1 && (*s1 == *s2)) {
        s1++;
        s2++;
        n--;
    }
    if (n == 0) {
        return 0;
    }
    return *(const unsigned char *)s1 - *(const unsigned char *)s2;
}

/* Copy source string to dest */
char *strcpy(char *dest, const char *src) {
    char *d = dest;
    while ((*d++ = *src++));
    return dest;
}

/* Append source string to dest */
char *strcat(char *dest, const char *src) {
    char *d = dest;
    while (*d) {
        d++;
    }
    while ((*d++ = *src++));
    return dest;
}

/* Append up to n characters */
char *strncat(char *dest, const char *src, size_t n) {
    char *d = dest;
    while (*d) {
        d++;
    }
    while (n-- && *src) {
        *d++ = *src++;
    }
    *d = '\0';
    return dest;
}

/* Copy n bytes with zero-pad */
char *strncpy(char *dest, const char *src, size_t n) {
    size_t i;
    for (i = 0; i < n && src[i] != '\0'; i++) {
        dest[i] = src[i];
    }
    for (; i < n; i++) {
        dest[i] = '\0';
    }
    return dest;
}

/* Find substring inside haystack */
char *strstr(const char *haystack, const char *needle) {
    if (!*needle) {
        return (char *)haystack;
    }
    for (; *haystack; haystack++) {
        if (*haystack == *needle) {
            const char *h = haystack;
            const char *n = needle;
            while (*h && *n && *h == *n) {
                h++;
                n++;
            }
            if (!*n) {
                return (char *)haystack;
            }
        }
    }
    return NULL;
}

/* Locate first character occurrence */
char *strchr(const char *s, int c) {
    while (*s != (char)c) {
        if (!*s++) {
            return NULL;
        }
    }
    return (char *)s;
}

/* Fill memory buffer with byte */
void *memset(void *s, int c, size_t n) {
    unsigned char *p = (unsigned char *)s;
    while (n--) {
        *p++ = (unsigned char)c;
    }
    return s;
}

/* Copy memory bytes to dest */
void *memcpy(void *dest, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) {
        *d++ = *s++;
    }
    return dest;
}

/* Convert signed int to decimal */
void itoa(int n, char *str) {
    int i = 0;
    int is_neg = 0;
    uint32_t u;

    if (n == 0) {
        str[i++] = '0';
        str[i] = '\0';
        return;
    }

    /* Handle INT_MIN without overflow */
    if (n < 0) {
        is_neg = 1;
        u = (uint32_t)(-(n + 1)) + 1U;
    } else {
        u = (uint32_t)n;
    }

    while (u != 0) {
        str[i++] = (char)((u % 10U) + '0');
        u /= 10U;
    }

    if (is_neg) {
        str[i++] = '-';
    }

    str[i] = '\0';

    /* Reverse generated digit string */
    int start = 0;
    int end = i - 1;
    while (start < end) {
        char temp = str[start];
        str[start] = str[end];
        str[end] = temp;
        start++;
        end--;
    }
}

/* Convert unsigned 64-bit to hex */
void utoa_hex(uint64_t n, char *str) {
    char digits[] = "0123456789ABCDEF";
    char buf[17];
    int i = 0;
    if (n == 0) {
        str[0] = '0';
        str[1] = '\0';
        return;
    }
    while (n > 0) {
        buf[i++] = digits[n & 0xF];
        n >>= 4;
    }
    for (int j = 0; j < i; j++) {
        str[j] = buf[i - 1 - j];
    }
    str[i] = '\0';
}

/* Check ASCII whitespace character */
int isspace(char c) {
    return (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f');
}

/* Check ASCII alphabetic character */
int isalpha(char c) {
    return ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'));
}

/* Convert uppercase ASCII to lowercase */
int tolower(int c) {
    if (c >= 'A' && c <= 'Z') {
        return c + ('a' - 'A');
    }
    return c;
}
