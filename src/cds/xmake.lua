local libmodbus = path.join(os.projectdir(), "third_party/github.com/stephane/libmodbus/src")

compartment("modbus_parser")
    set_default(false)
    add_files("modbus_parser.cc", path.join(libmodbus, "modbus.c"),
              path.join(libmodbus, "modbus-data.c"))
    add_includedirs(path.join(os.projectdir(), "src/modbus"), libmodbus)
    add_defines("MODBUS_CHERIOT")
    -- Keep libmodbus diagnostics on the SDK's fprintf implementation.
    add_cflags("-fno-builtin-fprintf", {force = true})
    add_deps("policy_enforcement", "freestanding", "string", "stdio")
target_end()

compartment("policy_decision")
    set_default(false)
    add_files("policy_decision.cc")
target_end()

compartment("policy_enforcement")
    set_default(false)
    add_files("policy_enforcement.cc")
    add_includedirs(path.join(os.projectdir(), "src/modbus"), libmodbus)
    add_deps("policy_decision", "freestanding", "compartment_helpers")
target_end()
