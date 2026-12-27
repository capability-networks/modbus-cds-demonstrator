local libmodbus = path.join(os.projectdir(), "third_party/github.com/stephane/libmodbus/src")

option("gateway-read-only")
    set_default(false)
    set_showmenu(true)
    set_description("Explicitly select the default read-only policy (holding-register reads only)")
option_end()

option("gateway-policy")
    set_default("")
    set_showmenu(true)
    set_description("TOML policy to compile into the gateway decision compartment")
option_end()

local policyFile = get_config("gateway-policy")
local usePolicyTable = policyFile and policyFile ~= ""
if usePolicyTable and has_config("gateway-read-only") then
    raise("Choose either gateway-policy or gateway-read-only")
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
    if gatewayEventLog then
        add_defines("GATEWAY_EVENT_LOG")
        add_deps("gateway_log")
    end
    if get_config("board") == "sonata" then
        add_defines("GATEWAY_POLICY_LEDS")
    end
    if usePolicyTable then
        local absolutePolicy = path.absolute(policyFile, os.projectdir())
        -- Pass the selected policy to Cargo without a shell or a shared
        -- generated file. Cargo tracks both the path and its contents.
        local cargoPolicy = absolutePolicy:gsub("\\", "\\\\"):gsub('"', '\\"')
        add_defines("GATEWAY_POLICY_TABLE")
        add_files("policy_table/Cargo.toml", {rule = "cheriot.rust.crate"})
        add_values("cheriot.rust.crate.cargoflags", "--locked",
                   '--config=env.CDS_GATEWAY_POLICY.value="' .. cargoPolicy .. '"',
                   "--config=env.CDS_GATEWAY_POLICY.force=true")
    elseif has_config("gateway-read-only") then
        add_defines("GATEWAY_READ_ONLY")
    end
target_end()

compartment("policy_enforcement")
    set_default(false)
    add_files("policy_enforcement.cc")
    add_includedirs(os.scriptdir(), path.join(os.projectdir(), "src/modbus"), libmodbus)
    add_deps("policy_decision", "modbus_egress", "freestanding", "compartment_helpers")
target_end()

local gatewayDir = path.absolute(os.scriptdir())

function add_modbus_egress(endpoint)
    compartment("modbus_egress")
        set_default(false)
        add_files(path.join(gatewayDir, "modbus_egress.cc"))
        add_defines('MODBUS_OT_ENDPOINT_COMPARTMENT="' .. endpoint .. '"')
        add_deps(endpoint, "freestanding", "compartment_helpers")
        if has_config("gateway-network-trace") or has_config("gateway-modbus-tcp-trace") then
            add_defines("GATEWAY_MODBUS_TRACE")
            add_deps("debug")
        end
    target_end()
end
