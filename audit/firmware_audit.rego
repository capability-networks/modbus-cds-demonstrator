package firmware_audit

import rego.v1

default allow := false

# The Sail smoke build has no gateway network path.
default sail_allow := false

sail_allow if {
	data.rtos.valid
	count(thread_violations({["cds_demo", "demo_start()"]})) == 0
	count(sail_network_violations) == 0
	count(object.keys(input.compartments) & (gateway_compartments | {"modbus_tcp_ingress"})) == 0
}

allow if {
	data.rtos.valid
	count(violations) == 0
}

default simulated_allow := false

simulated_allow if {
	allow
	ingress == "https_ingress"
	endpoint == "simulated_ot"
}

default external_allow := false

external_allow if {
	allow
	ingress == "https_ingress"
	endpoint == "modbus_shim"
}

default proxy_allow := false

proxy_allow if {
	allow
	ingress == "modbus_tcp_ingress"
	endpoint == "modbus_shim"
}

ingress := "modbus_tcp_ingress" if input.compartments.modbus_tcp_ingress
else := "https_ingress"

enterprise := {"EnterpriseTCPIP", "EnterpriseNetAPI", "EnterpriseFirewall", "EnterpriseDNS"}
ot := {"OTTCPIP", "OTNetAPI", "OTFirewall", "OTDNS"}
gateway_compartments := {ingress, "modbus_parser", "policy_enforcement",
	"policy_decision", "modbus_egress", "simulated_ot", "modbus_shim",
	"network_shim", "shared_ethernet", "ot_network_start"} | enterprise | ot

required_compartments := gateway_compartments - {"simulated_ot"}

# The framing image terminates client connections and has no OT stack.
default framing_allow := false

framing_allow if {
	data.rtos.valid
	count(framing_violations) == 0
}

framing_compartments := enterprise | {"modbus_tcp_ingress", "shared_ethernet"}

framing_violations contains sprintf("missing framing compartment: %s", [name]) if {
	some name in framing_compartments
	not input.compartments[name]
}

framing_violations contains sprintf("unexpected compartment in framing image: %s", [name]) if {
	some name in (gateway_compartments | {"https_ingress"}) - framing_compartments
	input.compartments[name]
}

framing_ingress_calls := {
	["modbus_tcp_ingress", "EnterpriseNetAPI", "network_socket_listen_tcp"],
	["modbus_tcp_ingress", "scheduler", "thread_sleep"],
} | {["modbus_tcp_ingress", "EnterpriseTCPIP", name] |
	some name in {"network_start", "network_socket_accept_tcp", "network_socket_close",
		"network_socket_receive_preallocated", "network_socket_send"}}

framing_violations contains sprintf("missing framing ingress call: %v", [edge]) if {
	some edge in framing_ingress_calls - calls
}

framing_violations contains sprintf("unexpected framing ingress call: %v", [edge]) if {
	some edge in calls - framing_ingress_calls
	edge[0] == "modbus_tcp_ingress"
}

framing_violations contains sprintf("unexpected framing Ethernet call: %v", [edge]) if {
	some edge in calls
	[caller, callee, _] := edge
	callee == "shared_ethernet"
	not allowed_call(edge)
	caller != "shared_ethernet"
}

framing_violations contains message if some message in sonata_network_violations
framing_violations contains message if some message in socket_violations({"modbus_tcp_ingress"})

framing_violations contains message if {
	some message in thread_violations(enterprise_threads | sonata_support_threads |
		{["modbus_tcp_ingress", "modbus_tcp_ingress_run()"]})
}

violations contains "both gateway ingress compartments are present" if {
	input.compartments.modbus_tcp_ingress
	input.compartments.https_ingress
}

# The live build has no simulated endpoint. Both builds link the Modbus and
# network shims, but only the live build may invoke them for a transaction.
endpoint := "simulated_ot" if input.compartments.simulated_ot
else := "modbus_shim"

violations contains sprintf("missing compartment: %s", [name]) if {
	some name in required_compartments
	not input.compartments[name]
}

imports contains [owner, entry] if {
	some owner, section in input.compartments
	some entry in section.imports
}

# Library imports execute within the caller's trust boundary. Resolve the
# provider against its linked text input so build-directory names may vary.
buffer_libraries := {"freestanding", "compartment_helpers"}

egress_libraries := buffer_libraries | {"debug"} if data.firmware_diagnostics.egress_trace
else := buffer_libraries

