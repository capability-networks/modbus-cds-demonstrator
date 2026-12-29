---
title: "Sharing edge AI results across trust boundaries"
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

# Sharing edge AI results across trust boundaries

Edge AI systems produce alerts, counts and decisions that other networks need. A cross-domain gateway lets operators choose which results may leave a site and which settings may be changed remotely.

<div class="flow" aria-label="An enterprise application exchanges approved results and control requests with a local AI system through a policy gateway.">
<div class="flow-node"><strong>Enterprise application</strong><span>Uses approved results</span></div>
<span class="arrow" aria-hidden="true">⇄</span>
<div class="flow-node"><strong>Cross-domain gateway</strong><span>Checks each exchange</span></div>
<span class="arrow" aria-hidden="true">⇄</span>
<div class="flow-node"><strong>Edge AI system</strong><span>Holds inputs and model</span></div>
</div>

## What should cross the boundary?

Sensor data can reveal personal activity or proprietary production methods. The model can itself embody valuable training work. Sharing a decision through a narrow interface allows the inputs and model files to stay on site. Even an approved result can disclose more over time, so operators must decide who may request it and how often.

## The occupancy demonstrator

The Edge AI device (Raspberry Pi 4) analyses webcam frames with a Coral USB Accelerator. Its detector has no external network interface. It counts people locally and publishes a presence bit to a separate Modbus service (stored in a holding register).

- **Read a result.** An enterprise client authenticates to Gateway (prototyped on lowRISC's Sonata One) over HTTPS and reads holding register 0. The gateway retrieves the value over Modbus TCP. A value of 1 appears as “Person detected” in the client. Frames, bounding boxes and headcounts stay on the Edge AI device.
- **Change one setting.** Writing 600 to register 1 sets the confidence threshold to 60%. The occupancy policy allows values from 0 to 1000 (0–100%). Policy blocks writes to the occupancy result and access to other registers.

The gateway checks that the reply matches the request. The Pi produces the binary value and the client checks its range. [Demo and setup](https://github.com/capability-networks/modbus-cds-demonstrator/blob/8d7acc4f260cfd51d73a6f66c7b179e1d67d6c90/src/cds_demo/occupancy.md)

## What CHERI protects

[CHERI](https://www.cheri-alliance.org) places the gateway’s network interfaces, parser and policy functions in separate hardware-enforced compartments. The parser can submit an operation for checking. Only the enforcement compartment can send an approved operation to egress. The enterprise interface offers no route to download or replace the model. Protecting the model file and inference runtime on the edge device remains a local responsibility.

## Discuss an edge AI pilot

We’re looking for industrial operators and systems integrators with pressing use cases for industrial cross domain solutions where CHERI may help.

[Contact Capability Networks](https://capabilitynetworks.com/contact-us/) · [hello@capabilitynetworks.com](mailto:hello@capabilitynetworks.com)
