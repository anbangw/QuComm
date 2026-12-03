#pragma once
#include <string_view>

namespace dqc::detail::viewer {
inline constexpr std::string_view state = R"DQC(</script>
<script>
'use strict';
(() => {
    const $ = id => document.getElementById(id);
    const esc = value => String(value).replace(/[&<>"']/g, c => ({
        '&': '&amp;',
        '<': '&lt;',
        '>': '&gt;',
        '"': '&quot;',
        "'": '&#39;'
    } [c]));
    const fmt = value => Number(value).toLocaleString('en-US');
    const short = value => Math.abs(value) >= 1000000 ? (value / 1000000).toFixed(1) + 'm' : Math.abs(
        value) >= 10000 ? (value / 1000).toFixed(1) + 'k' : fmt(Math.round(value));
    const colors = {
        epr: '#15796d',
        swap: '#a47740',
        measure: '#8570a9',
        mz: '#8570a9',
        feedback: '#b87659',
        gate: '#6886b4',
        hold: '#efd8a8'
    };
    const kindName = ['数据位', 'Buffer', '通信位'];
    let S, cycle = 0,
        selected = null,
        playing = false,
        previousFrame = 0,
        playFraction = 0,
        framePending = false;
    let viewLo = 0,
        viewHi = 1,
        mapPage = 0,
        rows = [],
        hitBoxes = [],
        nodeIds = [],
        nodeSlots = [],
        bySlot = [],
        resident = [],
        movesByQ = [],
        byLink = [],
        commOfEvent, sortedEvents = [],
        maxEnd = [],
        points = [],
        eprEnds = [],
        eprs = [],
        feedbackEvents = [];
    let lastSnapshot = null;

    function lower(a, x, key = v => v) {
        let l = 0,
            r = a.length;
        while (l < r) {
            let m = (l + r) >> 1;
            if (key(a[m]) < x) l = m + 1;
            else r = m;
        }
        return l;
    }

    function upper(a, x, key = v => v) {
        let l = 0,
            r = a.length;
        while (l < r) {
            let m = (l + r) >> 1;
            if (key(a[m]) <= x) l = m + 1;
            else r = m;
        }
        return l;
    }

    function localTime() {
        if (!S.period) return {
            t: 0,
            round: 0,
            offset: 0
        };
        let round = Math.min(S.iterations - 1, Math.floor(cycle / S.period));
        return {
            t: cycle - round * S.period,
            round,
            offset: round * S.period
        };
    }

    function qubitAt(q, t) {
        let list = movesByQ[q],
            i = upper(list, t, m => m.end) - 1;
        return i < 0 ? S.initial_slots[q] : list[i].to;
    }

    function activeFor(slot, t) {
        const list = bySlot[slot];
        let i = upper(list, t, e => e.start) - 1;
        return i >= 0 && list[i].end > t ? list[i] : null;
    }

    function isResident(slot, t) {
        if (t === S.period) return S.final_live.includes(slot);
        let list = resident[slot],
            i = upper(list, t, x => x[1]) - 1;
        return i >= 0 && list[i][2] > t;
    }

    function snapshot(t) {
        let owners = new Map(),
            mapping = [],
            transit = new Map(),
            active = new Map(),
            occupied = new Set();
        for (let q = 0; q < S.initial_slots.length; q++) {
            let s = qubitAt(q, t);
            mapping.push(s);
            owners.set(s, q);
            let list = movesByQ[q],
                i = upper(list, t, m => m.end);
            if (i < list.length && list[i].start <= t) transit.set(q, list[i]);
        }
        for (let s = 0; s < S.slot_nodes.length; s++) {
            const e = activeFor(s, t);
            if (e) active.set(e.id, e);
            if (e || isResident(s, t)) occupied.add(s);
        }
        return {
            owners,
            mapping,
            transit,
            active: [...active.values()],
            occupied
        };
    }

    function color(e) {
        return e.op === 'epr' && e.protocol === 'teleport' ? '#bf8638' : colors[e.op] || (e.op
            .startsWith('if_') ? colors.feedback : colors.gate);
    }

    function matches(e) {
        if ($('criticalOnly').checked && !e.critical) return false;
        let node = $('nodeFilter').value;
        if (node !== '' && !e.slots.some(s => S.slot_nodes[s] === Number(node))) return false;
        let q = $('filter').value.trim().toLowerCase();
        if (!q) return true;
        let m = q.match(/^q(\d+)$/);
        if (m) {
            let id = Number(m[1]);
            if (id >= movesByQ.length) return false;
            let comm = S.communications[commOfEvent[e.id]];
            return e.slots.includes(qubitAt(id, e.start)) || e.cat_wire === id || !!(comm && comm
                .logical.includes(id));
        }
        m = q.match(/^s(\d+)$/);
        if (m) return e.slots.includes(Number(m[1]));
        m = q.match(/^n(\d+)$/);
        if (m) return e.slots.some(s => S.slot_nodes[s] === Number(m[1]));
        return (e.op + ' #' + e.id).toLowerCase().includes(q);
    }

    function load(d) {
        S = d;
        playing = false;
        cycle = 0;
        selected = S.events.length ? (S.events.find(e => e.op === 'epr') || S.events[0]).id : null;
        viewLo = 0;
        viewHi = Math.max(1, S.period);
        mapPage = 0;
        nodeIds = [...new Set(S.slot_nodes)].sort((a, b) => a - b);
        nodeSlots = Array.from({
            length: Math.max(0, ...nodeIds) + 1
        }, () => []);
        bySlot = S.slot_nodes.map(() => []);
        resident = S.slot_nodes.map(() => []);
        movesByQ = S.initial_slots.map(() => []);
        byLink = S.links.map(() => []);
        S.slot_nodes.forEach((n, s) => nodeSlots[n].push(s));
        S.events.forEach(e => e.slots.forEach(s => bySlot[s].push(e)));
        bySlot.forEach(a => a.sort((a, b) => a.start - b.start || a.id - b.id));
        S.occupancy.forEach(x => resident[x[0]].push(x));
        resident.forEach(a => a.sort((a, b) => a[1] - b[1]));
        S.moves.forEach(m => movesByQ[m.qubit].push(m));
        movesByQ.forEach(a => a.sort((a, b) => a.end - b.end));
        const edgeIndex = new Map(S.links.map((e, i) => [e.from + ':' + e.to, i]));
        S.events.filter(e => e.op === 'epr').forEach(e => {
            const nodes = e.slots.map(s => S.slot_nodes[s]).sort((a, b) => a - b);
            const index = edgeIndex.get(nodes[0] + ':' + nodes[1]);
            if (index !== undefined) byLink[index].push(e);
        });
        byLink.forEach(a => a.sort((a, b) => a.start - b.start || a.id - b.id));
        commOfEvent = new Int32Array(S.events.length);
        commOfEvent.fill(-1);
        S.communications.map((c, i) => ({
                c,
                i
            })).sort((a, b) => (b.c.last_event - b.c.first_event) - (a.c.last_event - a.c.first_event))
            .forEach(({
                c,
                i
            }) => {
                for (let id = c.first_event; id <= c.last_event && id < S.events.length; id++)
                    commOfEvent[id] = i;
            });
        sortedEvents = [...S.events].sort((a, b) => a.start - b.start || a.id - b.id);
        let maximum = 0;
        maxEnd = sortedEvents.map(e => maximum = Math.max(maximum, e.end));
        points = [...new Set([0, S.period, ...S.events.flatMap(e => [e.start, e.end, e.ready])])].sort((
            a, b) => a - b);
        eprs = S.events.filter(e => e.op === 'epr');
        feedbackEvents = S.events.filter(e => e.feedback_wait > 0);
        eprEnds = eprs.map(e => e.end).sort((a, b) => a - b);
        $('nodeFilter').innerHTML = '<option value="">全部节点</option>' + nodeIds.map(n =>
            '<option value="' + n + '">QPU ' + n + '</option>').join('');
        $('filter').value = '';
        $('mapQuery').value = '';
        $('showData').checked = false;
        $('criticalOnly').checked = false;
        $('scrub').max = S.total_cycles;
        $('cycleInput').max = S.total_cycles;
        $('lastCycle').textContent = fmt(S.total_cycles) + ' cycles';
        $('loadStatus').textContent = fmt(S.events.length) + ' 个物理操作 · 无需网络';
        $('metadata').innerHTML = '<b>' + esc(S.recipe) + ' / ' + esc(S.router) + '</b> · L' + S.level +
            '<br>' + S.initial_slots.length + ' logical qubits · ' + nodeIds.length + ' QPUs · ' + S
            .slot_nodes.length + ' slots<br>EPR ' + (S.settings.epr_cycles ? fmt(S.settings
                .epr_cycles) : '按编译时链路时长') + ' cycles · 每链路 ' + (S.settings.link_channels || '不限') +
            ' 通道 · 节点发射器 ' + (S.settings.node_emitters || '不限');
        $('periodNote').textContent = '每轮 ' + fmt(S.period) + ' cycles · 编译估计 ' + fmt(S
        .compiled_period);
        $('eprNote').textContent = 'Cat ' + fmt(S.cat_epr) + ' / Teleport ' + fmt(S.tp_epr) +
            '，总计不因回放改变';
        $('criticalValue').innerHTML = fmt(S.critical_epr_cycles) + ' <small>cycles</small>';
        $('criticalNote').textContent = '占每轮完工时间 ' + (S.period ? 100 * S.critical_epr_cycles / S
            .period : 0).toFixed(1) + '%';
        buildRows();
        renderResources();
        requestRender();
        document.documentElement.dataset.ready = 'true';
    }

    function seek(t, follow = true) {
        if (!S) return;
        cycle = Math.max(0, Math.min(S.total_cycles, Math.round(Number(t) || 0)));
        if (follow) {
            let {
                t: local
            } = localTime();
            if (local < viewLo || local > viewHi) {
                let span = viewHi - viewLo;
                viewLo = Math.max(0, Math.min(local - span * .35, Math.max(0, S.period - span)));
                viewHi = viewLo + span;
            }
        }
        requestRender();
    }

    function stop() {
        playing = false;
        $('play').textContent = '▶ 播放';
        $('play').setAttribute('aria-label', '播放');
    }

    function togglePlay() {
        if (!S || !S.total_cycles) return;
        if (playing) {
            stop();
            return;
        }
        if (cycle >= S.total_cycles) seek(0);
        playing = true;
        previousFrame = 0;
        playFraction = cycle;
        $('play').textContent = 'Ⅱ 暂停';
        $('play').setAttribute('aria-label', '暂停');
        requestAnimationFrame(animate);
    }

    function animate(time) {
        if (!playing) return;
        if (previousFrame) playFraction += Math.min(250, time - previousFrame) * Number($('speed')
            .value) / 1000;
        previousFrame = time;
        seek(playFraction);
        if (cycle >= S.total_cycles) {
            stop();
            return;
        }
        requestAnimationFrame(animate);
    }

    function stepEvent(direction) {
        let {
            t,
            round
        } = localTime(), i = direction > 0 ? upper(points, t) : lower(points, t) - 1;
        if (i >= points.length && round + 1 < S.iterations) {
            seek((round + 1) * S.period + (points[1] || 0));
            return;
        }
        if (i < 0 && round > 0) {
            seek((round - 1) * S.period + (points[points.length - 2] || 0));
            return;
        }
        seek(round * S.period + points[Math.max(0, Math.min(points.length - 1, i))]);
    }

    function zoom(factor) {
        const {
            t
        } = localTime(), old = viewHi - viewLo, span = Math.min(Math.max(1, S.period), Math.max(4, old *
            factor)), ratio = old ? (t - viewLo) / old : .5;
        viewLo = Math.max(0, Math.min(t - span * Math.max(0, Math.min(1, ratio)), Math.max(0, S.period -
            span)));
        viewHi = viewLo + span;
        requestRender();
    }

    function focusEvent(id, at) {
        if (!S.events[id]) return;
        stop();
        selected = id;
        const e = S.events[id];
        if (e.slots.every(s => S.slot_kinds[s] === 0)) {
            $('showData').checked = true;
            buildRows();
        }
        eventTab();
        const off = localTime().offset;
        seek(off + (at === undefined ? e.start : at));
        let row = rows.findIndex(r => r.kind === 'slot' && e.slots.includes(r.id));
        if (row >= 0) $('timelineScroll').scrollTop = Math.max(0, row * 26 - 80);
        requestRender();
    }

    function eventTab() {
        $('eventTab').classList.add('active');
        $('mapTab').classList.remove('active');
        $('eventDetails').classList.remove('hidden');
        $('mapping').classList.add('hidden');
    }

    function buildRows() {
        if (!S) return;
        let node = $('nodeFilter').value;
        rows = [];
        S.links.forEach((e, i) => {
            if (node === '' || e.from === Number(node) || e.to === Number(node)) rows.push({
                kind: 'link',
                id: i,
                label: 'N' + e.from + ' ↔ N' + e.to
            });
        });
        S.slot_nodes.forEach((n, s) => {
            if ((node === '' || n === Number(node)) && ($('showData').checked || S.slot_kinds[
                    s] !== 0)) rows.push({
                kind: 'slot',
                id: s,
                label: 'N' + n + ' · ' + ['d', 'b', 'c'][S.slot_kinds[s]] + ' / s' + s
            });
        });
        $('timelineSpace').style.height = (rows.length * 26 + 36) + 'px';
        requestRender();
    }

    function requestRender() {
        if (!framePending) {
            framePending = true;
            requestAnimationFrame(() => {
                framePending = false;
                render();
            });
        }
    }

)DQC";
} // namespace dqc::detail::viewer
