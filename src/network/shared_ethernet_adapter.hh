#pragma once

#include "shared_ethernet.h"

#include <allocator.h>
#include <array>
#include <cheri.hh>
#include <platform/concepts/ethernet.hh>
#include <string.h>

#ifndef SHARED_ETHERNET_PORT
#error Select the logical Ethernet interface for this firewall
#endif

static_assert(SHARED_ETHERNET_PORT == 0 || SHARED_ETHERNET_PORT == 1);

class EthernetDevice
{
    struct Frame
    {
        uint16_t length;
        uint8_t *buffer;
    };

    uint8_t receiveBuffer[SharedEthernet::MaxFrame];
    Frame received{0, receiveBuffer};

public:
    static constexpr std::array<uint8_t, 6> mac_address_default()
    {
        const auto &mac = SharedEthernet::Mac;
        return {mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]};
    }

    // Both logical interfaces deliberately use the MAC programmed by the driver.
    static constexpr bool has_unique_mac_address() { return true; }
    void mac_address_set(std::array<uint8_t, 6> = mac_address_default()) {}

    bool phy_link_status() { return SharedEthernet::link_up(); }

    Frame *receive_frame()
    {
        // The adapter singleton lives in the firewall's globals. Delegate only the
        // frame bytes, with store permission and without permission to store caps.
        auto *out = static_cast<uint8_t *>(cheri_permissions_and(
          cheri_bounds_set(receiveBuffer, sizeof(receiveBuffer)), CHERI_PERM_STORE));
        int length;
        if constexpr (SHARED_ETHERNET_PORT == 0)
        {
            length = SharedEthernet::port0_receive(out);
        }
        else
        {
            length = SharedEthernet::port1_receive(out);
        }
        if (length <= 0)
        {
            return nullptr;
        }
        received.length = length;
        return &received;
    }

    bool send_frame(const uint8_t *in, size_t length, auto &&check)
    {
        using namespace CHERI;
        Timeout timeout{0};
        if (length < 14 || length > SharedEthernet::MaxFrame ||
            heap_claim_ephemeral(&timeout, in) != 0 ||
            !check_pointer<PermissionSet{Permission::Load}>(in, length) ||
            Capability{in}.address() < Capability{in}.base() ||
            Capability{in}.bounds() < static_cast<ptrdiff_t>(length))
        {
            return false;
        }

        // Filter a private copy, then send exactly that copy.
        uint8_t frame[SharedEthernet::MaxFrame];
        memcpy(frame, in, length);
        if (!check(frame, length))
        {
            return false;
        }
        auto *out = static_cast<const uint8_t *>(cheri_permissions_and(
          cheri_bounds_set(frame, length), CHERI_PERM_LOAD));
        if constexpr (SHARED_ETHERNET_PORT == 0)
        {
            return SharedEthernet::port0_send(out, length);
        }
        return SharedEthernet::port1_send(out, length);
    }

    uint32_t receive_interrupt_value()
    {
        if constexpr (SHARED_ETHERNET_PORT == 0)
        {
            return SharedEthernet::port0_event();
        }
        return SharedEthernet::port1_event();
    }

    int receive_interrupt_complete(Timeout *timeout, uint32_t observed)
    {
        if constexpr (SHARED_ETHERNET_PORT == 0)
        {
            return SharedEthernet::port0_wait(timeout->remaining, observed);
        }
        return SharedEthernet::port1_wait(timeout->remaining, observed);
    }
};

static_assert(EthernetAdaptor<EthernetDevice>);
