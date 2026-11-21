#pragma once

#ifdef MODBUS_CHERIOT
#include <errno.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The demonstrator runs libmodbus on one application thread.
extern int modbus_cheriot_errno;
void modbus_cheriot_sleep(uint32_t seconds, uint32_t microseconds);

#ifdef __cplusplus
}
#endif

#define errno modbus_cheriot_errno
#define HAVE_STRLCPY 1
#endif