https_libraries := {"crt", "freestanding", "stdio", "string"}
https_ingress_libraries := https_libraries | {"debug"} if data.firmware_diagnostics.https_ingress_trace
else := https_libraries

gateway_library_providers := {
	"https_ingress": https_ingress_libraries,
	"modbus_parser": buffer_libraries,
	"policy_enforcement": buffer_libraries,
	"policy_decision": {"locks"},
	"modbus_egress": egress_libraries,
}

allowed_library_provider(owner, entry) if {
	some provider in gateway_library_providers[owner]
	some section in input.compartments[provider].code.inputs
	section.section_name == ".text"
	section.file == entry.provided_by
}

reported_library_provider(entry) := entry.provided_by if is_string(entry.provided_by)
else := "<missing or invalid>"

violations contains concat("", ["unexpected library provider for ", owner, ": ", provider]) if {
	some [owner, entry] in imports
	gateway_library_providers[owner]
	entry.kind == "LibraryFunction"
	not allowed_library_provider(owner, entry)
	provider := reported_library_provider(entry)
}

calls contains [owner, entry.compartment_name, function] if {
	some imported in imports
	[owner, entry] := imported
	entry.kind == "CompartmentExport"
	function := split(entry.function, "(")[0]
}

# The linker also labels sealing-key imports as CompartmentExport. All other
# entries of this kind must identify their call target for the graph checks.
violations contains sprintf("unresolved compartment import: %s/%s", [owner, entry.export_symbol]) if {
	some imported in imports
	[owner, entry] := imported
	entry.kind == "CompartmentExport"
	not startswith(entry.export_symbol, "__export.sealing_type.")
	not resolved_call(entry)
}

resolved_call(entry) if {
	is_string(entry.compartment_name)
	is_string(entry.function)
}

required_calls := flow | {
	[ingress, "EnterpriseNetAPI", "network_socket_listen_tcp"],
	["OTFirewall", "shared_ethernet", "SharedEthernet::port0_send"],
	["OTFirewall", "shared_ethernet", "SharedEthernet::port0_receive"],
	["EnterpriseFirewall", "shared_ethernet", "SharedEthernet::port1_send"],
	["EnterpriseFirewall", "shared_ethernet", "SharedEthernet::port1_receive"],
} | ot_connection_calls

ot_connection_calls := {
	["modbus_shim", "network_shim", "network_shim_connect"],
	["network_shim", "OTNetAPI", "network_socket_connect_tcp"],
} if endpoint == "modbus_shim"
else := set()

flow := {
	[ingress, "modbus_parser", "modbus_parse_and_execute"],
	["modbus_parser", "policy_enforcement", "modbus_enforce_operation"],
	["policy_enforcement", "policy_decision", "modbus_policy_decide"],
	["policy_enforcement", "policy_decision", "modbus_policy_release_reply"],
	["policy_enforcement", "modbus_egress", "modbus_egress_execute"],
	["modbus_egress", endpoint, "modbus_ot_execute"],
}

violations contains sprintf("missing gateway call: %v", [edge]) if {
	some edge in required_calls - calls
}

violations contains sprintf("unexpected gateway call: %v", [edge]) if {
	some edge in calls
	[caller, callee, _] := edge
	some participant in [caller, callee]
	participant in gateway_compartments
	not allowed_call(edge)
}

allowed_call(edge) if edge in flow

allowed_call(edge) if edge in {
    ["policy_decision", "gateway_log", "log_policy"],
    ["https_ingress", "gateway_log", "log_http_response"],
    ["modbus_shim", "gateway_log", "log_ot_result"],
}

allowed_call(edge) if edge in {
    ["EnterpriseTCPIP", "gateway_status", "enterprise_ipv4_status"],
    ["OTTCPIP", "gateway_status", "ot_ipv4_status"],
}

allowed_call(["modbus_shim", "gateway_status", "ot_exchange_status"]) if endpoint == "modbus_shim"

allowed_call(["https_ingress", "gateway_status", "https_listener_status"]) if ingress == "https_ingress"

allowed_call(edge) if {
	ingress == "modbus_tcp_ingress"
	edge in framing_ingress_calls
}

# The decision status thread reads the clock and sleeps between LED updates.
allowed_call(["policy_decision", "scheduler", function]) if {
	function in {"thread_systemtick_get", "thread_sleep"}
}

# Keep the existing RTOS service access for the network and endpoint code.
# New gateway compartments acquire no direct scheduler or allocator imports by default.
allowed_call([caller, callee, _]) if {
	caller in (enterprise | ot | {ingress, "shared_ethernet", "ot_network_start",
		"network_shim", "modbus_shim", "simulated_ot"})
	callee in {"scheduler", "allocator"}
}

