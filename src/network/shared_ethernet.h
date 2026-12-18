#pragma once

#include <compartment.h>
#include <stddef.h>
#include <stdint.h>
#include <timeout.h>

namespace SharedEthernet
{
    inline constexpr size_t MaxFrame = 1514;
    // One locally administered MAC for the physical trunk, reused on each VLAN.
    inline constexpr uint8_t Mac[] = {0x02, 0x43, 0x48, 0x45, 0x52, 0x01};

    // Each firewall imports only its own entry points. There is no caller-supplied
    // interface ID or VLAN tag.
    bool __cheri_compartment("shared_ethernet") port0_send(const uint8_t *, size_t);
    bool __cheri_compartment("shared_ethernet") port1_send(const uint8_t *, size_t);
    int __cheri_compartment("shared_ethernet") port0_receive(uint8_t *);
    int __cheri_compartment("shared_ethernet") port1_receive(uint8_t *);
    uint32_t __cheri_compartment("shared_ethernet") port0_event();
    uint32_t __cheri_compartment("shared_ethernet") port1_event();
    int __cheri_compartment("shared_ethernet") port0_wait(Ticks, uint32_t);
    int __cheri_compartment("shared_ethernet") port1_wait(Ticks, uint32_t);

    bool __cheri_compartment("shared_ethernet") link_up();
}
