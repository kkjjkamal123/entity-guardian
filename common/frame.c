#include "frame.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t crc8(const char *s, size_t n)
{
    uint8_t c = 0;
    while (n--) {
        c ^= (uint8_t)*s++;
        for (int i = 0; i < 8; i++)
            c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
    }
    return c;
}

int frame_seal(char *buf, size_t cap, const char *payload)
{
    int n = snprintf(buf, cap, "%s*%02X\n", payload, crc8(payload, strlen(payload)));
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

int frame_check(char *line)
{
    char *star = strrchr(line, '*');
    if (!star || strlen(star) != 3)
        return -1;
    char *end;
    unsigned long cc = strtoul(star + 1, &end, 16);
    if (*end || crc8(line, (size_t)(star - line)) != cc)
        return -1;
    *star = 0;
    return 0;
}
