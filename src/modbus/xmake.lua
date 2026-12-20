local libmodbus = path.join(os.projectdir(), "third_party/github.com/stephane/libmodbus/src")

compartment("modbus_shim")
    add_files("modbus_shim.cc", path.join(libmodbus, "modbus.c"),
              path.join(libmodbus, "modbus-data.c"))
    add_includedirs(".", libmodbus, path.join(networkstackdir, "include"))
    add_defines("MODBUS_CHERIOT")
    add_deps("network_shim", "freestanding", "string", "stdio", "time")
    if gatewayOtTcp then
        if get_config("board") == "sonata" then
            add_defines("GATEWAY_OT_REPLY_LED")
            add_deps("gateway_status")
        end
        add_files(path.join(os.projectdir(), "src/cds/modbus_tcp_endpoint.cc"))
        if gatewayEventLog then
            add_defines("GATEWAY_EVENT_LOG")
            add_deps("gateway_log")
        end
        apply_network_stack_defines(networkStack)
        add_defines('MODBUS_OT_ENDPOINT_COMPARTMENT="modbus_shim"',
                    ("GATEWAY_OT_HOST=%q"):format(gatewayOtTcp.host),
                    "GATEWAY_OT_UNIT=" .. gatewayOtTcp.unit)
        add_cflags("-fno-builtin-fprintf", {force = true})
        add_deps("locks", "compartment_helpers")
        if has_config("gateway-network-trace") or has_config("gateway-modbus-tcp-trace") then
            add_defines("GATEWAY_MODBUS_TRACE")
            add_deps("debug")
        end
    end
