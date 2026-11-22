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
local stack = {
    tcpip = prefix .. "TCPIP",
    netapi = prefix .. "NetAPI",
    firewall = prefix .. "Firewall",
    dns = dnsName and dnsName ~= "" and dnsName or (prefix .. "DNS"),
}
local sharedEthernet = has_config("modbus-shared-ethernet")
local enterpriseStack
if sharedEthernet then
    stack = {
        tcpip = "OTTCPIP",
        netapi = "OTNetAPI",
        firewall = "OTFirewall",
        dns = "OTDNS",
        ethernet_header = path.absolute("src/cds_demo/ot_ethernet.hh"),
        ethernet_dependency = "shared_ethernet",
    }
    enterpriseStack = {
        tcpip = "EnterpriseTCPIP",
        netapi = "EnterpriseNetAPI",
        firewall = "EnterpriseFirewall",
        dns = "EnterpriseDNS",
        ethernet_header = path.absolute("src/cds_demo/enterprise_ethernet.hh"),
        ethernet_dependency = "shared_ethernet",
    }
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
    add_network_starter("enterprise_network_start", enterpriseStack)
end

compartment("cds_demo")
    add_files("src/cds_demo/main.cc")
    add_deps("freestanding")

firmware("modbus_cds_demo")
    add_deps("cds_demo")
    if networkEnabled then
        add_deps("modbus_shim", "network_shim", stack.firewall, stack.dns, "atomic8", "debug")
        set_policy("build.warning", true)
    end
    if sharedEthernet then
        add_deps("shared_ethernet", "ot_network_start", "enterprise_network_start",
                 enterpriseStack.netapi, enterpriseStack.firewall, enterpriseStack.dns)
    end
    on_load(function(target)
        local threads = {
            {
                compartment = "cds_demo",
                entry_point = "demo_start",
                priority = 1,
                stack_size = 0x200,
                trusted_stack_frames = 1
            }
        }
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
            for _, name in ipairs({"ot_network_start", "enterprise_network_start"}) do
                table.insert(threads, {
                    compartment = name,
                    entry_point = "start_stack",
                    priority = 1,
                    stack_size = 0x1800,
                    trusted_stack_frames = 8
                })
            end
        end
        target:values_set("threads", threads, {expand = false})
    end)
