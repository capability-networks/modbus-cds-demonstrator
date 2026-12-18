#pragma once

#define LIBMODBUS_VERSION_MAJOR 3
#define LIBMODBUS_VERSION_MINOR 2
#define LIBMODBUS_VERSION_MICRO 0
#define LIBMODBUS_VERSION 3.2.0
#define LIBMODBUS_VERSION_STRING "3.2.0"
#define LIBMODBUS_VERSION_HEX 0x030200
#define LIBMODBUS_VERSION_CHECK(major, minor, micro) \
    (LIBMODBUS_VERSION_HEX >= (((major) << 16) | ((minor) << 8) | (micro)))
