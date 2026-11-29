local libmodbus = path.join(os.projectdir(), "third_party/github.com/stephane/libmodbus/src")

option("gateway-regorus")
    set_default(false)
    set_showmenu(true)
    set_description("Use the experimental Regorus Modbus decision policy")
option_end()

option("gateway-read-only")
    set_default(false)
    set_showmenu(true)
    set_description("Allow holding-register reads and deny writes in the demo policy")
option_end()

if has_config("gateway-read-only") and has_config("gateway-regorus") then
    raise("Choose either gateway-read-only or gateway-regorus")
end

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
    if has_config("gateway-regorus") then
        add_defines("GATEWAY_REGORUS", "CHERIOT_NO_AMBIENT_MALLOC")
        add_files("policy_rego/Cargo.toml", {rule = "cheriot.rust.crate"})
        add_values("cheriot.rust.crate.cargoflags", "--locked")
        add_deps("freestanding", "softfloat64")
    elseif has_config("gateway-read-only") then
        add_defines("GATEWAY_READ_ONLY")
    end
target_end()

compartment("policy_enforcement")
    set_default(false)
    add_files("policy_enforcement.cc")
    add_includedirs(path.join(os.projectdir(), "src/modbus"), libmodbus)
    add_deps("policy_decision", "modbus_egress", "freestanding", "compartment_helpers")
target_end()

local gatewayDir = path.absolute(os.scriptdir())

function add_modbus_egress(endpoint)
    compartment("modbus_egress")
        set_default(false)
        add_files(path.join(gatewayDir, "modbus_egress.cc"))
        add_defines('MODBUS_OT_ENDPOINT_COMPARTMENT="' .. endpoint .. '"')
        add_deps(endpoint, "freestanding", "compartment_helpers")
    target_end()
end