internal_network_callers := {
	"network_socket_create_and_bind": "NetAPI",
	"network_socket_connect_tcp_internal": "NetAPI",
	"network_stack_receive_frame": "Firewall",
	"dns_resolver_receive_frame": "Firewall",
	"initialize_dns_resolver": "Firewall",
	"network_host_resolve": "NetAPI",
}

violations contains sprintf("unexpected caller of internal network entry: %v", [edge]) if {
	some edge in calls
	[caller, callee, function] := edge
	some prefix in {"Enterprise", "OT"}
	callee in {concat("", [prefix, "TCPIP"]), concat("", [prefix, "DNS"])}
	suffix := internal_network_callers[function]
	caller != concat("", [prefix, suffix])
}

allowed_call([caller, callee, _]) if {
	some stack in [enterprise, ot]
	caller in stack
	callee in stack
}

allowed_call([caller, "randombytes", "randombytes"]) if {
	caller in {"https_ingress", "EnterpriseDNS", "OTDNS"}
}

allowed_call(["https_ingress", "EnterpriseNetAPI", "network_socket_listen_tcp"])

allowed_call(["https_ingress", "EnterpriseTCPIP", function]) if {
	function in {"network_start", "network_socket_accept_tcp", "network_socket_close",
		"network_socket_receive_preallocated", "network_socket_send"}
}

allowed_call(["ot_network_start", "OTTCPIP", "network_start"])
allowed_call(["network_shim", "OTNetAPI", "network_socket_connect_tcp"])

allowed_call(["network_shim", "OTTCPIP", "network_socket_local_port"]) if endpoint == "modbus_shim"

allowed_call(["network_shim", "OTTCPIP", function]) if {
	function in {"network_start", "network_socket_close",
		"network_socket_receive_preallocated", "network_socket_send"}
}

allowed_call(["modbus_shim", "network_shim", function]) if {
	endpoint == "modbus_shim"
	function in {"network_shim_connect", "network_shim_close", "network_shim_flush",
		"network_shim_receive", "network_shim_send", "network_shim_progress"}
}

ethernet_port := {"OTFirewall": "port0", "EnterpriseFirewall": "port1"}

allowed_call([caller, "shared_ethernet", function]) if {
	prefix := ethernet_port[caller]
	some operation in {"send", "receive", "event", "wait"}
	function == sprintf("SharedEthernet::%s_%s", [prefix, operation])
}

allowed_call([caller, "shared_ethernet", "SharedEthernet::link_up"]) if ethernet_port[caller]

# Prevent thread starts from bypassing the gateway call sequence.
ingress_entry := "modbus_tcp_ingress_run()" if ingress == "modbus_tcp_ingress"
else := "https_ingress_run()"

enterprise_threads := {
	["EnterpriseTCPIP", "ip_thread_entry()"],
	["EnterpriseFirewall", "ethernet_run_driver()"],
	["shared_ethernet", "shared_ethernet_run()"],
}

# Event logging is optional. A linked logger needs both its startup and worker threads.
logger_threads := {
	["gateway_log", "gateway_log_banner()"],
	["gateway_log", "gateway_log_run()"],
} if input.compartments.gateway_log
else := set()

sonata_support_threads := logger_threads | {["gateway_status", "gateway_status_run()"]}

startup_threads := {["cds_demo", "demo_start()"]} if ingress == "https_ingress"
else := set()

gateway_threads := enterprise_threads | sonata_support_threads | startup_threads | {
	[ingress, ingress_entry],
	["policy_decision", "policy_decision_status()"],
	["ot_network_start", "start_stack()"],
	["OTTCPIP", "ip_thread_entry()"],
	["OTFirewall", "ethernet_run_driver()"],
}

# Keep the report entries in an array so duplicate starts are counted separately.
reported_threads := [[thread.entry_point.compartment_name, thread.entry_point.function] |
	some thread in input.threads]

thread_violations(expected) := unexpected | wrong_count if {
	unexpected := {sprintf("unexpected gateway thread: %s/%s", entry) |
		some entry in reported_threads
		not entry in expected}
	wrong_count := {sprintf("expected one thread for %s/%s", entry) |
		some entry in expected
		count([1 | some actual in reported_threads
			actual == entry]) != 1}
}

violations contains message if {
	some message in thread_violations(gateway_threads)
}

violations contains "modbus_parser imports MMIO" if {
	some entry in input.compartments.modbus_parser.imports
	entry.kind == "MMIO"
}

