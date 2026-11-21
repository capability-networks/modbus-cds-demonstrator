local sourceDir = path.absolute(os.scriptdir())

function configure_dns()
  add_deps("unwind_error_handler", "randombytes")
  add_includedirs(path.join(sourceDir, "../../include"))
  add_rules("cheriot.network-stack.ipv6")
  add_files(path.join(sourceDir, "dns.cc"))
end
