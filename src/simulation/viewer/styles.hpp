#pragma once
#include <string_view>

namespace dqc::detail::viewer {
inline constexpr std::string_view styles = R"DQC(
:root {
    --ink:#203532;
    --muted:#6f8079;
    --paper:#f3f5f0;
    --panel:#fff;
    --line:#dce3db;
    --green:#15796d;
    --mint:#e0f1e9;
    --orange:#d99539;
    --blue:#6886b4;
    --purple:#8570a9;
    --red:#ba5f4a;
    --mono:ui-monospace,SFMono-Regular,Consolas,monospace
}
* {
    box-sizing:border-box
}
body {
    margin:0;
    background:var(--paper);
    color:var(--ink);
    font:14px/1.55 system-ui,-apple-system,"Segoe UI",sans-serif
}
button,input,select {
    font:inherit
}
button,select,input {
    border:1px solid var(--line);
    border-radius:7px;
    background:#fff;
    color:var(--ink)
}
button {
    padding:7px 12px;
    cursor:pointer;
    white-space:nowrap
}
button:hover {
    background:var(--mint);
    border-color:#a8cbbb
}
button:disabled {
    opacity:.4;
    cursor:default
}
button:focus-visible,input:focus-visible,select:focus-visible,[tabindex]:focus-visible {
    outline:3px solid #89b9ab;
    outline-offset:2px
}
.primary {
    background:var(--green);
    color:white;
    border-color:var(--green)
}
.primary:hover {
    background:#0d655b;
    color:white
}
.small {
    padding:3px 8px;
    font-size:12px
}
.mono {
    font-family:var(--mono)
}
.muted {
    color:var(--muted)
}
.badge {
    display:inline-block;
    padding:3px 8px;
    border-radius:4px;
    background:#edf1eb;
    font-size:11px;
    letter-spacing:.02em
}
.critical {
    color:var(--red);
    background:#fff0e9
}
.hidden {
    display:none!important
}
.nav {
    background:#203b35;
    color:#e5f0e9;
    display:flex;
    align-items:center;
    justify-content:space-between;
    padding:15px max(24px,calc((100vw - 1500px)/2));
    gap:16px
}
.brand {
    font-size:16px;
    font-weight:700;
    letter-spacing:.04em
}
.brand span {
    font-size:11px;
    opacity:.7;
    margin-left:16px;
    letter-spacing:.15em
}
.nav .buttons {
    display:flex;
    gap:8px
}
.nav button {
    background:transparent;
    color:#e5f0e9;
    border-color:#577168;
    font-size:12px
}
.nav button:hover {
    background:#36574b
}
main {
    max-width:1500px;
    margin:auto;
    padding:25px 24px 40px
}
.heading {
    display:flex;
    align-items:flex-start;
    justify-content:space-between;
    gap:20px;
    margin-bottom:19px
}
.eyebrow {
    font:10px var(--mono);
    letter-spacing:.16em;
    color:var(--green);
    margin-bottom:6px
}
h1 {
    font-size:27px;
    letter-spacing:-.02em;
    margin:0 0 6px;
    font-weight:650
}
h2 {
    font-size:14px;
    font-weight:650;
    margin:0
}
.heading p {
    margin:0;
    color:var(--muted);
    font-size:12px
}
.metadata {
    max-width:48%;
    text-align:right;
    font-size:12px;
    color:var(--muted);
    padding-top:6px
}
.metadata b {
    color:var(--ink);
    font-weight:550
}
.metrics {
    display:grid;
    grid-template-columns:repeat(4,1fr);
    gap:12px;
    margin-bottom:16px
}
.metric {
    background:var(--panel);
    border:1px solid var(--line);
    border-radius:9px;
    padding:14px 18px
}
.metric-label {
    font-size:11px;
    color:var(--muted);
    display:flex;
    justify-content:space-between
}
.metric-value {
    font:28px/1.4 var(--mono);
    letter-spacing:-.04em;
    margin:7px 0 3px
}
.metric-value small {
    font-size:13px;
    color:var(--muted);
    letter-spacing:0
}
.metric-note {
    font-size:11px;
    color:var(--muted)
}
.controls {
    background:var(--panel);
    border:1px solid var(--line);
    border-radius:9px;
    padding:14px 16px;
    margin-bottom:16px;
    position:sticky;
    top:8px;
    z-index:6;
    box-shadow:0 2px 8px #213d3510
}
.control-row {
    display:flex;
    align-items:center;
    gap:7px;
    flex-wrap:wrap
}
.controls .divider {
    height:25px;
    border-left:1px solid var(--line);
    margin:0 7px
}
.controls input[type=number] {
    width:118px;
    padding:6px 8px;
    font-family:var(--mono)
}
.controls select {
    padding:6px 7px;
    font-size:12px
}
.controls .hint {
    margin-left:auto;
    color:var(--muted);
    font-size:11px
}
.scrub {
    width:100%;
    accent-color:var(--green);
    display:block;
    margin:15px 0 3px;
    cursor:ew-resize
}
.ruler {
    display:flex;
    justify-content:space-between;
    font:10px var(--mono);
    color:var(--muted)
}
.grid {
    display:grid;
    grid-template-columns:minmax(0,1.55fr) minmax(330px,1fr);
    gap:16px
}
.panel {
    background:var(--panel);
    border:1px solid var(--line);
    border-radius:9px;
    overflow:hidden
}
.panel-head {
    display:flex;
    justify-content:space-between;
    align-items:center;
    padding:14px 16px;
    border-bottom:1px solid var(--line);
    gap:10px
}
.panel-head .subtitle {
    font-size:11px;
    color:var(--muted);
    margin-top:2px
}
.panel-head select,.panel-head input {
    padding:5px 8px;
    font-size:12px
}
.legend {
    display:flex;
    gap:12px;
    flex-wrap:wrap;
    font-size:10px;
    color:var(--muted);
    padding:10px 16px;
    border-top:1px solid var(--line)
}
.legend span:before {
    content:"";
    display:inline-block;
    width:8px;
    height:8px;
    border-radius:2px;
    background:var(--c);
    margin-right:5px
}
.topology {
    width:100%;
    height:318px;
    display:block;
    background:linear-gradient(135deg,#fafcf8,#f6f9f3)
}
.topology text {
    font-family:var(--mono)
}
.topology [data-node],.topology [data-link] {
    cursor:pointer
}
.node-selected {
    filter:drop-shadow(0 0 3px #15796d60)
}
.tabs {
    display:flex;
    gap:4px
}
.tabs button {
    border:0;
    font-size:12px;
    background:transparent;
    padding:5px 10px
}
.tabs button.active {
    background:var(--mint);
    color:var(--green)
}
.inspect-content {
    padding:16px;
    height:352px;
    overflow:auto
}
.event-title {
    display:flex;
    justify-content:space-between;
    align-items:center;
    margin-bottom:12px
}
.event-name {
    font:22px var(--mono);
    font-weight:600
}
.properties {
    display:grid;
    grid-template-columns:1fr 1fr;
    gap:10px 14px;
    margin:10px 0
}
.properties dt {
    color:var(--muted);
    font-size:10px;
    margin-bottom:2px
}
.properties dd {
    margin:0;
    font:12px var(--mono);
    overflow-wrap:anywhere
}
.callout {
    padding:10px 12px;
    background:#f5f7f1;
    border-left:3px solid #c8d6b5;
    font-size:12px;
    margin:12px 0
}
.callout.wait {
    background:#fff5e5;
    border-color:var(--orange)
}
.chips {
    display:flex;
    flex-wrap:wrap;
    gap:4px;
    margin:6px 0
}
.chips button {
    padding:3px 7px;
    font:11px var(--mono)
}
.route {
    font:12px var(--mono);
    line-height:1.8;
    color:var(--green)
}
.progress {
    height:5px;
    background:#e8ece4;
    border-radius:5px;
    overflow:hidden;
    margin:9px 0
}
.progress span {
    display:block;
    height:100%;
    background:var(--green)
}
.full {
    grid-column:1/-1
}
.timeline-tools {
    display:flex;
    align-items:center;
    gap:8px;
    flex-wrap:wrap
}
.timeline-tools label {
    font-size:11px;
    color:var(--muted)
}
.timeline-tools input[type=search] {
    width:210px
}
.timeline-tools input[type=checkbox] {
    accent-color:var(--green);
    vertical-align:middle
}
.timeline-scroll {
    height:365px;
    overflow-y:auto;
    position:relative;
    background:#fcfdfa
}
.timeline-space {
    width:1px;
    pointer-events:none
}
.timeline-canvas {
    position:absolute;
    left:0;
    top:0;
    width:100%;
    height:365px;
    touch-action:pan-y
}
.timeline-footer {
    display:flex;
    justify-content:space-between;
    align-items:center;
    padding:8px 15px;
    border-top:1px solid var(--line);
    font-size:10px;
    color:var(--muted)
}
.bottom {
    margin-top:16px
}
.resource-content {
    padding:8px 16px 15px
}
.resource-grid {
    display:grid;
    grid-template-columns:1fr 1fr;
    gap:20px
}
.section-label {
    font-size:11px;
    color:var(--muted);
    margin:7px 0 8px
}
.resource-row {
    padding:7px 0;
    border-bottom:1px solid #eef1eb;
    cursor:pointer
}
.resource-row:hover {
    background:#f5f8f1
}
.resource-text {
    display:flex;
    justify-content:space-between;
    gap:6px;
    font-size:11px
}
.bar {
    height:4px;
    margin-top:6px;
    border-radius:4px;
    background:#eef1e9;
    overflow:hidden
}
.bar span {
    display:block;
    height:100%;
    background:var(--green)
}
.bar.hold span {
    background:var(--orange)
}
.resource-note {
    font-size:10px;
    color:var(--muted);
    margin-top:12px
}
.table-wrap {
    max-height:284px;
    overflow:auto
}
table {
    border-collapse:collapse;
    width:100%;
    font-size:11px;
    text-align:left
}
th {
    font-weight:500;
    color:var(--muted);
    position:sticky;
    top:0;
    background:#f8faf5;
    z-index:1
}
th,td {
    padding:8px 12px;
    border-bottom:1px solid #eef1eb;
    white-space:nowrap
}
tbody tr {
    cursor:pointer
}
tbody tr:hover,tbody tr.selected {
    background:#eaf5ee
}
.status-dot {
    display:inline-block;
    width:6px;
    height:6px;
    border-radius:50%;
    background:var(--green);
    margin-right:6px
}
.status-dot.wait {
    background:var(--orange)
}
.status-dot.done {
    background:#a8b3a5
}
.empty {
    color:var(--muted);
    font-size:12px;
    padding:30px 15px;
    text-align:center
}
.map-toolbar {
    display:flex;
    gap:8px;
    align-items:center;
    margin-bottom:10px
}
.map-toolbar input {
    width:100%;
    padding:6px 8px;
    font-size:12px
}
.pager {
    display:flex;
    align-items:center;
    justify-content:space-between;
    font-size:11px;
    color:var(--muted);
    margin-top:10px
}
.foot {
    display:flex;
    justify-content:space-between;
    margin-top:18px;
    font-size:10px;
    color:var(--muted);
    gap:15px
}
kbd {
    font:10px var(--mono);
    background:#eef1e9;
    padding:2px 5px;
    border-radius:3px
}
.no-data {
    padding:14px;
    color:var(--muted)
}
#loadStatus {
    font-size:11px;
    color:var(--muted)
}
@media(max-width:1000px) {
    .grid {
        grid-template-columns:minmax(0,1.3fr) minmax(290px,1fr)
    }
    .metadata {
        max-width:46%
    }
    .controls .hint {
        display:none
    }
    .metric-value {
        font-size:24px
    }
    .resource-grid {
        grid-template-columns:1fr;
        gap:6px
    }
    .resource-content {
        max-height:360px;
        overflow:auto
    }
}
@media(max-width:760px) {
    main {
        padding:18px 12px
    }
    .nav {
        padding:13px 15px
    }
    .brand span {
        display:none
    }
    .heading {
        display:block
    }
    .metadata {
        max-width:100%;
        text-align:left
    }
    .metrics {
        grid-template-columns:1fr 1fr;
        gap:8px
    }
    .metric {
        padding:10px 12px
    }
    .metric-value {
        font-size:22px
    }
    .grid {
        grid-template-columns:1fr
    }
    .full {
        grid-column:auto
    }
    .control-row {
        gap:5px
    }
    .controls {
        padding:10px;
        top:0
    }
    .controls button {
        padding:6px 9px
    }
    .controls .divider {
        margin:0 2px
    }
    .timeline-tools input[type=search] {
        width:145px
    }
    .timeline-tools {
        gap:5px
    }
    .panel-head {
        padding:12px
    }
    .inspect-content {
        height:285px
    }
    .resource-grid {
        grid-template-columns:1fr
    }
    .full>.panel-head {
        align-items:flex-start;
        flex-direction:column
    }
    .foot {
        display:block
    }
    .topology {
        height:220px
    }
}
)DQC";
} // namespace dqc::detail::viewer
