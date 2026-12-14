/* Line framing shared by QNX guardian and STM32 firmware: "<payload>*CC\n", CC = CRC-8 (poly 0x07) in hex. */
#ifndef FRAME_H
#define FRAME_H
#include <stddef.h>
#include <stdint.h>

uint8_t crc8(const char *s, size_t n);
/* Writes "<payload>*CC\n" into buf. Returns length, or -1 if it does not fit. */
int frame_seal(char *buf, size_t cap, const char *payload);
/* Verifies a received line (without '\n') and strips the "*CC". Returns 0 if valid, -1 otherwise. */
int frame_check(char *line);

#endif
