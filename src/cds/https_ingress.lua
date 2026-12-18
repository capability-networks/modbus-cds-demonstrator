local sourceDir = path.absolute(os.scriptdir())

function add_https_ingress(stack, credentials)
    local bearssl = path.join(networkstackdir, "third_party/BearSSL")
    compartment("https_ingress")
        set_default(false)
        apply_network_stack_defines(stack)
        add_deps(stack.netapi, stack.tcpip, "modbus_parser",
                 "freestanding", "string", "stdio", "randombytes")
        add_includedirs(path.join(networkstackdir, "include"),
                        path.join(bearssl, "inc"), path.join(bearssl, "src"))
        add_defines("BR_INT128=0", "BR_UMUL128=0", "BR_USE_UNIX_TIME=0",
                    'CDS_TLS_CREDENTIALS="' .. credentials .. '"')
        if get_config("board") == "sonata" then
            add_defines("GATEWAY_HTTPS_STATUS_LED")
            add_deps("gateway_status")
        end
        if has_config("gateway-network-trace") or has_config("gateway-modbus-tcp-trace") then
            add_defines("GATEWAY_MODBUS_TRACE")
            add_deps("debug")
        end
        add_files(path.join(sourceDir, "https_ingress.cc"))
        if gatewayEventLog then
            add_defines("GATEWAY_EVENT_LOG")
            add_deps("gateway_log")
        end
        for _, dir in ipairs({"aead", "codec", "ec", "hash", "int", "mac", "rand",
                              "rsa", "ssl", "symcipher", "x509"}) do
            add_files(path.join(bearssl, "src", dir, "*.c"))
        end
    target_end()
end
