/* SPDX-License-Identifier: BSD-3-Clause */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "modbus.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    uint8_t bits[258];
    uint8_t packed[32];
    unsigned int count, i;
    float (*getters[])(const uint16_t *) = {
        modbus_get_float_abcd, modbus_get_float_badc,
        modbus_get_float_cdab, modbus_get_float_dcba};
    void (*setters[])(float, uint16_t *) = {
        modbus_set_float_abcd, modbus_set_float_badc,
        modbus_set_float_cdab, modbus_set_float_dcba};

    if (size < 5)
        return 0;
    count = data[0];
    memset(packed, 0, sizeof(packed));
    memcpy(packed, data + 1, size - 1 < sizeof(packed) ? size - 1 : sizeof(packed));
    memset(bits, 0xCC, sizeof(bits));
    modbus_set_bits_from_bytes(bits, 1, count, packed);
    if (bits[0] != 0xCC || bits[count + 1] != 0xCC)
        abort();
    for (i = 0; i < count; i += 8) {
        unsigned int n = count - i < 8 ? count - i : 8;
        if (modbus_get_byte_from_bits(bits, 1 + i, n) !=
            (packed[i / 8] & ((1U << n) - 1)))
            abort();
    }
    modbus_set_bits_from_byte(bits, 1, data[1]);
    if (modbus_get_byte_from_bits(bits, 1, 8) != data[1])
        abort();
    for (i = 0; i < 4; i++) {
        uint16_t words[2];
        uint32_t original, actual;
        float input, output;
        memcpy(&original, data + 1, 4);
        /* NaN payloads may be canonicalized by the floating point ABI. */
        if ((original & 0x7F800000U) == 0x7F800000U)
            continue;
        memcpy(&input, &original, 4);
        setters[i](input, words);
        output = getters[i](words);
        memcpy(&actual, &output, 4);
        if (actual != original)
            abort();
    }
    return 0;
}
