// The only compartment that imports Ethernet MMIO and the hardware interrupt.
#include "shared_ethernet.h"

#include <allocator.h>
#include <atomic>
#include <cheri.hh>
#include <debug.hh>
#include <errno.h>
#include <futex.h>
#include <locks.hh>
#include <platform-ethernet.hh>
#include <string.h>
#include <thread.h>

#ifndef SHARED_ETHERNET_PORT0_VLAN
#define SHARED_ETHERNET_PORT0_VLAN 0
#endif
#ifndef SHARED_ETHERNET_PORT1_VLAN
#define SHARED_ETHERNET_PORT1_VLAN 0
#endif

// VLAN zero leaves a logical port disabled.
static_assert(SHARED_ETHERNET_PORT0_VLAN >= 0 && SHARED_ETHERNET_PORT0_VLAN <= 4094);
static_assert(SHARED_ETHERNET_PORT1_VLAN >= 0 && SHARED_ETHERNET_PORT1_VLAN <= 4094);
static_assert(SHARED_ETHERNET_PORT0_VLAN == 0 ||
              SHARED_ETHERNET_PORT1_VLAN == 0 ||
              SHARED_ETHERNET_PORT0_VLAN != SHARED_ETHERNET_PORT1_VLAN);

namespace
{
    using namespace CHERI;
    using namespace SharedEthernet;

#ifdef SHARED_ETHERNET_RX_TRACE
    constexpr bool TraceReceive = true;
#else
    constexpr bool TraceReceive = false;
#endif
    using RxDebug = ConditionalDebug<TraceReceive, "shared Ethernet RX">;

    constexpr uint16_t VlanTag = 0x8100;
    constexpr uint16_t Port0Vlan = SHARED_ETHERNET_PORT0_VLAN;
    constexpr uint16_t Port1Vlan = SHARED_ETHERNET_PORT1_VLAN;
    constexpr size_t HeaderLength = 14;
    constexpr size_t MinimumFrameLength = 60; // Excludes the FCS.
    constexpr size_t TagLength = 4;
    constexpr size_t FcsLength = 4;
    constexpr size_t QueueDepth = 2;

    struct Frame
    {
        uint16_t length;
        uint8_t bytes[MaxFrame];
    };

    struct Interface
    {
        FlagLockPriorityInherited lock;
        std::atomic<uint32_t> event{0};
        Frame queue[QueueDepth];
        size_t head = 0;
        size_t count = 0;

        void notify()
        {
            event.fetch_add(1);
            event.notify_all();
        }
    };

    Interface port0;
    Interface port1;
    FlagLockPriorityInherited hardwareLock;
    uint8_t transmitFrame[MaxFrame + TagLength];
    std::atomic<bool> linkUp{false};

    EthernetDevice &device()
    {
        static EthernetDevice ethernet;
        return ethernet;
    }

    uint16_t read16(const uint8_t *p)
    {
        return (uint16_t(p[0]) << 8) | p[1];
    }

    void write16(uint8_t *p, uint16_t value)
    {
        p[0] = value >> 8;
        p[1] = value;
    }

    bool supported_protocol(uint16_t type)
    {
        return type == 0x0800 || type == 0x0806 || type == 0x86dd;
    }

    bool send(uint16_t vlan, const uint8_t *in, size_t length)
    {
        if (vlan == 0 || !linkUp.load() || length < HeaderLength || length > MaxFrame)
        {
            return false;
        }
        LockGuard guard{hardwareLock};
        Timeout timeout{0};
        if (heap_claim_ephemeral(&timeout, in) != 0 ||
            !check_pointer<PermissionSet{Permission::Load}>(in, length) ||
            Capability{in}.address() < Capability{in}.base() ||
            Capability{in}.bounds() < static_cast<ptrdiff_t>(length))
        {
            return false;
        }

        // Check the exact bytes we will submit. Only IP and ARP EtherTypes are
        // accepted, so an endpoint cannot supply its own inner VLAN tag.
        auto &frame = transmitFrame;
        memcpy(frame, in, 12);
        memcpy(frame + 12 + TagLength, in + 12, length - 12);
        if (!supported_protocol(read16(frame + 12 + TagLength)) ||
            memcmp(frame + 6, Mac, sizeof(Mac)) != 0)
        {
            return false;
        }
        write16(frame + 12, VlanTag);
        write16(frame + 14, vlan);

        return device().send_frame(frame, length + TagLength,
                                   [](const uint8_t *, uint16_t) { return true; });
    }

