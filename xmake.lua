set_project("Modbus CDS Demonstrator")

sdkdir = path.absolute("third_party/github.com/CHERIoT-Platform/cheriot-rtos/sdk")
networkstackdir = path.absolute("third_party/github.com/CHERIoT-Platform/network-stack")
includes(sdkdir)
set_toolchains("cheriot-clang")

option("board")
    set_default("sail")
option_end()

option("modbus-network")
    set_default(false)
    set_showmenu(true)
    set_description("Build the Modbus TCP backend for an Ethernet-capable board")
option_end()

option("modbus-shared-ethernet")
    set_default(false)
    set_showmenu(true)
    set_description("Enable the shared Ethernet driver")
option_end()

option("gateway-modbus-tcp")
    set_default(false)
    set_showmenu(true)
    set_description("Build the Sonata Modbus TCP framing demo")
option_end()

option("gateway-modbus-tcp-proxy")
    set_default(false)
    set_showmenu(true)
    set_description("Build the single-device Modbus TCP policy proxy")
option_end()

option("gateway-modbus-tcp-trace")
    set_default(false)
    set_showmenu(true)
    set_description("Trace Modbus requests and OT results without Ethernet packet logs")
option_end()

option("gateway-network-trace")
    set_default(false)
    set_showmenu(true)
    set_description("Trace shared Ethernet receive and firewall decisions on UART")
option_end()

option("gateway-freertos-tcp-debug")
    set_default(false)
    set_showmenu(true)
    set_description("Trace the FreeRTOS+TCP state machine in both network stacks")
option_end()

option("gateway-ot-tcp-win-segments")
    set_default(32)
    set_showmenu(true)
    set_description("TCP window segment descriptors for the OT stack, 104 bytes each")
option_end()

option("gateway-ipv6")
    set_default(false)
    set_showmenu(true)
    set_description("Enable IPv6 in the network stacks; this demo is static IPv4 only")
option_end()

option("gateway-tls-credentials")
    set_default("")
    set_showmenu(true)
    set_description("Path to the private credentials header for the enterprise HTTPS health endpoint")
option_end()

local function parse_gateway_ipv4(address)
    local a, b, c, d = address:match("^(%d+)%.(%d+)%.(%d+)%.(%d+)$")
    if a then
        a, b, c, d = tonumber(a), tonumber(b), tonumber(c), tonumber(d)
        if a >= 1 and a <= 223 and a ~= 127 and b <= 255 and c <= 255
            and d >= 1 and d <= 254 then
            return ("%d,%d,%d,%d"):format(a, b, c, d)
        end
    end
end

for _, side in ipairs({"enterprise", "ot"}) do
    option("gateway-" .. side .. "-ipv4")
        set_default("")
        set_showmenu(true)
        set_description("Static Sonata IPv4 address on the " .. side .. " VLAN (/24). Omit for DHCP")
        after_check(function(option)
            local address = option:value()
            if address and address ~= "" and not parse_gateway_ipv4(address) then
                raise(option:name() .. " must be a unicast IPv4 host address for a /24 subnet")
            end
        end)
    option_end()
end

option("gateway-ot-host")
    set_default("")
    set_showmenu(true)
    set_description("OT Modbus TCP host on port 502. Omit to use the demo simulator")
    after_check(function(option)
        local host = option:value()
        if host and host ~= "" and not host:match("^[%w%.:%-]+$") then
            raise("gateway-ot-host must be a hostname or IP address")
        end
    end)
option_end()

option("gateway-ot-unit")
    set_default("1")
    set_showmenu(true)
    set_description("Modbus unit ID for the configured OT host")
    after_check(function(option)
        local unit = tonumber(option:value())
        if not unit or unit % 1 ~= 0 or unit < 1 or unit > 247 then
            raise("gateway-ot-unit must be an integer from 1 to 247")
        end
    end)
option_end()

option("modbus-network-prefix")
    set_default("")
    set_showmenu(true)
    set_description("Prefix the network stack compartment names")
option_end()

option("modbus-dns-compartment")
    set_default("")
    set_showmenu(true)
    set_description("Override the DNS compartment name")
option_end()

