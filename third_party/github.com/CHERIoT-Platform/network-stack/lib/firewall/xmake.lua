option("network-force-non-unique-mac")
  set_default(false)
  set_showmenu(true)
  set_description("Use a static MAC address, even if it is not unique")
option_end()

local sourceDir = path.absolute(os.scriptdir())

-- The selected board header provides EthernetDevice and its hardware capabilities.
function configure_firewall(ethernetHeader)
  if ethernetHeader then
    add_defines('CHERIOT_NET_ETHERNET_HEADER="' .. ethernetHeader .. '"')
  end
  add_includedirs(path.join(sourceDir, "../../include"))
  add_rules("cheriot.network-stack.ipv6")
  on_load(function(target)
    target:add('options', "network-force-non-unique-mac")
    local forceMAC = get_config("network-force-non-unique-mac")
    target:add("defines", "CHERIOT_RTOS_OPTION_FORCE_NON_UNIQUE_MAC=" .. tostring(forceMAC))
  end)
  --FIXME: The FreeRTOS compat headers need to work with this mode!
  --add_defines("CHERIOT_NO_AMBIENT_MALLOC", "CHERIOT_NO_NEW_DELETE")
  add_files(path.join(sourceDir, "firewall.cc"))
end
