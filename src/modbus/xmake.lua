local libmodbus = path.join(os.projectdir(), "third_party/github.com/stephane/libmodbus/src")

compartment("modbus_shim")
    add_files("modbus_shim.cc", path.join(libmodbus, "modbus.c"),
              path.join(libmodbus, "modbus-data.c"))
    add_includedirs(".", libmodbus, path.join(networkstackdir, "include"))
    add_defines("MODBUS_CHERIOT")
    add_deps("network_shim", "freestanding", "string", "stdio", "time")
