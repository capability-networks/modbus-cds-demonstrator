local sourceDir = path.absolute(os.scriptdir())

function configure_netapi()
  set_default(false)
  add_includedirs(path.join(sourceDir, "../../include"))
  add_deps("freestanding")
  add_files(path.join(sourceDir, "NetAPI.cc"))
  add_defines("CHERIOT_NO_AMBIENT_MALLOC")
  add_rules("cheriot.network-stack.ipv6")
end