    void enqueue(const uint8_t *bytes, size_t length)
    {
        if (length < MinimumFrameLength || length > MaxFrame + TagLength ||
            read16(bytes + 12) != VlanTag || !supported_protocol(read16(bytes + 16)))
        {
            return;
        }
        uint16_t vlan = read16(bytes + 14) & 0x0fff;
        RxDebug::log("tagged frame: VLAN {}, type {}, length {}",
                     vlan, read16(bytes + 16), length);
        Interface *interface;
        if (vlan != 0 && vlan == Port0Vlan)
        {
            interface = &port0;
        }
        else if (vlan != 0 && vlan == Port1Vlan)
        {
            interface = &port1;
        }
        else
        {
            return;
        }

        LockGuard guard{interface->lock};
        if (interface->count == QueueDepth)
        {
            RxDebug::log("VLAN {} receive queue is full", vlan);
            return;
        }
        auto &frame = interface->queue[(interface->head + interface->count) % QueueDepth];
        const size_t untaggedLength = length - TagLength;
        memcpy(frame.bytes, bytes, 12);
        memcpy(frame.bytes + 12, bytes + 16, length - 16);
        // The firewall expects a minimum-length untagged Ethernet frame.
        // A minimum-length tagged frame loses four bytes when we remove its tag.
        frame.length = untaggedLength;
        if (untaggedLength < MinimumFrameLength)
        {
            memset(frame.bytes + untaggedLength, 0, MinimumFrameLength - untaggedLength);
            frame.length = MinimumFrameLength;
        }
        interface->count++;
        interface->notify();
    }

    int receive(Interface &interface, uint8_t *out)
    {
        LockGuard guard{interface.lock};
        if (interface.count == 0)
        {
            return 0;
        }
        const auto &frame = interface.queue[interface.head];
        Timeout timeout{0};
        if (heap_claim_ephemeral(&timeout, out) != 0 ||
            !check_pointer<PermissionSet{Permission::Store}>(out, frame.length) ||
            Capability{out}.address() < Capability{out}.base() ||
            Capability{out}.bounds() < frame.length)
        {
            RxDebug::log("could not write to firewall buffer");
            return -EPERM;
        }
        memcpy(out, frame.bytes, frame.length);
        interface.head = (interface.head + 1) % QueueDepth;
        interface.count--;
        RxDebug::log("delivered to firewall, type {}, length {}",
                     read16(frame.bytes + 12), frame.length);
        return frame.length;
    }

    int wait(Interface &interface, Ticks budget, uint32_t observed)
    {
        Timeout timeout{budget};
        return futex_timed_wait(&timeout,
          reinterpret_cast<const volatile uint32_t *>(&interface.event), observed);
    }
}

namespace SharedEthernet
{
    bool port0_send(const uint8_t *bytes, size_t length) { return send(Port0Vlan, bytes, length); }
    bool port1_send(const uint8_t *bytes, size_t length) { return send(Port1Vlan, bytes, length); }
    int port0_receive(uint8_t *out) { return receive(port0, out); }
    int port1_receive(uint8_t *out) { return receive(port1, out); }
    uint32_t port0_event() { return port0.event.load(); }
    uint32_t port1_event() { return port1.event.load(); }
    int port0_wait(Ticks ticks, uint32_t event) { return wait(port0, ticks, event); }
    int port1_wait(Ticks ticks, uint32_t event) { return wait(port1, ticks, event); }
    bool link_up() { return linkUp.load(); }
}

void __cheri_compartment("shared_ethernet") shared_ethernet_run()
{
    auto &ethernet = device();
    ethernet.mac_address_set({Mac[0], Mac[1], Mac[2], Mac[3], Mac[4], Mac[5]});
    while (true)
    {
        auto observed = ethernet.receive_interrupt_value();
        bool drained = false;
        // Bound work per turn even if the controller is receiving continuously.
        for (unsigned i = 0; i < 8; ++i)
        {
            LockGuard guard{hardwareLock};
            auto frame = ethernet.receive_frame();
            if (!frame)
            {
                drained = true;
                break;
            }
            RxDebug::log("controller frame length {}", frame->length);
            // The KSZ8851 reports the received length including its FCS.
            if (frame->length >= FcsLength)
            {
                enqueue(frame->buffer, frame->length - FcsLength);
            }
        }
        {
            LockGuard guard{hardwareLock};
            bool up = ethernet.phy_link_status();
            if (linkUp.exchange(up) != up)
            {
                port0.notify();
                port1.notify();
            }
        }

        Timeout timeout{drained ? 10u : 1u};
        if (drained)
        {
            ethernet.receive_interrupt_complete(&timeout, observed);
        }
        else
        {
            thread_sleep(&timeout);
        }
    }
}
