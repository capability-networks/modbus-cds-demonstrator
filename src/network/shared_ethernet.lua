compartment("shared_ethernet")
    add_files("shared_ethernet.cc")
    if has_config("gateway-network-trace") then
        add_defines("SHARED_ETHERNET_RX_TRACE")
    end
    if sharedEthernetVlans then
        add_defines("SHARED_ETHERNET_PORT0_VLAN=" .. sharedEthernetVlans[1],
                    "SHARED_ETHERNET_PORT1_VLAN=" .. sharedEthernetVlans[2])
    end
    add_deps("freestanding", "string", "locks", "cxxrt", "debug")
target_end()

function add_network_starter(name, stack)
    compartment(name)
        add_files(path.join(os.projectdir(), "src/network/start_stack.cc"))
        add_includedirs(path.join(networkstackdir, "include"))
        apply_network_stack_defines(stack)
        add_defines('SHARED_ETHERNET_START_COMPARTMENT="' .. name .. '"')
        add_deps(stack.tcpip)
    target_end()
end