# The Sonata Ethernet SPI window is 0x80301000..0x80302000. Check overlap
# as well as ownership so a wider or narrower capability cannot bypass this.
ethernet_mmio(entry) if {
	entry.kind == "MMIO"
	entry.start < 2150637568
	entry.start + entry.length > 2150633472
}

sonata_network_violations contains sprintf("Ethernet MMIO imported by %s", [owner]) if {
	some imported in imports
	[owner, entry] := imported
	ethernet_mmio(entry)
	owner != "shared_ethernet"
}

sonata_network_violations contains "shared_ethernet lacks the Sonata Ethernet SPI capability" if {
	count([entry | some entry in input.compartments.shared_ethernet.imports
		ethernet_mmio(entry)
		entry.start == 2150633472
		entry.length == 4096
		entry.permits_load
		entry.permits_store]) == 0
}

# Only the decision compartment may change the two status LEDs.
rgbled_mmio(entry) if {
	entry.kind == "MMIO"
	entry.start < 2147520544
	entry.start + entry.length > 2147520512
}

violations contains sprintf("RGB LED MMIO imported by %s", [owner]) if {
	some imported in imports
	[owner, entry] := imported
	rgbled_mmio(entry)
	owner != "policy_decision"
}

violations contains "policy_decision lacks the Sonata RGB LED capability" if {
	count([entry | some entry in input.compartments.policy_decision.imports
		rgbled_mmio(entry)
		entry.permits_load
		entry.permits_store]) == 0
}

ethernet_interrupt(entry) if {
	entry.kind == "SealedObject"
	entry.sealing_type.compartment == "scheduler"
	entry.sealing_type.key == "InterruptKey"
	# EthernetInterrupt is interrupt 2 in the Sonata board description.
	integer_from_hex_string(entry.contents, 0, 2) == 2
}

sonata_network_violations contains sprintf("Ethernet interrupt capability imported by %s", [owner]) if {
	some imported in imports
	[owner, entry] := imported
	ethernet_interrupt(entry)
	not allowed_ethernet_interrupt(owner, entry)
}

allowed_ethernet_interrupt("shared_ethernet", entry) if {
	integer_from_hex_string(entry.contents, 2, 2) == 257 # wait and acknowledge
}

# The Sonata entropy source observes Ethernet interrupts without acknowledging them.
allowed_ethernet_interrupt("randombytes", entry) if {
	integer_from_hex_string(entry.contents, 2, 2) == 1 # wait only
}

sonata_network_violations contains "shared_ethernet lacks the Ethernet interrupt capability" if {
	count([entry | some entry in input.compartments.shared_ethernet.imports
		ethernet_interrupt(entry)
		allowed_ethernet_interrupt("shared_ethernet", entry)]) == 0
}

violations contains sprintf("gateway shared-object import: %s/%s", [owner, entry.shared_object]) if {
	some imported in imports
	[owner, entry] := imported
	owner in gateway_compartments
	entry.kind == "SharedObject"
}

network_key_owners := {
	"__export.sealing_type.EnterpriseNetAPI.NetworkBindKey": "EnterpriseNetAPI",
	"__export.sealing_type.EnterpriseNetAPI.NetworkConnectionKey": "EnterpriseNetAPI",
	"__export.sealing_type.EnterpriseTCPIP.Socket": "EnterpriseTCPIP",
	"__export.sealing_type.OTNetAPI.NetworkBindKey": "OTNetAPI",
	"__export.sealing_type.OTNetAPI.NetworkConnectionKey": "OTNetAPI",
	"__export.sealing_type.OTTCPIP.Socket": "OTTCPIP",
}

sonata_network_violations contains sprintf("network sealing key imported by %s: %s", [owner, entry.export_symbol]) if {
	some imported in imports
	[owner, entry] := imported
	expected_owner := network_key_owners[entry.export_symbol]
	owner != expected_owner
}

network_key_names := {"NetworkBindKey", "NetworkConnectionKey", "Socket"}

socket_authority(entry) if {
	entry.kind == "SealedObject"
	entry.sealing_type.key in network_key_names
}

sail_network_violations contains message if some message in socket_violations(set())

sail_network_violations contains sprintf("network sealing key imported by %s: %s", [owner, symbol]) if {
	some [owner, entry] in imports
	symbol := entry.export_symbol
	startswith(symbol, "__export.sealing_type.")
	some key in network_key_names
	endswith(symbol, concat("", [".", key]))
}

