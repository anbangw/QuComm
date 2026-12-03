#pragma once
#include <string_view>

namespace dqc::detail::viewer {
inline constexpr std::string_view render = R"DQC(    function render() {
        if (!S) return;
        const {
            t,
            round
        } = localTime(), state = snapshot(t);
        lastSnapshot = state;
        $('cycleInput').value = cycle;
        $('scrub').value = cycle;
        $('cycleValue').innerHTML = fmt(cycle) + ' <small>/ ' + short(S.total_cycles) + '</small>';
        $('iterationLabel').textContent = '第 ' + fmt(round + 1) + ' / ' + fmt(S.iterations) + ' 轮';
        $('eprValue').innerHTML = fmt(round * S.epr_per_iteration + upper(eprEnds, t)) + ' <small>/ ' +
            fmt(S.epr_per_iteration * S.iterations) + '</small>';
        let ports = S.slot_kinds.map((k, s) => k === 2 ? s : -1).filter(s => s >= 0),
            used = ports.filter(s => state.occupied.has(s)).length,
            busy = ports.filter(s => !!activeFor(s, t)).length,
            heldData = ports.filter(s => state.owners.has(s)).length;
        $('portsValue').innerHTML = used + ' <small>/ ' + ports.length + '</small>';
        $('portsNote').textContent = '执行 ' + busy + ' · 仅驻留 ' + (used - busy) + ' · 承载逻辑数据 ' + heldData;
        renderNetwork(t, state);
        renderDetails(t);
        renderMapping(t, state);
        drawTimeline(t);
        renderEvents(t, state);
        $('plus').disabled = cycle >= S.total_cycles;
        $('minus').disabled = cycle <= 0;
        $('play').disabled = !S.total_cycles;
    }

    function graphColumns(count) {
        const widths = [...new Set(S.links.map(e => e.to - e.from).filter(w => w > 1 && w <= Math.ceil(
            Math.sqrt(count) * 2)))];
        for (const w of widths)
            if (count % w === 0 && S.links.every(e => e.to - e.from === w || (e.to - e.from === 1 &&
                    Math.floor(e.from / w) === Math.floor(e.to / w)))) return w;
        const square = Math.sqrt(count);
        return Number.isInteger(square) ? Math.max(1, square) : Math.max(1, Math.ceil(Math.sqrt(count *
            1.5)));
    }

    function renderNetwork(t, state) {
        const svg = $('topology'),
            count = nodeIds.length,
            cols = graphColumns(count),
            w = 182,
            h = 99,
            gapX = 35,
            gapY = 45,
            margin = 28,
            W = cols * (w + gapX) - gapX + 2 * margin,
            H = Math.ceil(count / cols) * (h + gapY) - gapY + 2 * margin;
        let positions = new Map(nodeIds.map((n, i) => [n, {
            x: margin + (i % cols) * (w + gapX),
            y: margin + Math.floor(i / cols) * (h + gapY)
        }]));
        svg.setAttribute('viewBox', '0 0 ' + Math.max(W, 240) + ' ' + Math.max(H, 160));
        let pathEdges = new Set(),
            comm = selected === null ? null : S.communications[commOfEvent[selected]];
        if (comm)
            for (let i = 1; i < comm.path.length; i++) pathEdges.add([comm.path[i - 1], comm.path[i]]
                .sort((a, b) => a - b).join(':'));
        let content = '';
        S.links.forEach((e, i) => {
            const a = positions.get(e.from),
                b = positions.get(e.to);
            if (!a || !b) return;
            let ax = a.x + w / 2,
                ay = a.y + h / 2,
                bx = b.x + w / 2,
                by = b.y + h / 2,
                dx = bx - ax,
                dy = by - ay,
                scale = Math.min(w / 2 / Math.max(1, Math.abs(dx)), h / 2 / Math.max(1, Math
                    .abs(dy)));
            ax += dx * scale;
            ay += dy * scale;
            bx -= dx * scale;
            by -= dy * scale;
            let active = byLink[i].filter(e => e.start <= t && t < e.end),
                hot = active.length > 0,
                selectedPath = pathEdges.has(e.from + ':' + e.to),
                stroke = hot ? '#15796d' : selectedPath ? '#aa874b' : '#cbd5c8';
            content += '<g data-link="' + i + '" tabindex="0" role="button" aria-label="链路 N' +
                e.from + ' 到 N' + e.to + '"><title>N' + e.from + ' ↔ N' + e.to + ' · EPR ' + e
                .epr + ' · 新增排队 ' + e.queued + ' cycles</title><line x1="' + ax + '" y1="' +
                ay + '" x2="' + bx + '" y2="' + by +
                '" stroke="transparent" stroke-width="16"/><line x1="' + ax + '" y1="' + ay +
                '" x2="' + bx + '" y2="' + by + '" stroke="' + stroke + '" stroke-width="' + (
                    hot ? 4 : 2) + '" ' + (selectedPath && !hot ? 'stroke-dasharray="5 4"' :
                '') + '/>';
            if (hot) {
                let progress = (t - active[0].start) / Math.max(1, active[0].end - active[0]
                    .start);
                content += '<circle cx="' + (ax + (bx - ax) * progress) + '" cy="' + (ay + (by -
                    ay) * progress) + '" r="4" fill="#dfb264"/>';
            }
            content += '</g>';
        });
        nodeIds.forEach(n => {
            let {
                x,
                y
            } = positions.get(n), slots = nodeSlots[n], ports = slots.filter(s => S.slot_kinds[
                    s] === 2), buffers = slots.filter(s => S.slot_kinds[s] === 1), logical =
                state.mapping.map((s, q) => S.slot_nodes[s] === n ? q : -1).filter(q => q >= 0),
                chosen = $('nodeFilter').value === String(n), active = slots.filter(s =>
                    activeFor(s, t)).length;
            content += '<g data-node="' + n + '" tabindex="0" role="button" aria-label="QPU ' +
                n + '" class="' + (chosen ? 'node-selected' : '') + '"><rect x="' + x +
                '" y="' + y + '" width="' + w + '" height="' + h + '" rx="8" fill="' + (chosen ?
                    '#edf7ef' : '#fff') + '" stroke="' + (chosen ? '#15796d' : '#d8e1d4') +
                '" stroke-width="' + (chosen ? 2 : 1) + '"/><text x="' + (x + 12) + '" y="' + (
                    y + 21) + '" fill="#203532" font-size="13" font-weight="650">QPU ' + n +
                '</text><text x="' + (x + w - 12) + '" y="' + (y + 20) +
                '" text-anchor="end" fill="' + (active ? '#15796d' : '#829078') +
                '" font-size="10">' + active + ' active</text><text x="' + (x + 12) + '" y="' +
                (y + 39) + '" fill="#6e7e72" font-size="9">' + logical.length + ' logical · ' +
                buffers.filter(s => state.occupied.has(s)).length + '/' + buffers.length +
                ' buffer</text>';
            ports.slice(0, 9).forEach((s, i) => {
                let fill = activeFor(s, t) ? '#15796d' : state.owners.has(s) ?
                    '#8570a9' : state.occupied.has(s) ? '#e4bd78' : '#e6ece1';
                content += '<rect x="' + (x + 12 + i * 17) + '" y="' + (y + 49) +
                    '" width="13" height="15" rx="3" fill="' + fill + '"><title>通信位 s' +
                    s + (state.owners.has(s) ? ' · q' + state.owners.get(s) : '') +
                    '</title></rect>';
            });
            if (ports.length > 9) content += '<text x="' + (x + 166) + '" y="' + (y + 60) +
                '" font-size="8">+' + (ports.length - 9) + '</text>';
            let labels = logical.slice(0, 6).map(q => 'q' + q).join(' ') + (logical.length > 6 ?
                ' +' + (logical.length - 6) : '');
            content += '<text x="' + (x + 12) + '" y="' + (y + 84) +
                '" fill="#607368" font-size="9">' + (labels || '无逻辑数据') + '</text></g>';
        });
        svg.innerHTML = content;
    }

    function renderDetails(t) {
        const target = $('eventDetails');
        if (selected === null || !S.events[selected]) {
            target.innerHTML = '<div class="empty">这条线路没有物理操作。可在逻辑映射中查看初始布局。</div>';
            return;
        }
        let e = S.events[selected],
            duration = e.end - e.start,
            waiting = e.start - e.ready,
            state = t < e.ready ? (e.feedback_wait && t >= e.ready - e.feedback_wait ? '经典反馈中' :
            '等待依赖') : t < e.start ? '资源排队' : t < e.end ? (e.op === 'epr' ? 'EPR 准备中' : '执行中') : '已完成',
            comm = S.communications[commOfEvent[e.id]],
            progress = duration ? Math.max(0, Math.min(1, (t - e.start) / duration)) : Number(t >= e
                .end),
            slots = e.slots.map(s => '<button data-slot="' + s + '">s' + s + ' @ N' + S.slot_nodes[s] +
                '</button>').join(''),
            props = '<dl class="properties"><div><dt>执行区间</dt><dd>[' + fmt(e.start) + ', ' + fmt(e
            .end) + ')</dd></div><div><dt>时长</dt><dd>' + fmt(duration) +
            ' cycles</dd></div><div><dt>依赖就绪 / 新增排队</dt><dd>' + fmt(e.ready) + ' / ' + fmt(waiting) +
            '</dd></div><div><dt>经典反馈等待</dt><dd>' + fmt(e.feedback_wait) + ' cycles</dd></div></dl>';
        target.innerHTML = '<div class="event-title"><div><span class="event-name">' + esc(e.op) +
            '</span> <span class="muted mono">#' + e.id + '</span></div><span class="badge ' + (e
                .critical ? 'critical' : '') + '">' + (e.critical ? '关键路径 · ' : '') + state +
            '</span></div><div class="progress"><span style="width:' + (progress * 100) +
            '%"></span></div>' + props + '<div class="section-label">物理槽</div><div class="chips">' +
            slots + '</div>' + (waiting ? '<div class="callout wait">额外等待 <b>' + fmt(waiting) +
                ' cycles</b><br>' + e.wait_resources.map(esc).join(' · ') + '</div>' : '') + (comm ?
                '<div class="section-label">通信协议 / 路径</div><div class="route">' + esc(comm.kind) +
                ' · ' + (comm.logical.length ? comm.logical.map(q => 'q' + q).join(', ') : '辅助状态') +
                '<br>' + comm.path.map(n => 'N' + n).join(' → ') + '</div>' : '') + (e.cat_wire ===
                undefined ? '' : '<div class="section-label">Cat 扩展</div><div class="route">q' + e
                .cat_wire + ' · s' + e.cat_parent + ' → s' + e.cat_member + '</div>') +
            '<div class="section-label">依赖事件（点击回溯）' + (e.ir_gate === undefined ? '' : ' · IR #' + e
                .ir_gate) + '</div><div class="chips">' + e.dependencies.slice(0, 20).map(([id, lag]) =>
                '<button data-event="' + id + '">#' + id + (lag ? ' + ' + lag + 'c' : '') + '</button>')
            .join('') + e.blockers.filter(id => !e.dependencies.some(d => d[0] === id)).slice(0, 10)
            .map(id => '<button data-event="' + id + '">资源 #' + id + '</button>').join('') + '</div>' +
            (e.condition === undefined ? '' : '<div class="muted" style="font-size:11px">修正依赖测量 #' + e
                .condition + '；模拟保留固定修正时隙。</div>');
    }

    function renderMapping(t, state) {
        if ($('mapping').classList.contains('hidden')) return;
        let query = $('mapQuery').value.trim().toLowerCase(),
            items = state.mapping.map((s, q) => ({
                s,
                q,
                n: S.slot_nodes[s]
            })).filter(x => !query || ('q' + x.q).includes(query) || ('n' + x.n) === query || ('s' + x
                .s) === query),
            pages = Math.max(1, Math.ceil(items.length / 40));
        mapPage = Math.min(mapPage, pages - 1);
        $('mapTable').innerHTML =
            '<table><thead><tr><th>逻辑位</th><th>当前位置</th><th>槽类型 / 迁移</th></tr></thead><tbody>' + items
            .slice(mapPage * 40, (mapPage + 1) * 40).map(({
                    s,
                    q,
                    n
                }) => '<tr data-qubit="' + q + '"><td class="mono">q' + q + '</td><td class="mono">N' +
                n + ' / s' + s + '</td><td>' + kindName[S.slot_kinds[s]] + (state.transit.has(q) ?
                    ' <span class="badge">迁移 → N' + S.slot_nodes[state.transit.get(q).to] + '</span>' :
                    '') + '</td></tr>').join('') + '</tbody></table>';
        $('mapPage').textContent = (mapPage + 1) + ' / ' + pages + ' · ' + items.length + ' qubits';
        $('mapPrev').disabled = mapPage === 0;
        $('mapNext').disabled = mapPage + 1 >= pages;
    }

    function drawTimeline(t) {
        const box = $('timelineScroll'),
            canvas = $('timeline'),
            width = box.clientWidth,
            height = box.clientHeight,
            dpr = window.devicePixelRatio || 1,
            scroll = box.scrollTop;
        canvas.style.top = scroll + 'px';
        if (canvas.width !== Math.round(width * dpr) || canvas.height !== Math.round(height * dpr)) {
            canvas.width = Math.round(width * dpr);
            canvas.height = Math.round(height * dpr);
        }
        let ctx = canvas.getContext('2d');
        ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
        ctx.fillStyle = '#fcfdfa';
        ctx.fillRect(0, 0, width, height);
        let left = 128,
            right = width - 14,
            scale = (right - left) / Math.max(1, viewHi - viewLo),
            x = val => left + (val - viewLo) * scale,
            first = Math.max(0, Math.floor(scroll / 26)),
            last = Math.min(rows.length, first + Math.ceil(height / 26) + 1);
        hitBoxes = [];
        ctx.font = '10px ui-monospace,monospace';
        for (let i = first; i < last; i++) {
            let y = 34 + i * 26 - scroll,
                row = rows[i];
            if (y < 22) continue;
            ctx.fillStyle = i % 2 ? '#f5f8f1' : '#fcfdfa';
            ctx.fillRect(0, y, width, 26);
            ctx.fillStyle = row.kind === 'link' ? '#15796d' : '#758174';
            ctx.fillText(row.label, 10, y + 16);
            ctx.save();
            ctx.beginPath();
            ctx.rect(left, y, right - left, 26);
            ctx.clip();
            if (row.kind === 'slot') {
                let spans = resident[row.id],
                    start = Math.max(0, upper(spans, viewLo, a => a[1]) - 1);
                ctx.fillStyle = '#f1e4c6';
                for (let j = start; j < spans.length && spans[j][1] < viewHi; j++) {
                    const span = spans[j];
                    if (span[2] > viewLo) ctx.fillRect(x(span[1]), y + 7, Math.max(1, x(span[2]) - x(
                        span[1])), 12);
                }
            }
            let events = row.kind === 'slot' ? bySlot[row.id] : byLink[row.id],
                start = Math.max(0, lower(events, viewLo, e => e.end) - 1);
            for (let j = start; j < events.length && events[j].ready - events[j].feedback_wait <
                viewHi; j++) {
                let e = events[j];
                if (e.end < viewLo || e.ready - e.feedback_wait > viewHi || !matches(e)) continue;
                let a = x(e.start),
                    b = x(e.end);
                if (e.feedback_wait) {
                    ctx.fillStyle = '#d8aa8e';
                    ctx.fillRect(x(e.ready - e.feedback_wait), y + 9, Math.max(1, e.feedback_wait *
                        scale), 5);
                }
                if (e.start > e.ready) {
                    let qy = row.kind === 'link' ? y + 22 : y + 4,
                        qh = row.kind === 'link' ? 3 : 18;
                    ctx.fillStyle = '#fff0cf';
                    ctx.fillRect(x(e.ready), qy, a - x(e.ready), qh);
                    ctx.strokeStyle = '#dfb260';
                    ctx.setLineDash([2, 3]);
                    ctx.strokeRect(x(e.ready), qy, a - x(e.ready), qh);
                    ctx.setLineDash([]);
                    if (row.kind === 'link') hitBoxes.push({
                        a: Math.max(left, x(e.ready)),
                        b: Math.min(right, a),
                        y: qy - 1,
                        height: 5,
                        id: e.id
                    });
                }
                ctx.fillStyle = color(e);
                ctx.globalAlpha = ($('criticalOnly').checked && !e.critical) ? 0.2 : 1;
                ctx.fillRect(a, y + 5, Math.max(2, b - a), 16);
                ctx.globalAlpha = 1;
                if (e.id === selected) {
                    ctx.strokeStyle = '#182f29';
                    ctx.lineWidth = 2;
                    ctx.strokeRect(a - 1, y + 3, Math.max(4, b - a + 2), 20);
                    ctx.lineWidth = 1;
                } else if (e.critical) {
                    ctx.fillStyle = '#ba5f4a';
                    ctx.fillRect(a, y + 3, Math.max(2, b - a), 2);
                }
                if (b - a > 31) {
                    ctx.fillStyle = '#fff';
                    ctx.fillText(e.op, a + 4, y + 16);
                }
                hitBoxes.push({
                    a: Math.max(left, row.kind === 'link' ? a : Math.min(a, x(e.ready - e
                        .feedback_wait))),
                    b: Math.min(right, Math.max(a + 4, b)),
                    y: y + 3,
                    height: 18,
                    id: e.id
                });
            }
            ctx.restore();
        }
        ctx.fillStyle = '#f7f9f3';
        ctx.fillRect(0, 0, width, 29);
        ctx.strokeStyle = '#e0e6da';
        ctx.beginPath();
        ctx.moveTo(left, 0);
        ctx.lineTo(left, height);
        ctx.stroke();
        let rough = (viewHi - viewLo) / Math.max(2, Math.floor((right - left) / 100)),
            base = Math.pow(10, Math.floor(Math.log10(Math.max(1, rough)))),
            step = [1, 2, 5, 10].map(v => v * base).find(v => v >= rough) || base * 10;
        ctx.fillStyle = '#728073';
        for (let tick = Math.ceil(viewLo / step) * step; tick <= viewHi; tick += step) {
            let px = x(tick);
            ctx.fillText(short(tick), px + 4, 18);
            ctx.strokeStyle = '#dfe6da';
            ctx.beginPath();
            ctx.moveTo(px, 28);
            ctx.lineTo(px, height);
            ctx.stroke();
        }
        if (t >= viewLo && t <= viewHi) {
            let px = x(t);
            ctx.strokeStyle = '#bd684b';
            ctx.lineWidth = 1.5;
            ctx.beginPath();
            ctx.moveTo(px, 23);
            ctx.lineTo(px, height);
            ctx.stroke();
            ctx.fillStyle = '#bd684b';
            ctx.beginPath();
            ctx.moveTo(px - 4, 21);
            ctx.lineTo(px + 4, 21);
            ctx.lineTo(px, 27);
            ctx.fill();
        }
        ctx.fillStyle = '#6c7d70';
        ctx.fillText('RESOURCE / CYCLE', 10, 18);
        $('windowLabel').textContent = '本轮 ' + fmt(Math.round(viewLo)) + ' – ' + fmt(Math.round(
            viewHi)) + ' · ' + rows.length + ' 资源行';
    }

    function renderResources() {
        let links = S.links.map((e, i) => ({
                ...e,
                i
            })).sort((a, b) => b.queued - a.queued || b.active - a.active),
            topSlots = S.slot_kinds.map((k, s) => ({
                s,
                k,
                ...S.slot_usage[s]
            })).filter(x => x.k !== 0).sort((a, b) => b.held - a.held || b.occupied - a.occupied).slice(
                0, 7);
        $('linkStats').innerHTML = links.slice(0, 7).map(e =>
                '<div class="resource-row" data-hot-link="' + e.i +
                '" tabindex="0" role="button"><div class="resource-text"><b class="mono">N' + e.from +
                ' ↔ N' + e.to + '</b><span>' + e.epr + ' EPR · 等待 ' + fmt(e.queued) +
                'c</span></div><div class="bar"><span style="width:' + (S.period ? 100 * e.active / S
                    .period : 0) + '%"></span></div></div>').join('') ||
            '<div class="no-data">无物理通信链路</div>';
        $('slotStats').innerHTML = topSlots.map(e => '<div class="resource-row" data-hot-slot="' + e.s +
                '" tabindex="0" role="button"><div class="resource-text"><b class="mono">N' + S
                .slot_nodes[e.s] + ' / s' + e.s + '</b><span>驻留 ' + fmt(e.held) + 'c · ' + (S.period ?
                    100 * e.occupied / S.period : 0).toFixed(0) +
                '% 占用</span></div><div class="bar hold"><span style="width:' + (S.period ? 100 * e
                    .held / S.period : 0) + '%"></span></div></div>').join('') ||
            '<div class="no-data">无通信位或 buffer</div>';
        $('resourceNote').textContent = '新增排队累计 ' + fmt(S.queue_cycles) +
            ' request-cycles；不同请求可能重叠，不应相加作为完工时间。驻留 = 占用但未执行。链路条形表示至少有一对 EPR 在制备的时间占比。';
    }

    function renderEvents(t, state) {
        let list;
        if ($('eventScope').value === 'active') {
            list = state.active.filter(matches);
            const queued = eprs.filter(e => e.ready <= t && t < e.start && matches(e));
            const feedback = feedbackEvents.filter(e => e.ready - e.feedback_wait <= t && t < e.ready &&
                matches(e));
            list = [...queued, ...feedback, ...list].sort((a, b) => a.start - b.start || a.id - b.id);
        } else {
            let start = lower(maxEnd, viewLo);
            list = [];
            for (let i = start; i < sortedEvents.length && sortedEvents[i].start <= viewHi; i++)
                if (sortedEvents[i].end >= viewLo && matches(sortedEvents[i])) {
                    list.push(sortedEvents[i]);
                    if (list.length >= 120) break;
                }
        }
        $('eventCount').textContent = $('eventScope').value === 'active' ? list.length +
            ' 个执行 / 排队 / 反馈操作' : '时间窗内最多显示 120 条 · 点选检查依赖';
        $('eventTable').innerHTML = list.length ?
            '<table><thead><tr><th>事件</th><th>操作</th><th>区间</th><th>状态 / 等待</th></tr></thead><tbody>' +
            list.slice(0, 120).map(e => '<tr data-event="' + e.id + '" class="' + (e.id === selected ?
                    'selected' : '') + '"><td class="mono">#' + e.id + (e.critical ? ' ◇' : '') +
                '</td><td class="mono">' + esc(e.op) + '</td><td class="mono">' + fmt(e.start) + '–' +
                fmt(e.end) + '</td><td><span class="status-dot ' + (t < e.start ? 'wait' : t >= e.end ?
                    'done' : '') + '"></span>' + (e.feedback_wait && e.ready - e.feedback_wait <= t &&
                    t < e.ready ? '反馈' : t < e.start ? '等待' : t < e.end ? '执行' : '完成') + (e.start > e
                    .ready ? ' / ' + fmt(e.start - e.ready) + 'c' : '') + '</td></tr>').join('') +
            '</tbody></table>' : '<div class="empty">当前范围没有匹配操作。可跳到下一事件，或切换为「当前时间窗」。</div>';
    }

)DQC";
} // namespace dqc::detail::viewer
