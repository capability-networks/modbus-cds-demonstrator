set_project("Modbus CDS Demonstrator")

includes("third_party/github.com/CHERIoT-Platform/cheriot-rtos/sdk")
set_toolchains("cheriot-clang")

option("board")
    set_default("sail")
option_end()

includes("src/modbus", "src/network")

compartment("cds_demo")
    add_files("src/cds_demo/main.cc")
    add_deps("freestanding")

firmware("modbus_cds_demo")
    add_deps("cds_demo", "network_shim")
    on_load(function(target)
        target:values_set("threads", {
            {
                compartment = "cds_demo",
                entry_point = "demo_start",
                priority = 1,
                stack_size = 0x200,
                trusted_stack_frames = 1
            }
        }, {expand = false})
    end)
