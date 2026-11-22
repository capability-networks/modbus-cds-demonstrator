local endpoint = "simulated_ot"

compartment(endpoint)
    set_default(false)
    add_files("simulated_ot.cc")
    add_defines('MODBUS_OT_ENDPOINT_COMPARTMENT="' .. endpoint .. '"')
    add_deps("freestanding", "locks", "compartment_helpers")
target_end()

add_modbus_egress(endpoint)
