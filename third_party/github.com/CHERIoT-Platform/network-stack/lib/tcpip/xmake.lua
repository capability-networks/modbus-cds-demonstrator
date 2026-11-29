option("network-inject-faults")
  set_default(false)
  set_showmenu(true)
  set_description("Inject network faults for testing")
option_end()

local tcpipDir = path.absolute(os.scriptdir())
local freertosDir = path.join(tcpipDir, "../../third_party/freertos")
local freertosTcpDir = path.join(tcpipDir, "../../third_party/freertos-plus-tcp/source")

-- Configure the TCP/IP target opened by add_network_stack.
function configure_tcpip()
  set_default(false)
  add_deps("freestanding", "debug", "string", "message_queue_library", "event_group", "cxxrt", "unwind_error_handler")
  add_cflags("-Wno-error=int-conversion", "-Wno-error=cheri-provenance", "-Wno-error=pointer-integer-compare", { force = true})
  add_defines("CHERIOT_CUSTOM_DEFAULT_MALLOC_CAPABILITY")
  add_defines("CHERIOT_EXPOSE_FREERTOS_SEMAPHORE")
  add_defines("NDEBUG")
  on_load(function(target)
    target:add('options', "IPv6")
    local IPv6 = get_config("IPv6")
    target:add("defines", "CHERIOT_RTOS_OPTION_IPv6=" .. tostring(IPv6))
    target:add('options', "network-inject-faults")
    local injectFaults = get_config("network-inject-faults")
    target:add("defines", "CHERIOT_RTOS_OPTION_NETWORK_INJECT_FAULTS=" .. tostring(injectFaults))
    if (IPv6) then
      -- xmake's behaviour is inconsistent between add_files(...) and
      -- target:add("files", ...).  Fix the paths to behave as if they were added with add_files.
      local function fix_path(file)
        return path.relative(path.join(freertosTcpDir, file), os.projectdir())
      end
      target:add("files", {
              fix_path("FreeRTOS_DHCPv6.c"),
              fix_path("FreeRTOS_TCP_State_Handling_IPv6.c"),
              fix_path("FreeRTOS_TCP_IP_IPv6.c"),
              fix_path("FreeRTOS_IPv6.c"),
              fix_path("FreeRTOS_IPv6_Sockets.c"),
              fix_path("FreeRTOS_IPv6_Utils.c"),
              fix_path("FreeRTOS_TCP_Transmission_IPv6.c"),
              fix_path("FreeRTOS_TCP_Utils_IPv6.c"),
              fix_path("FreeRTOS_UDP_IPv6.c")
      })
    end
  end)
  add_includedirs(path.join(tcpipDir, "../../include"), tcpipDir,
                  path.join(freertosTcpDir, "include"), freertosDir)
  -- If the SDK path is relative, it's relative to the working directory, not
  -- the script directory.  We need to adjust it to make sure that it points in
  -- the right place.
  if path.is_absolute(sdkdir) then
    add_includedirs(path.join(sdkdir, "include/FreeRTOS-Compat"))
  else
    add_includedirs(path.join("$(curdir)", sdkdir, "include/FreeRTOS-Compat"))
  end
  add_files(path.join(freertosDir, "list.c"))
  add_files(path.join(tcpipDir, "externs.c"))
  add_files(path.join(tcpipDir, "FreeRTOS_IP_wrapper.c"))
  add_files(path.join(tcpipDir, "BufferManagement.cc"))
  add_files(path.join(tcpipDir, "driver_adaptor.cc"))
  add_files(path.join(tcpipDir, "network_wrapper.cc"))
  add_files(path.join(tcpipDir, "startup.cc"))
  add_files(
            path.join(freertosTcpDir, "FreeRTOS_BitConfig.c"),
            path.join(freertosTcpDir, "FreeRTOS_DNS.c"),
            path.join(freertosTcpDir, "FreeRTOS_DNS_Callback.c"),
            path.join(freertosTcpDir, "FreeRTOS_DNS_Networking.c"),
            path.join(freertosTcpDir, "FreeRTOS_DNS_Parser.c"),
            path.join(freertosTcpDir, "FreeRTOS_ICMP.c"),
            -- Included via a wrapper that statically creates the thread.
            --path.join(freertosTcpDir, "FreeRTOS_DNS_Cache.c"),
            --path.join(freertosTcpDir, "FreeRTOS_ARP.c"),
            --path.join(freertosTcpDir, "FreeRTOS_DHCP.c"),
            --path.join(freertosTcpDir, "FreeRTOS_IP.c"),
            --path.join(freertosTcpDir, "FreeRTOS_TCP_IP.c"),
            --path.join(freertosTcpDir, "FreeRTOS_TCP_WIN.c"),
            --path.join(freertosTcpDir, "FreeRTOS_IP_Timers.c"),
            path.join(freertosTcpDir, "FreeRTOS_IP_Utils.c"),
            path.join(freertosTcpDir, "FreeRTOS_IPv4.c"),
            path.join(freertosTcpDir, "FreeRTOS_IPv4_Sockets.c"),
            path.join(freertosTcpDir, "FreeRTOS_IPv4_Utils.c"),
            path.join(freertosTcpDir, "FreeRTOS_ND.c"),
            path.join(freertosTcpDir, "FreeRTOS_RA.c"),
            path.join(freertosTcpDir, "FreeRTOS_Routing.c"),
            path.join(freertosTcpDir, "FreeRTOS_Sockets.c"),
            path.join(freertosTcpDir, "FreeRTOS_Stream_Buffer.c"),
            path.join(freertosTcpDir, "FreeRTOS_TCP_IP_IPv4.c"),
            path.join(freertosTcpDir, "FreeRTOS_TCP_Reception.c"),
            path.join(freertosTcpDir, "FreeRTOS_TCP_State_Handling.c"),
            path.join(freertosTcpDir, "FreeRTOS_TCP_State_Handling_IPv4.c"),
            path.join(freertosTcpDir, "FreeRTOS_TCP_Transmission.c"),
            path.join(freertosTcpDir, "FreeRTOS_TCP_Transmission_IPv4.c"),
            path.join(freertosTcpDir, "FreeRTOS_TCP_Utils.c"),
            path.join(freertosTcpDir, "FreeRTOS_TCP_Utils_IPv4.c"),
            path.join(freertosTcpDir, "FreeRTOS_Tiny_TCP.c"),
            path.join(freertosTcpDir, "FreeRTOS_UDP_IP.c"),
            path.join(freertosTcpDir, "FreeRTOS_UDP_IPv4.c")
            )
end