local prefix = get_config("modbus-network-prefix") or ""
local dnsName = get_config("modbus-dns-compartment")
local networkTrace = has_config("gateway-network-trace")
local freertosTcpDebug = has_config("gateway-freertos-tcp-debug")
-- The OT leg carries one serialised Modbus exchange at a time, so it needs far
-- fewer window descriptors than the enterprise stack's TLS connections. Each
-- descriptor is 104 bytes and the pool is allocated per stack instance.
local otTcpWinSegments = tonumber(get_config("gateway-ot-tcp-win-segments")) or 32
local stack = {
    trace = networkTrace,
    freertos_tcp_debug = freertosTcpDebug,
    tcpip = prefix .. "TCPIP",
    netapi = prefix .. "NetAPI",
    firewall = prefix .. "Firewall",
    dns = dnsName and dnsName ~= "" and dnsName or (prefix .. "DNS"),
}
local framingEnabled = has_config("gateway-modbus-tcp")
local proxyEnabled = has_config("gateway-modbus-tcp-proxy")
local tcpIngressEnabled = framingEnabled or proxyEnabled
local proxyPolicy = get_config("gateway-policy") or ""
local credentials = get_config("gateway-tls-credentials") or ""
local httpsEnabled = credentials ~= "" and not tcpIngressEnabled
local otHost = get_config("gateway-ot-host") or ""
local liveOt = otHost ~= ""
if liveOt then
    gatewayOtTcp = {host = otHost, unit = tonumber(get_config("gateway-ot-unit") or "1") or 0}
end
local otIPv4 = parse_gateway_ipv4(get_config("gateway-ot-ipv4") or "")
local enterpriseIPv4 = parse_gateway_ipv4(get_config("gateway-enterprise-ipv4") or "")
local sharedEthernet = tcpIngressEnabled or httpsEnabled or liveOt or has_config("modbus-shared-ethernet")
    or otIPv4 ~= nil or enterpriseIPv4 ~= nil
local enterpriseStack
if sharedEthernet then
    stack = {
        trace = networkTrace,
        freertos_tcp_debug = freertosTcpDebug,
        tcp_win_segments = otTcpWinSegments,
        tcpip = "OTTCPIP",
        static_ipv4 = otIPv4,
        netapi = "OTNetAPI",
        firewall = "OTFirewall",
        dns = "OTDNS",
        ethernet_header = path.absolute("src/cds_demo/ot_ethernet.hh"),
        ethernet_dependency = "shared_ethernet",
    }
    enterpriseStack = {
        trace = networkTrace,
        freertos_tcp_debug = freertosTcpDebug,
        tcpip = "EnterpriseTCPIP",
        static_ipv4 = enterpriseIPv4,
        netapi = "EnterpriseNetAPI",
        firewall = "EnterpriseFirewall",
        dns = "EnterpriseDNS",
        ethernet_header = path.absolute("src/cds_demo/enterprise_ethernet.hh"),
        ethernet_dependency = "shared_ethernet",
    }
end
option("gateway-event-log")
    set_default(true)
    set_showmenu(true)
    set_description("Queue structured gateway events for the Sonata UART")
option_end()

gatewayEventLog = get_config("board") == "sonata" and has_config("gateway-event-log")
if gatewayEventLog then
    compartment("gateway_log")
        set_default(false)
        add_files("src/cds_demo/gateway_log.cc")
        add_deps("stdio", "freestanding")
    target_end()
end

local statusLeds = get_config("board") == "sonata"
if statusLeds then
    compartment("gateway_status")
        set_default(false)
        add_files("src/cds_demo/gateway_status.cc")
        if gatewayEventLog then
            add_defines("GATEWAY_EVENT_LOG")
            add_deps("gateway_log")
        end
    target_end()
    if sharedEthernet then
        for _, instance in ipairs({stack, enterpriseStack}) do
            instance.ipv4_status_include = path.absolute("src/cds_demo")
            instance.ipv4_status_callback = instance == stack and "ot_ipv4_status" or "enterprise_ipv4_status"
        end
    end
end

