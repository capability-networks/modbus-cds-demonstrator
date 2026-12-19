#include "gateway_status.hh"
#ifdef GATEWAY_EVENT_LOG
#    include "../cds_demo/gateway_log.hh"
#endif

#include <atomic>
#include <platform-gpio.hh>
#include <thread.h>

namespace
{
    std::atomic<uint32_t> enterpriseUp{0};
    std::atomic<uint32_t> otUp{0};
    std::atomic<uint32_t> otFault{0};
    std::atomic<uint32_t> httpsListening{0};
    std::atomic<uint32_t> replyPending{0};
}

void enterprise_ipv4_status(bool up)
{
    enterpriseUp.store(up);
#ifdef GATEWAY_EVENT_LOG
    log_enterprise_ipv4(up);
#endif
}

void ot_ipv4_status(bool up)
{
    otUp.store(up);
#ifdef GATEWAY_EVENT_LOG
    log_ot_ipv4(up);
#endif
}

void https_listener_status(bool listening)
{
    httpsListening.store(listening);
#ifdef GATEWAY_EVENT_LOG
    log_listener(listening);
#endif
}

void ot_exchange_status(bool success)
{
    otFault.store(!success);
    if (success)
    {
        replyPending.store(1);
    }
}

void gateway_status_run()
{
    auto *gpio = MMIO_CAPABILITY(SonataGpioBoard, gpio_board);
    constexpr Ticks Interval = TICK_RATE_HZ / 20;
    static_assert(Interval > 0);
    unsigned phase = 0;
    unsigned replyIntervals = 0;
    while (true)
    {
        if (replyPending.exchange(0))
        {
            replyIntervals = 4; // Keep a successful reply visible for 200 ms.
        }
        gpio->set_output(0, phase < 2);
        gpio->set_output(1, enterpriseUp.load() != 0);
        gpio->set_output(2, otFault.load() != 0);
        gpio->set_output(4, otUp.load() != 0);
        gpio->set_output(6, httpsListening.load() && enterpriseUp.load());
        gpio->set_output(3, replyIntervals != 0);
        if (replyIntervals != 0)
        {
            --replyIntervals;
        }
        phase = (phase + 1) % 20;
        Timeout sleep{Interval};
        (void)thread_sleep(&sleep, ThreadSleepNoEarlyWake);
    }
}
