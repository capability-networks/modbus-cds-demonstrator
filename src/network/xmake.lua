compartment("network_shim")
    add_files("network_shim.cc")
    add_includedirs(path.join(networkstackdir, "include"))
    if gatewayEventLog and gatewayOtTcp then
        add_defines("GATEWAY_EVENT_LOG")
    end
    apply_network_stack_defines(networkStack)
    add_deps("freestanding", "locks", networkStack.netapi, networkStack.tcpip)
