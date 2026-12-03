#pragma once
#include <string_view>

namespace dqc::detail::viewer {
inline constexpr std::string_view document_head = R"DQC(<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>DQC · Cycle Explorer</title>
<style>)DQC";
inline constexpr std::string_view document_body = R"DQC(</style>
</head>
<body>
<header class="nav"><div class="brand">DQC <span>CYCLE EXPLORER</span></div><div class="buttons"><button id="importButton">载入 JSON</button><button id="downloadButton">导出数据 ↓</button><input type="file" id="fileInput" accept=".json,application/json" hidden></div></header>
<main>
<div class="heading"><div><div class="eyebrow">DISTRIBUTED QUANTUM EXECUTION</div><h1>逐 cycle 执行观察</h1><p>沿着时间线，观察每个 qubit 的位置、每条路径与每一次资源等待。</p></div><div class="metadata" id="metadata"></div></div>
<div class="metrics">
<div class="metric"><div class="metric-label">当前 cycle <span id="iterationLabel"></span></div><div class="metric-value" id="cycleValue">0</div><div class="metric-note" id="periodNote"></div></div>
<div class="metric"><div class="metric-label">EPR 制备完成 <span>逐物理链路计数</span></div><div class="metric-value" id="eprValue">0</div><div class="metric-note" id="eprNote"></div></div>
<div class="metric"><div class="metric-label">通信位占用 <span>活动 + 驻留</span></div><div class="metric-value" id="portsValue">0</div><div class="metric-note" id="portsNote"></div></div>
<div class="metric"><div class="metric-label">关键路径中的 EPR 制备 <span>每轮</span></div><div class="metric-value" id="criticalValue">0</div><div class="metric-note" id="criticalNote"></div></div>
</div>
<section class="controls" aria-label="时间控制">
<div class="control-row"><button id="reset" title="回到开始" aria-label="回到开始">|‹</button><button id="prevEvent" title="上一个变化" aria-label="上一个事件">‹ 事件</button><button id="minus" aria-label="前一个 cycle">−1</button><button id="play" class="primary" aria-label="播放">▶ 播放</button><button id="plus" aria-label="后一个 cycle">+1</button><button id="nextEvent" title="下一个变化" aria-label="下一个事件">事件 ›</button><button id="end" title="跳到结束" aria-label="跳到结束">›|</button><span class="divider"></span><label for="cycleInput" class="muted small">Cycle</label><input id="cycleInput" type="number" min="0" step="1" value="0"><select id="speed" aria-label="播放速度"><option value="20">20 cycles/s</option><option value="200" selected>200 cycles/s</option><option value="2000">2k cycles/s</option><option value="20000">20k cycles/s</option></select><span class="hint"><kbd>Space</kbd> 播放 · <kbd>←</kbd> <kbd>→</kbd> 单步 · <kbd>Shift</kbd> 跳事件</span></div>
<input type="range" id="scrub" class="scrub" min="0" max="1" step="1" value="0" aria-label="Cycle 时间轴"><div class="ruler"><span>0</span><span id="loadStatus">本地离线回放</span><span id="lastCycle"></span></div>
</section>
<div class="grid">
<section class="panel"><div class="panel-head"><div><h2>硬件与通信路径</h2><div class="subtitle">点选节点筛选时间线，点选链路查看 EPR</div></div><select id="nodeFilter" aria-label="筛选节点"><option value="">全部节点</option></select></div><svg id="topology" class="topology" role="img" aria-label="QPU 网络与当前通信位状态"></svg><div class="legend"><span style="--c:#15796d">EPR 准备 / 执行</span><span style="--c:#e4bd78">占用但未执行</span><span style="--c:#8570a9">逻辑数据驻留</span><span style="--c:#e0e7dc">空闲</span></div></section>
<section class="panel"><div class="panel-head"><h2>执行细节</h2><div class="tabs"><button id="eventTab" class="active">事件</button><button id="mapTab">逻辑映射</button></div></div><div id="eventDetails" class="inspect-content"></div><div id="mapping" class="inspect-content hidden"><div class="map-toolbar"><input id="mapQuery" type="search" placeholder="查找 q17 / N2 / s40" aria-label="搜索逻辑 qubit"></div><div id="mapTable"></div><div class="pager"><button id="mapPrev" class="small">上一页</button><span id="mapPage"></span><button id="mapNext" class="small">下一页</button></div></div></section>
<section class="panel full"><div class="panel-head"><div><h2>资源时间线</h2><div class="subtitle">淡色区段表示持有 qubit；橙色区段表示等待制备通道</div></div><div class="timeline-tools"><input id="filter" type="search" placeholder="筛选 q17 / s42 / N2 / epr" aria-label="筛选事件"><label><input id="showData" type="checkbox"> 数据位</label><label><input id="criticalOnly" type="checkbox"> 关键路径</label><button id="zoomOut" class="small" aria-label="缩小时间线">−</button><button id="zoomIn" class="small" aria-label="放大时间线">+</button><button id="fit" class="small">整轮</button></div></div><div id="timelineScroll" class="timeline-scroll"><div id="timelineSpace" class="timeline-space"></div><canvas id="timeline" class="timeline-canvas" role="img" aria-label="可缩放资源时间线；点击区段检查事件"></canvas></div><div class="timeline-footer"><span id="windowLabel"></span><span>滚动查看资源 · Ctrl/⌘ + 滚轮缩放 · 区间为 [start, end)</span></div></section>
</div>
<div class="grid bottom">
<section class="panel"><div class="panel-head"><div><h2>瓶颈定位</h2><div class="subtitle">点选热点，跳到对应等待或占用区间</div></div><span class="badge">每轮统计</span></div><div class="resource-content"><div class="resource-grid"><div><div class="section-label">链路制备与新增排队</div><div id="linkStats"></div></div><div><div class="section-label">通信位 / buffer 的驻留</div><div id="slotStats"></div></div></div><div class="resource-note" id="resourceNote"></div></div></section>
<section class="panel"><div class="panel-head"><div><h2>物理操作</h2><div class="subtitle" id="eventCount"></div></div><select id="eventScope" aria-label="事件列表范围"><option value="active">当前 cycle</option><option value="window">当前时间窗</option></select></div><div id="eventTable" class="table-wrap"></div></section>
</div>
<footer class="foot"><span>确定性资源模拟 · 固定编译门序与路径 · EPR 制备必定成功 · 1 cycle = 0.1 CX 时间</span><span>不假定物理时钟的 ns 标定。当前比较保留编译器的 EPR 数。</span></footer>
</main>
<script id="simulation-data" type="application/json">)DQC";
} // namespace dqc::detail::viewer
