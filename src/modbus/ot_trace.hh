#pragma once

#include <stdint.h>

enum class OtStage : uint8_t
{
    Setup, Connect, Send, ReceiveHeader, ReceiveBody, Validate
};

// Small value types keep the logger interface scalar-only.
struct OtWireIds
{
    uint16_t port;
    uint16_t transaction;
};

struct OtByteCounts
{
    uint16_t sent;
    uint16_t received;
};

struct OtTrace
{
    OtStage stage;
    OtWireIds wire;
    OtByteCounts bytes;
};
