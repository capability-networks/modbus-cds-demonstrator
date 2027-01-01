#include "policy_decision.h"
#ifdef GATEWAY_EVENT_LOG
#    include "../cds_demo/gateway_log.hh"
#endif

#ifdef GATEWAY_POLICY_LEDS
#    include <locks.hh>
#    include <platform-rgbctrl.hh>
#    include <thread.h>

namespace
{
    struct LedState
    {
        uint64_t expiryTick = 0;
        uint8_t red = 0;
        uint8_t green = 0;
        bool dirty = false;
    };

    FlagLock ledLock;
    LedState leds[2];

    constexpr Ticks StatusDurationTicks = 3 * TICK_RATE_HZ;
    constexpr Ticks StatusPollTicks = TICK_RATE_HZ / 20;
    static_assert(StatusPollTicks > 0);

    uint64_t system_ticks()
    {
        auto tick = thread_systemtick_get();
        return (uint64_t{tick.hi} << 32) | tick.lo;
    }

    void record_status(ModbusOperationKind kind, ModbusPolicyDecision decision)
    {
        // LED 0 shows reads and LED 1 shows writes; green allows, red denies.
        unsigned index;
        switch (kind)
        {
            case ModbusOperationKind::ReadHoldingRegisters:
            case ModbusOperationKind::ReadInputRegisters:
            case ModbusOperationKind::ReadCoils:
            case ModbusOperationKind::ReadDiscreteInputs: index = 0; break;
            case ModbusOperationKind::WriteSingleCoil:
            case ModbusOperationKind::WriteMultipleCoils:
            case ModbusOperationKind::WriteSingleRegister:
            case ModbusOperationKind::WriteMultipleRegisters: index = 1; break;
            case ModbusOperationKind::Unclassified:
            default: return;
        }

        const auto expiry = system_ticks() + StatusDurationTicks;
        LockGuard guard{ledLock};
        auto &state = leds[index];
        state.red = decision == ModbusPolicyDecision::Deny ? 64 : 0;
        state.green = decision == ModbusPolicyDecision::Allow ? 64 : 0;
        state.expiryTick = expiry;
        state.dirty = true;
    }
}

void policy_decision_status()
{
    auto *rgb = MMIO_CAPABILITY(struct SonataRgbLedController, rgbled);
    rgb->rgb(SonataRgbLed::Led0, 0, 0, 0);
    rgb->rgb(SonataRgbLed::Led1, 0, 0, 0);
    rgb->update();

    while (true)
    {
        LedState pending[2];
        bool changed[2] = {};
        const auto now = system_ticks();
        {
            LockGuard guard{ledLock};
            for (unsigned i = 0; i < 2; ++i)
            {
                auto &state = leds[i];
                if (state.expiryTick != 0 && now >= state.expiryTick)
                {
                    state.red = 0;
                    state.green = 0;
                    state.expiryTick = 0;
                    state.dirty = true;
                }
                if (state.dirty)
                {
                    pending[i] = state;
                    changed[i] = true;
                    state.dirty = false;
                }
            }
        }

        for (unsigned i = 0; i < 2; ++i)
        {
            if (changed[i])
            {
                rgb->rgb(static_cast<SonataRgbLed>(i), pending[i].red,
                         pending[i].green, 0);
            }
        }
        if (changed[0] || changed[1])
        {
            rgb->update();
        }
        Timeout sleep{StatusPollTicks};
        (void)thread_sleep(&sleep, ThreadSleepNoEarlyWake);
    }
}
#endif

#ifdef GATEWAY_POLICY_TABLE
extern "C" bool modbus_table_allow(uint8_t function, uint16_t start,
                                   uint16_t quantity, const uint16_t *values);

extern "C" bool modbus_table_release_holding(uint16_t start, uint16_t quantity, const uint16_t *values);

static_assert(ModbusReply::MaxReadRegisters == 125, "MaxReadRegisters must match the Rust policy ABI");
static_assert(ModbusOperation::MaxWriteRegisters == 123, "MaxWriteRegisters must match the Rust policy ABI");
static_assert(ModbusOperation::CoilWordBits == 16, "CoilWordBits must match the Rust policy ABI");
#endif

ModbusPolicyDecision modbus_policy_decide(const ModbusOperation *operation)
{
#ifdef GATEWAY_POLICY_TABLE
    const bool allowed = modbus_table_allow(operation->function, operation->start,
                                            operation->quantity, operation->values);
#else
    const bool allowed = operation->kind == ModbusOperationKind::ReadHoldingRegisters;
#endif
    const ModbusPolicyDecision decision = allowed ? ModbusPolicyDecision::Allow : ModbusPolicyDecision::Deny;
#ifdef GATEWAY_POLICY_LEDS
    record_status(operation->kind, decision);
#endif
#ifdef GATEWAY_EVENT_LOG
    log_policy(operation->requestId, operation->function, operation->start, operation->quantity, allowed);
#endif
    return decision;
}

ModbusPolicyDecision modbus_policy_release_reply(const ModbusOperation *operation, const ModbusReply *reply)
{
#ifdef GATEWAY_POLICY_TABLE
    if (operation->kind == ModbusOperationKind::ReadHoldingRegisters)
    {
        if (reply->kind != operation->kind || reply->function != operation->function ||
            reply->start != operation->start || reply->quantity != operation->quantity ||
            !modbus_table_release_holding(reply->start, reply->quantity, reply->values))
        {
            return ModbusPolicyDecision::Deny;
        }
    }
#else
    (void)operation;
    (void)reply;
#endif
    return ModbusPolicyDecision::Allow;
}
