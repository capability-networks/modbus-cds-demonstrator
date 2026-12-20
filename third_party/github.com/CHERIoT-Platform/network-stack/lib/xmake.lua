local netstackdir = os.scriptdir()

option("IPv6")
    -- Driven by the repository's lowercase gateway-ipv6 option, because this
    -- mixed-case name is not accepted on the xmake command line.
    set_default(has_config("gateway-ipv6"))
    set_showmenu(true)
option_end()

rule("cheriot.network-stack.ipv6")
  on_load(function (target)
    target:add('options', "IPv6")
    local IPv6 = get_config("IPv6")
    target:add("defines", "CHERIOT_RTOS_OPTION_IPv6=" .. tostring(IPv6))
  end)

-- Rule for making network stack git revision information available to a build target.
--
-- See the RTOS's cheriot.define-rtos-git-description rule for details.
local netstack_git_description = nil
rule("cheriot.define-network-git-description")
	before_build_file(function(target, sourcefile, opt)
		netstack_git_description = netstack_git_description or try {
			function()
				return os.iorunv("git", {"-C", netstackdir, "describe", "--always", "--dirty"}):gsub("[\r\n]", "")
			end
		}
		netstack_git_description = netstack_git_description or "unknown"

		local fileconfig = target:fileconfig(sourcefile) or {}
		fileconfig.defines = fileconfig.defines or {}
		table.insert(fileconfig.defines, ("CHERIOT_NETWORK_GIT_DESCRIPTION=%q"):format(netstack_git_description))
		target:fileconfig_set(sourcefile, fileconfig)
	end)

includes("tcpip", "netapi", "dns", "firewall")

function apply_network_stack_defines(stack)
  add_defines(
    'CHERIOT_NET_TCPIP_COMPARTMENT="' .. stack.tcpip .. '"',
    "CHERIOT_NET_NETAPI_SEALING_COMPARTMENT=" .. stack.netapi,
    'CHERIOT_NET_FIREWALL_COMPARTMENT="' .. stack.firewall .. '"',
    'CHERIOT_NET_DNS_COMPARTMENT="' .. stack.dns .. '"'
  )
end

local function configure_component_debug(name, sourceDefine)
  add_rules("cheriot.component-debug")
  -- The SDK derives a define from the target name. Sources use a stable name.
  local targetDefine = "DEBUG_" .. name:upper()
  if targetDefine ~= sourceDefine then
    add_defines(sourceDefine .. "=" .. targetDefine)
  end
end

function add_network_stack(stack)
  debugOption(stack.tcpip)
  debugOption(stack.netapi)

  compartment(stack.dns)
    apply_network_stack_defines(stack)
    configure_dns()
  target_end()

  compartment(stack.tcpip)
    apply_network_stack_defines(stack)
    configure_component_debug(stack.tcpip, "DEBUG_TCPIP")
    if stack.static_ipv4 then
      add_defines("CHERIOT_NET_STATIC_IPV4=" .. stack.static_ipv4)
    end
    if stack.freertos_tcp_debug then
      -- FreeRTOS_debug_printf expands to printf, which this compartment does
      -- not otherwise link against.
      add_defines("DEBUG_FREERTOS_TCP")
      add_deps("stdio")
    end
    if stack.tcp_win_segments then
      -- Each descriptor is 104 bytes and the pool is allocated once per stack
      -- instance, so a stack carrying one small connection at a time does not
      -- need the six-connection default.
      add_defines("ipconfigTCP_WIN_SEG_COUNT=" .. stack.tcp_win_segments)
    end
    add_deps(stack.dns)
    if stack.ipv4_status_callback then
      add_includedirs(stack.ipv4_status_include)
      add_defines("GATEWAY_IPV4_STATUS=" .. stack.ipv4_status_callback)
      add_deps("gateway_status")
    end
    configure_tcpip()
  target_end()

  compartment(stack.netapi)
    apply_network_stack_defines(stack)
    configure_component_debug(stack.netapi, "DEBUG_NETAPI")
    add_deps(stack.tcpip)
    configure_netapi()
  target_end()

  compartment(stack.firewall)
    apply_network_stack_defines(stack)
    configure_firewall(stack.ethernet_header)
    if stack.trace then
      add_defines("CHERIOT_NET_FIREWALL_TRACE")
      add_deps("debug")
    end
    if stack.ethernet_dependency then
      add_deps(stack.ethernet_dependency)
    end
  target_end()
end

networkStack = networkStack or {
  tcpip = "TCPIP",
  netapi = "NetAPI",
  firewall = "Firewall",
  dns = networkDnsCompartment or "DNS",
}

add_network_stack(networkStack)

includes("sntp", "mqtt", "tls")