local function add_status_thread(threads)
    if gatewayEventLog then
        -- Print the banner before the application threads (priorities 0–2).
        -- This thread returns immediately after writing it.
        table.insert(threads, {
            compartment = "gateway_log",
            entry_point = "gateway_log_banner",
            priority = 3,
            stack_size = 0x200,
            trusted_stack_frames = 1,
        })
        table.insert(threads, {
            compartment = "gateway_log",
            entry_point = "gateway_log_run",
            priority = 0,
            stack_size = 0x600,
            trusted_stack_frames = 2,
        })
    end
    if statusLeds then
        table.insert(threads, {
            compartment = "gateway_status",
            entry_point = "gateway_status_run",
            priority = 1,
            stack_size = 0x400,
            trusted_stack_frames = 2,
        })
    end
end
networkStack = stack

local networkEnabled = sharedEthernet or has_config("modbus-network")
if networkEnabled then
    includes(path.join(networkstackdir, "lib"))
    includes("src/modbus", "src/network")
end

if sharedEthernet then
    includes("src/cds_demo/shared_ethernet.lua")
    includes("src/network/shared_ethernet.lua")
    add_network_stack(enterpriseStack)
    add_network_starter("ot_network_start", stack)
    if httpsEnabled then
        includes("src/cds/https_ingress.lua")
        add_https_ingress(enterpriseStack, path.absolute(credentials))
    else
        add_network_starter("enterprise_network_start", enterpriseStack)
    end
end

includes("src/cds")
if liveOt then
    add_modbus_egress("modbus_shim")
else
    includes("src/cds_demo/simulated_ot.lua")
end

compartment("cds_demo")
    add_files("src/cds_demo/main.cc")
    if gatewayEventLog then add_defines("GATEWAY_EVENT_LOG") end
    add_deps("freestanding", "debug")
    if get_config("board") == "sonata" then
        local displayDrivers = "third_party/github.com/engdoreis/display_drivers"
        add_defines("GATEWAY_SONATA_LCD")
        add_files(path.join(displayDrivers, "core/lcd_base.c"),
                  path.join(displayDrivers, "core/lucida_console_12pt.c"),
                  path.join(displayDrivers, "st7735/lcd_st7735.c"))
        add_includedirs(displayDrivers, path.join(displayDrivers, "core"),
                        path.join(displayDrivers, "st7735"))
    end

firmware("modbus_cds_demo")
    set_default(not tcpIngressEnabled)
    add_deps("cds_demo")
    if statusLeds then add_deps("gateway_status") end
    if networkEnabled then
        add_deps("modbus_shim", "network_shim", stack.firewall, stack.dns, "atomic8", "debug")
        set_policy("build.warning", true)
    end
    if sharedEthernet then
        add_deps("shared_ethernet", "ot_network_start",
                 enterpriseStack.netapi, enterpriseStack.firewall, enterpriseStack.dns)
        if httpsEnabled then
            add_deps("https_ingress")
        else
            add_deps("enterprise_network_start")
        end
        if httpsEnabled or liveOt then
            add_deps("modbus_parser")
        end
    end
    on_load(function(target)
        local threads = {
            {
                compartment = "cds_demo",
                entry_point = "demo_start",
                priority = 1,
                stack_size = get_config("board") == "sonata" and 0x1000 or 0x200,
                trusted_stack_frames = 1
            }
        }
        if get_config("board") == "sonata" and (httpsEnabled or liveOt) then
            table.insert(threads, {
                compartment = "policy_decision",
                entry_point = "policy_decision_status",
                priority = 2,
                stack_size = 0x400,
                trusted_stack_frames = 2,
            })
        end
        local function add_stack_threads(instance)
            table.insert(threads, {
                compartment = instance.tcpip,
                entry_point = "ip_thread_entry",
                priority = 1,
                stack_size = sharedEthernet and 0x1600 or 0xe00,
                trusted_stack_frames = sharedEthernet and 7 or 5
            })
            table.insert(threads, {
                compartment = instance.firewall,
                entry_point = "ethernet_run_driver",
                priority = 2,
                stack_size = 0x1000,
                trusted_stack_frames = 5
            })
        end
        if networkEnabled then
            add_stack_threads(stack)
        end
        if sharedEthernet then
            add_stack_threads(enterpriseStack)
            table.insert(threads, {
                compartment = "shared_ethernet",
                entry_point = "shared_ethernet_run",
                priority = 2,
                stack_size = 0x1600,
                trusted_stack_frames = 6
            })
            local enterpriseStarter = httpsEnabled and "https_ingress" or "enterprise_network_start"
            for _, name in ipairs({"ot_network_start", enterpriseStarter}) do
                table.insert(threads, {
                    compartment = name,
                    entry_point = name == "https_ingress" and "https_ingress_run" or "start_stack",
                    priority = 1,
                    stack_size = name == "https_ingress" and 0x2800 or 0x1800,
                    trusted_stack_frames = 8
                })
            end
        end
        add_status_thread(threads)
        target:values_set("threads", threads, {expand = false})
    end)

