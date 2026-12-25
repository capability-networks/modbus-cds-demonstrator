---
title: "Controlling industrial equipment across trust boundaries"
lang: en-GB
---

<!-- Render both PDFs from the repository root with python3 whitepaper/render.py. -->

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
  padding: 10mm 16mm 7mm;
  hyphens: none;
  background: radial-gradient(ellipse at 95% 0%, #193c32 0%, transparent 52%), var(--paper);
  color: var(--ink);
  font: 11pt/1.35 -apple-system, BlinkMacSystemFont, "Helvetica Neue", sans-serif;
  print-color-adjust: exact;
  -webkit-print-color-adjust: exact;
}
#title-block-header { display: none; }
.brand {
  display: flex;
  align-items: center;
  gap: 3mm;
  border-bottom: .25mm solid var(--line);
  padding-bottom: 3mm;
  margin-bottom: 3mm;
}
.brand svg { width: 12mm; height: 12mm; border: .25mm solid var(--line); border-radius: 2.4mm; }
.brand strong { display: block; color: var(--accent); letter-spacing: .01em; }
.brand span { display: block; color: var(--muted); font-size: 9.5pt; }
h1 { font-size: 34pt; line-height: 1.04; letter-spacing: -.04em; margin: 0 0 5mm; max-width: 155mm; }
h2 { color: var(--accent); font-size: 14pt; margin: 3mm 0 1.3mm; letter-spacing: -.015em; }
p { margin: 0 0 2.8mm; }
h1 + p { font-size: 13pt; line-height: 1.4; max-width: 158mm; }
.flow {
  display: grid;
  grid-template-columns: 1fr auto 1.22fr auto 1fr;
  gap: 2.5mm;
  align-items: center;
  margin: 4mm 0;
}
.flow-node { display: flex; flex-direction: column; justify-content: center; text-align: center; min-height: 17mm; padding: 3mm; border: .25mm solid var(--line); border-radius: 2mm; background: #132622; }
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

# Controlling industrial equipment across trust boundaries

An enterprise application may need to read a device setting or change a setpoint. A cross-domain gateway lets the operator specify which readings may leave the operational network and which commands may reach the equipment.

<div class="flow" aria-label="A control application exchanges readings and approved commands with an industrial device through a policy gateway.">
<div class="flow-node"><strong>Control application</strong><span>Reads or changes a setting</span></div>
<span class="arrow" aria-hidden="true">⇄</span>
<div class="flow-node"><strong>Cross-domain gateway</strong><span>Checks each exchange</span></div>
<span class="arrow" aria-hidden="true">⇄</span>
<div class="flow-node"><strong>Industrial device</strong><span>Holds the setpoint</span></div>
</div>

## What should cross the boundary?

A maintenance dashboard needs the pump’s commanded speed. A control application also needs permission to change it. The operator can permit reads while limiting writes to an agreed range.

## The pump demonstrator

A browser client uses mutually authenticated HTTPS to reach the gateway (protyped using lowRISC's Sonata One). The gateway maps the pump request to a Modbus operation on a simulated OT device. The operator can exercise two controls:

- **Reading the setpoint.** The gateway policy permits reading holding register 15 and returns the commanded setpoint over HTTPS. This reading of data represents a simplified uni-directional data flow (with protocol breaks) between the seperate zones of trust.
- **Change the setpoint.** The gateway policy permits a single-register write to register 15 with a value in the range 4096 to 4351. A write of 4128 succeeds when the device acknowledges it. A subsequent write of 5000 returns HTTP 403, leaving the setpoint unchanged.

The demo directly interpose an existing Modbus TCP connection. In this configuration, the gateway accepts Modbus TCP requests, checks them against the same register and value limits, and returns either the device result or a Modbus error response. [Demo and setup](https://github.com/capability-networks/modbus-cds-demonstrator#pump-speed-setpoint-api)

## What CHERI protects

[CHERI](https://www.cheri-alliance.org) separates the network stacks, parser and policy functions into hardware-enforced compartments. The parser can submit an operation for checking. Only the enforcement compartment can invoke OT egress after approval. The two networks use separate VLANs on one Ethernet controller and rely on the shared driver to keep their traffic separate.

## Discuss an Industrial pilot

We’re looking for industrial operators and systems integrators with pressing use cases for industrial cross domain solutions where CHERI may help.

[Contact Capability Networks](https://capabilitynetworks.com/contact-us/) · [hello@capabilitynetworks.com](mailto:hello@capabilitynetworks.com)
