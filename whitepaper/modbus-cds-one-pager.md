---
title: "Secure control across trust boundaries"
lang: en-GB
---

<!-- Render with pandoc --standalone, then print the HTML to A4 PDF
     with background graphics enabled and browser headers and footers disabled. -->

<style>
@page { size: A4; margin: 0; }
:root {
  --paper: #101d1b;
  --ink: #eef6f2;
  --muted: #aac1ba;
  --accent: #a9f2cf;
  --line: #325048;
}
* { box-sizing: border-box; }
html { background: var(--paper); }
body {
  width: 210mm;
  max-width: none;
  min-height: 297mm;
  margin: 0 auto;
  padding: 13mm 17mm 8mm;
  hyphens: none;
  background: radial-gradient(ellipse at 95% 0%, #193c32 0%, transparent 52%), var(--paper);
  color: var(--ink);
  font: 11pt/1.42 -apple-system, BlinkMacSystemFont, "Helvetica Neue", sans-serif;
  print-color-adjust: exact;
  -webkit-print-color-adjust: exact;
}
#title-block-header { display: none; }
.brand {
  display: flex;
  align-items: center;
  gap: 3mm;
  border-bottom: .25mm solid var(--line);
  padding-bottom: 5mm;
  margin-bottom: 7mm;
}
.brand svg { width: 12mm; height: 12mm; border: .25mm solid var(--line); border-radius: 2.4mm; }
.brand strong { display: block; color: var(--accent); letter-spacing: .01em; }
.brand span { display: block; color: var(--muted); font-size: 9.5pt; }
h1 { font-size: 34pt; line-height: 1.04; letter-spacing: -.04em; margin: 0 0 5mm; max-width: 155mm; }
h2 { color: var(--accent); font-size: 14pt; margin: 4mm 0 1.8mm; letter-spacing: -.015em; }
p { margin: 0 0 3.3mm; }
h1 + p { font-size: 13pt; line-height: 1.4; max-width: 158mm; }
.flow {
  display: grid;
  grid-template-columns: 1fr auto 1.22fr auto 1fr;
  gap: 2.5mm;
  align-items: center;
  margin: 4mm 0;
}
.flow-node { display: flex; flex-direction: column; justify-content: center; text-align: center; min-height: 20mm; padding: 3mm; border: .25mm solid var(--line); border-radius: 2mm; background: #132622; }
.flow-node:nth-of-type(2) { border-color: var(--accent); }
.flow-node strong, .flow-node span { display: block; }
.flow-node strong { font-size: 10.5pt; }
.flow-node span { color: var(--muted); font-size: 9.2pt; }
.arrow { color: var(--accent); font-size: 15pt; }
ul { margin: 1mm 0 3mm; padding-left: 5mm; }
li { padding-left: 1mm; margin: 1.25mm 0; }
li::marker { color: var(--accent); }
body a:link, body a:visited { color: #d6ffeb; text-decoration: underline; text-underline-offset: .18em; }
hr { border: 0; border-top: .25mm solid var(--line); margin: 4mm 0 3mm; }
hr + p { color: var(--muted); font-size: 9.5pt; }
@media screen and (max-width: 210mm) {
  body { width: auto; min-height: 100vh; padding: 7vw; }
  h1 { font-size: clamp(24pt, 6vw, 36pt); }
  .flow { gap: 1.5mm; }
}
</style>

<div class="brand">
<svg xmlns="http://www.w3.org/2000/svg" width="512" height="512" viewBox="0 0 512 512" role="img" aria-labelledby="mark-title">
  <title id="mark-title">Capability Networks gateway mark</title>
  <rect width="512" height="512" rx="96" fill="#101d1b"/>
  <g fill="none" stroke="#a9f2cf" stroke-width="24" stroke-linejoin="round">
    <path d="M126 256h65m130 0h65"/>
    <rect x="58" y="222" width="68" height="68" rx="8"/>
    <rect x="191" y="150" width="130" height="212" rx="15"/>
    <rect x="386" y="222" width="68" height="68" rx="8"/>
  </g>
</svg>
<div><strong>Capability Networks</strong><span>Control through capability</span></div>
</div>

# Secure Control Across Trust Boundaries

A CHERI demonstrator for policy-controlled access to operational technology.

<div class="flow" aria-label="Client traffic passes through Sonata before reaching the OT device">
<div class="flow-node"><strong>Control application</strong><span>HTTPS or Modbus TCP<br>(Client VLAN)</span></div>
<span class="arrow" aria-hidden="true">→</span>
<div class="flow-node"><strong>Prototype CHERI gateway</strong><span>Parse and validate the request<br>Enforce policy</span></div>
<span class="arrow" aria-hidden="true">→</span>
<div class="flow-node"><strong>OT device</strong><span>Modbus TCP<br>(OT VLAN)</span></div>
</div>

## Use cases under exploration

- **Enterprise HTTPS → OT Modbus control.** An enterprise application changes a pump speed setpoint through a Restful API. The Gateway terminates TLS and maps the request to a holding-register operation. A denied write returns HTTP 403. The client can only read back the setpoint through replicated data sent from the OT network through a one-way data diode.
- **Modbus TCP → Modbus TCP policy proxy.** An existing Modbus TCP client (such as a PLC) connects on the protected client VLAN. The gateway terminates the Modbus TCP session and checks each request against policy before forwarding an allowed operation to the OT device. The client receives a native Modbus response or exception.

## How CHERI enforces separation

- **Policy controls access to OT devices:** Ingress, request parsing, policy enforcement, policy decisions and OT egress each run in a separate compartment. CHERI isolates their code and data and restricts calls between them. Requests reach the OT device only through egress. Only the enforcement compartment can call egress, and it does so only after the policy decision compartment approves the operation.
- **Each network has its own stack:** The ingress and egress networks each have a dedicated TCP/IP stack running in its own CHERI compartment. Each network has its own firewall and socket sealing keys. In the demonstrator, the two networks use separate VLANs on a shared Ethernet controller. The VLAN-aware driver owns the hardware capability and is trusted to keep their frames separate.

## The prototype

The gateway runs on a lowRISC Sonata One board connected to a simulated OT device. In the pump demo, an operator can use a browser to read the speed setpoint, apply an allowed value, then see the gateway block an out-of-range write. A separate firmware image lets a standard Modbus TCP client exercise the same policy controls. The policy is configured in TOML so the prototype can explore different register ranges and permitted values.
Both interfaces use the same policy controls, so the rules governing what can reach the OT device apply whether the request comes from a dashboard or a Modbus client.

---

**Source and build instructions** · [Capability Networks on GitHub](https://github.com/capability-networks/modbus-cds-demostrator)