if tcpIngressEnabled then
    compartment("modbus_tcp_ingress")
        set_default(false)
        add_files("src/cds/modbus_tcp_ingress.cc")
        local ingressTrace = networkTrace or has_config("gateway-modbus-tcp-trace")
        add_defines("MODBUS_TCP_INGRESS_TRACE=" .. tostring(ingressTrace))
        if ingressTrace then
            add_deps("debug")
        end
        add_includedirs(path.join(networkstackdir, "include"))
        apply_network_stack_defines(enterpriseStack)
        add_deps(enterpriseStack.netapi, enterpriseStack.tcpip, "freestanding")
        if proxyEnabled then
            add_defines("GATEWAY_MODBUS_TCP_PROXY")
            add_includedirs("src/modbus", "third_party/github.com/stephane/libmodbus/src")
            add_deps("modbus_parser", "string")
        end
    target_end()

    firmware(proxyEnabled and "modbus_tcp_proxy_demo" or "modbus_tcp_framing_demo")
        if statusLeds then add_deps("gateway_status") end
        add_deps("modbus_tcp_ingress", "shared_ethernet",
                 enterpriseStack.firewall, "atomic8", "debug")
        if proxyEnabled then
            add_deps("ot_network_start", stack.firewall)
        end
        on_load(function(target)
            if proxyEnabled and (framingEnabled or not liveOt or proxyPolicy == "") then
                raise("The TCP proxy requires gateway-ot-host and gateway-policy, with framing mode disabled")
            end
            local threads = {
                {
                    compartment = enterpriseStack.tcpip,
                    entry_point = "ip_thread_entry",
                    priority = 1,
                    stack_size = 0x1600,
                    trusted_stack_frames = 7,
                },
                {
                    compartment = enterpriseStack.firewall,
                    entry_point = "ethernet_run_driver",
                    priority = 2,
                    stack_size = 0x1000,
                    trusted_stack_frames = 5,
                },
                {
                    compartment = "shared_ethernet",
                    entry_point = "shared_ethernet_run",
                    priority = 2,
                    stack_size = 0x1600,
                    trusted_stack_frames = 6,
                },
                {
                    compartment = "modbus_tcp_ingress",
                    entry_point = "modbus_tcp_ingress_run",
                    priority = 1,
                    stack_size = 0x2800,
                    trusted_stack_frames = 8,
                },
            }
            if proxyEnabled then
                table.insert(threads, {
                    compartment = "policy_decision",
                    entry_point = "policy_decision_status",
                    priority = 2,
                    stack_size = 0x400,
                    trusted_stack_frames = 2,
                })
                table.insert(threads, {
                    compartment = stack.tcpip,
                    entry_point = "ip_thread_entry",
                    priority = 1,
                    stack_size = 0x1600,
                    trusted_stack_frames = 7,
                })
                table.insert(threads, {
                    compartment = stack.firewall,
                    entry_point = "ethernet_run_driver",
                    priority = 2,
                    stack_size = 0x1000,
                    trusted_stack_frames = 5,
                })
                table.insert(threads, {
                    compartment = "ot_network_start",
                    entry_point = "start_stack",
                    priority = 1,
                    stack_size = 0x1800,
                    trusted_stack_frames = 8,
                })
            end
            add_status_thread(threads)
            target:values_set("threads", threads, {expand = false})
        end)
end
