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

local networkEnabled = has_config("modbus-network")
if networkEnabled then
    includes(path.join(networkstackdir, "lib"))
    includes("src/modbus", "src/network")
end

compartment("cds_demo")
    add_files("src/cds_demo/main.cc")
    add_deps("freestanding")

firmware("modbus_cds_demo")
    add_deps("cds_demo")
    if networkEnabled then
        add_deps("modbus_shim", "network_shim", "Firewall", "DNS", "atomic8", "debug")
        set_policy("build.warning", true)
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
                compartment = "TCPIP",
                entry_point = "ip_thread_entry",
                priority = 1,
                stack_size = 0xe00,
                trusted_stack_frames = 5
            })
            table.insert(threads, {
                compartment = "Firewall",
                entry_point = "ethernet_run_driver",
                priority = 2,
                stack_size = 0x1000,
                trusted_stack_frames = 5
            })
        end
        target:values_set("threads", threads, {expand = false})
    end)
