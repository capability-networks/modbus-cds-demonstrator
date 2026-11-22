local libmodbus = path.join(os.projectdir(), "third_party/github.com/stephane/libmodbus/src")

compartment("modbus_parser")
    set_default(false)
    add_files("modbus_parser.cc", path.join(libmodbus, "modbus.c"),
              path.join(libmodbus, "modbus-data.c"))
    add_includedirs(path.join(os.projectdir(), "src/modbus"), libmodbus)
    add_defines("MODBUS_CHERIOT")
    -- Keep libmodbus diagnostics on the SDK's fprintf implementation.
    add_cflags("-fno-builtin-fprintf", {force = true})
    add_deps("freestanding", "string", "stdio")
target_end()
