#pragma once

#include <stdint.h>

// Pad after the value so each key=value token remains contiguous.
template<typename PutChar>
inline void write_gateway_header(PutChar put, uint32_t ms, const char *level,
                                 uint16_t tid, const char *source, uint32_t request)
{
    auto field = [&](const char *key, const char *value, unsigned width) {
        while (*key)
        {
            put(*key++);
        }
        unsigned length = 0;
        while (*value)
        {
            char c = *value++;
            bool identifier = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                              (c >= '0' && c <= '9') || c == '-' || c == '_';
            put(identifier ? c : '_');
            ++length;
        }
        while (length++ < width)
        {
            put(' ');
        }
        put(' ');
    };
    auto number = [&](const char *key, uint32_t value, unsigned width) {
        char digits[11];
        char *end = digits + sizeof(digits) - 1;
        *end = '\0';
        do
        {
            *--end = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value);
        field(key, end, width);
    };

    number("ms=", ms, 10);
    field("level=", level, 5);
    number("tid=", tid, 5);
    field("src=", source, 24);
    number("req=", request, 10);
}
