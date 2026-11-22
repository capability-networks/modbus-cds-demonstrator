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
networkStack = stack

local sharedEthernet = has_config("modbus-shared-ethernet")
local networkEnabled = has_config("modbus-network")
if networkEnabled then
    includes(path.join(networkstackdir, "lib"))
    includes("src/modbus", "src/network")
end

if sharedEthernet then
    includes("src/network/shared_ethernet.lua")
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
        add_deps("shared_ethernet")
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
        if networkEnabled then
            table.insert(threads, {
                compartment = stack.tcpip,
                entry_point = "ip_thread_entry",
                priority = 1,
                stack_size = 0xe00,
                trusted_stack_frames = 5
            })
            table.insert(threads, {
                compartment = stack.firewall,
                entry_point = "ethernet_run_driver",
                priority = 2,
                stack_size = 0x1000,
                trusted_stack_frames = 5
            })
        end
        if sharedEthernet then
            table.insert(threads, {
                compartment = "shared_ethernet",
                entry_point = "shared_ethernet_run",
                priority = 2,
                stack_size = 0x1600,
                trusted_stack_frames = 6
            })
        end
        target:values_set("threads", threads, {expand = false})
    end)
