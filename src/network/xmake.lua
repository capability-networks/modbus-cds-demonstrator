compartment("network_shim")
    add_files("network_shim.cc")
    add_includedirs(path.join(networkstackdir, "include"))
    add_deps("freestanding", "locks", "NetAPI", "TCPIP")