sail_network_violations contains sprintf("Ethernet capability imported by %s", [owner]) if {
	some [owner, entry] in imports
	ethernet_mmio(entry)
}

sail_network_violations contains sprintf("Ethernet interrupt capability imported by %s", [owner]) if {
	some [owner, entry] in imports
	ethernet_interrupt(entry)
}

valid_socket_authority("https_ingress", entry) if {
	entry.sealing_type.compartment == "EnterpriseNetAPI"
	entry.sealing_type.key == "NetworkBindKey"
	integer_from_hex_string(entry.contents, 0, 2) == 0 # IPv4, zero padding
	integer_from_hex_string(entry.contents, 2, 2) == 443
	integer_from_hex_string(entry.contents, 4, 2) == 2 # one served client and one pending connection
	integer_from_hex_string(entry.contents, 6, 2) == 0
}

valid_socket_authority("modbus_tcp_ingress", entry) if {
	entry.sealing_type.compartment == "EnterpriseNetAPI"
	entry.sealing_type.key == "NetworkBindKey"
	integer_from_hex_string(entry.contents, 0, 2) == 0
	integer_from_hex_string(entry.contents, 2, 2) == 502
	integer_from_hex_string(entry.contents, 4, 2) == 2
	integer_from_hex_string(entry.contents, 6, 2) == 0
}

valid_socket_authority("modbus_shim", entry) if {
	endpoint == "modbus_shim"
	entry.sealing_type.compartment == "OTNetAPI"
	entry.sealing_type.key == "NetworkConnectionKey"
	integer_from_hex_string(entry.contents, 0, 2) == 0 # TCP, zero padding
	integer_from_hex_string(entry.contents, 2, 2) == 502
	host := string_from_hex_string(entry.contents, 8)
	host == data.firmware_deployment.approved_ot_host
	regex.match("^[A-Za-z0-9.:%-]+$", host)
	integer_from_hex_string(entry.contents, 4, 4) == count(host) + 1
}

violations contains "live OT audit requires a deployment profile with an approved OT host" if {
	endpoint == "modbus_shim"
	not data.firmware_deployment.approved_ot_host
}

socket_violations(owners) := unexpected | wrong_count if {
	unexpected := {sprintf("unexpected socket authority: %s/%s/%s",
		[owner, entry.sealing_type.compartment, entry.sealing_type.key]) |
		some [owner, entry] in imports
		socket_authority(entry)
		not permitted_socket_authority(owners, owner, entry)}
	wrong_count := {sprintf("expected one socket authority for %s", [owner]) |
		some owner in owners
		count([1 | some entry in input.compartments[owner].imports
			socket_authority(entry)]) != 1}
}

permitted_socket_authority(owners, owner, entry) if {
	owner in owners
	valid_socket_authority(owner, entry)
}

violations contains message if some message in sonata_network_violations
violations contains message if some message in socket_violations({ingress, endpoint} - {"simulated_ot"})

# Start at direct callees so each reachable path includes at least one call.
call_graph[caller] contains callee if {
	some edge in calls
	[caller, callee, _] := edge
}

reaches contains [caller, target] if {
	some caller, callees in call_graph
	some target in graph.reachable(call_graph, callees)
}

pipeline := {ingress, "modbus_parser", "policy_enforcement"}

violations contains sprintf("unexpected direct caller of modbus_egress: %s", [caller]) if {
	some caller, callees in call_graph
	"modbus_egress" in callees
	caller != "policy_enforcement"
}

violations contains sprintf("modbus_egress reachable from outside the pipeline: %s", [caller]) if {
	some path in reaches
	[caller, target] := path
	target == "modbus_egress"
	not caller in pipeline
}

violations contains sprintf("enterprise stack reaches OT stack: %s -> %s", [from, to]) if {
	some path in reaches
	[from, to] := path
	from in enterprise
	to in ot
}

violations contains sprintf("OT stack reaches enterprise stack: %s -> %s", [from, to]) if {
	some path in reaches
	[from, to] := path
	from in ot
	to in enterprise
}

thread_roots := {thread.entry_point.compartment_name | some thread in input.threads}
network_exempt := {ingress, "ot_network_start", "shared_ethernet"} | enterprise | ot
networked := enterprise | ot | {"network_shim", "shared_ethernet", "modbus_shim", "modbus_egress"}

violations contains sprintf("thread %s reaches the network but is not exempt: %s", [root, to]) if {
	some path in reaches
	[root, to] := path
	root in thread_roots
	not root in network_exempt
	to in networked
}
