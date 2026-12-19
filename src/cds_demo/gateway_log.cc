#include "gateway_log.hh"
#include "gateway_banner.hh"
#include "gateway_uart_header.hh"

#include <platform-uart.hh>
#include <stdio.h>
#include <thread.h>

namespace
{
    enum class Event : uint8_t { EnterpriseIp, OtIp, Listener, Policy, OtResult, HttpResponse };
    struct Record
    {
        Event event;
        bool warning;
        uint16_t thread;
        uint32_t milliseconds;
        uint32_t request;
        int result;
        uint32_t elapsed;
        uint16_t address;
        uint16_t count;
        uint8_t function;
        OtTrace ot;
    };

    constexpr unsigned Capacity = 64;
    constexpr unsigned WarningReserve = 4;
    Record records[Capacity];
    unsigned head, tail, dropped;

    // Sonata is single core. Mask preemption only for the bounded ring operations.
    [[cheri::interrupt_state(disabled), gnu::noinline]]
    void push(const Record &record)
    {
        unsigned limit = record.warning ? Capacity : Capacity - WarningReserve;
        if (head - tail >= limit)
        {
            ++dropped;
            return;
        }
        records[head++ % Capacity] = record;
    }

    void enqueue(Record record)
    {
        record.thread = thread_id_get();
        record.milliseconds = rdcycle64() / (CPU_TIMER_HZ / 1000);
        push(record);
    }

    [[cheri::interrupt_state(disabled), gnu::noinline]]
    bool take(Record &record, unsigned &lost)
    {
        lost = dropped;
        dropped = 0;
        if (head == tail)
        {
            return false;
        }
        record = records[tail++ % Capacity];
        return true;
    }

    [[cheri::interrupt_state(disabled), gnu::noinline]]
    void write_line(const char *line, const Record *record = nullptr, const char *source = nullptr)
    {
        auto *uart = MMIO_CAPABILITY(Uart, uart);
        if (record)
        {
            write_gateway_header([&](char c) { uart->blocking_write(c); },
                                 record->milliseconds, record->warning ? "WARN" : "INFO",
                                 record->thread, source, record->request);
        }
        for (; *line; ++line)
        {
            uart->blocking_write(*line);
        }
        uart->blocking_write('\r');
        uart->blocking_write('\n');
    }
}

void log_enterprise_ipv4(bool up)
{
    enqueue({.event = Event::EnterpriseIp, .warning = !up, .result = up});
}

void log_ot_ipv4(bool up)
{
    enqueue({.event = Event::OtIp, .warning = !up, .result = up});
}

void log_listener(bool open)
{
    enqueue({.event = Event::Listener, .warning = !open, .result = open});
}

void log_policy(uint32_t request, uint8_t function, uint16_t address, uint16_t count, bool allowed)
{
    enqueue({.event = Event::Policy, .request = request, .result = allowed,
             .address = address, .count = count, .function = function});
}

void log_ot_result(uint32_t request, int result, uint32_t elapsedMs,
                   OtStage stage, OtWireIds wire, OtByteCounts bytes)
{
    enqueue({.event = Event::OtResult, .warning = result != 0, .request = request,
             .result = result, .elapsed = elapsedMs, .ot = {stage, wire, bytes}});
}

void log_http_response(uint32_t request, unsigned status)
{
    enqueue({.event = Event::HttpResponse, .warning = status >= 500, .request = request,
             .result = static_cast<int>(status)});
}

void gateway_log_banner()
{
    write_line(GatewayBanner);
}

void gateway_log_run()
{
    while (true)
    {
        Record r;
        unsigned lost;
        bool available = take(r, lost);
        char details[160];
        if (lost)
        {
            Record overflow{.warning = true, .thread = thread_id_get(),
                            .milliseconds = static_cast<uint32_t>(rdcycle64() / (CPU_TIMER_HZ / 1000))};
            snprintf(details, sizeof(details), "event=queue_overflow dropped=%u", lost);
            write_line(details, &overflow, "gateway_log");
        }
        if (!available)
        {
            Timeout pause{TICK_RATE_HZ / 50 + 1};
            thread_sleep(&pause, ThreadSleepNoEarlyWake);
            continue;
        }
        const char *source;
        switch (r.event)
        {
            case Event::EnterpriseIp:
            case Event::OtIp:
                source = r.event == Event::EnterpriseIp ? "EnterpriseTCPIP" : "OTTCPIP";
                snprintf(details, sizeof(details), "event=ipv4_%s", r.result ? "up" : "down");
                break;
            case Event::Listener:
                source = "https_ingress";
                snprintf(details, sizeof(details), "event=listener_%s", r.result ? "open" : "closed");
                break;
            case Event::Policy:
                source = "policy_decision";
                snprintf(details, sizeof(details), "event=%s fc=%u reg=%u qty=%u",
                         r.result ? "allow" : "deny", r.function, r.address, r.count);
                break;
            case Event::OtResult:
            {
                source = "modbus_shim";
                int length = snprintf(details, sizeof(details),
                                      "event=ot_complete status=%d elapsed_ms=%u src_port=%u mb_tid=%u",
                                      r.result, r.elapsed, r.ot.wire.port, r.ot.wire.transaction);
                if (r.warning && length >= 0 && static_cast<size_t>(length) < sizeof(details))
                {
                    constexpr const char *Stages[] = {"setup", "connect", "send", "receive_header",
                                                      "receive_body", "validate_reply"};
                    unsigned stage = static_cast<unsigned>(r.ot.stage);
                    snprintf(details + length, sizeof(details) - length, " stage=%s tx_bytes=%u rx_bytes=%u",
                             stage < sizeof(Stages) / sizeof(*Stages) ? Stages[stage] : "unknown",
                             r.ot.bytes.sent, r.ot.bytes.received);
                }
                break;
            }
            case Event::HttpResponse:
                source = "https_ingress";
                snprintf(details, sizeof(details), "event=http_response status=%d", r.result);
                break;
        }
        write_line(details, &r, source);
    }
}
