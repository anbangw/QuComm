#pragma once
#include <string_view>

namespace dqc::detail::viewer {
inline constexpr std::string_view controls = R"DQC(    function hotspotLink(index) {
        let list = byLink[index];
        if (!list.length) return;
        let e = [...list].sort((a, b) => (b.start - b.ready) - (a.start - a.ready))[0];
        viewLo = Math.max(0, e.ready - 20);
        viewHi = Math.min(S.period, Math.max(e.end + 40, viewLo + 100));
        focusEvent(e.id, e.ready);
    }

    function hotspotSlot(slot) {
        stop();
        $('filter').value = 's' + slot;
        $('nodeFilter').value = String(S.slot_nodes[slot]);
        $('showData').checked = true;
        buildRows();
        const span = [...resident[slot]].sort((a, b) => (b[2] - b[1]) - (a[2] - a[1]))[0];
        if (span) {
            viewLo = Math.max(0, span[1] - 10);
            viewHi = Math.max(viewLo + 1, Math.min(S.period, span[2] + 30));
            seek(localTime().offset + span[1]);
        }
        const row = rows.findIndex(r => r.kind === 'slot' && r.id === slot);
        $('timelineScroll').scrollTop = Math.max(0, row * 26 - 70);
        requestRender();
    }
    $('reset').onclick = () => {
        stop();
        seek(0);
    };
    $('end').onclick = () => {
        stop();
        seek(S.total_cycles);
    };
    $('play').onclick = togglePlay;
    $('minus').onclick = () => {
        stop();
        seek(cycle - 1);
    };
    $('plus').onclick = () => {
        stop();
        seek(cycle + 1);
    };
    $('prevEvent').onclick = () => {
        stop();
        stepEvent(-1);
    };
    $('nextEvent').onclick = () => {
        stop();
        stepEvent(1);
    };
    $('cycleInput').onchange = () => {
        stop();
        seek($('cycleInput').value);
    };
    $('scrub').oninput = () => {
        stop();
        seek($('scrub').value);
    };
    $('zoomIn').onclick = () => zoom(.5);
    $('zoomOut').onclick = () => zoom(2);
    $('fit').onclick = () => {
        viewLo = 0;
        viewHi = Math.max(1, S.period);
        requestRender();
    };
    $('showData').onchange = buildRows;
    $('nodeFilter').onchange = () => {
        buildRows();
        $('timelineScroll').scrollTop = 0;
    };
    $('filter').oninput = requestRender;
    $('criticalOnly').onchange = requestRender;
    $('eventScope').onchange = requestRender;
    $('timelineScroll').onscroll = requestRender;
    $('eventTab').onclick = () => {
        eventTab();
        requestRender();
    };
    $('mapTab').onclick = () => {
        $('mapTab').classList.add('active');
        $('eventTab').classList.remove('active');
        $('mapping').classList.remove('hidden');
        $('eventDetails').classList.add('hidden');
        requestRender();
    };
    $('mapQuery').oninput = () => {
        mapPage = 0;
        requestRender();
    };
    $('mapPrev').onclick = () => {
        mapPage = Math.max(0, mapPage - 1);
        requestRender();
    };
    $('mapNext').onclick = () => {
        mapPage++;
        requestRender();
    };
    document.addEventListener('click', event => {
        let target = event.target.closest(
            '[data-event],[data-node],[data-link],[data-slot],[data-qubit],[data-hot-link],[data-hot-slot]'
            );
        if (!target || !S) return;
        if (target.dataset.event !== undefined) focusEvent(Number(target.dataset.event));
        else if (target.dataset.node !== undefined) {
            $('nodeFilter').value = $('nodeFilter').value === target.dataset.node ? '' : target
                .dataset.node;
            buildRows();
        } else if (target.dataset.link !== undefined) {
            let list = byLink[Number(target.dataset.link)],
                t = localTime().t,
                e = list.find(e => e.start <= t && t < e.end) || list.find(e => e.end > t) ||
                list[list.length - 1];
            if (e) focusEvent(e.id);
        } else if (target.dataset.slot !== undefined) hotspotSlot(Number(target.dataset.slot));
        else if (target.dataset.qubit !== undefined) {
            $('filter').value = 'q' + target.dataset.qubit;
            $('showData').checked = true;
            buildRows();
        } else if (target.dataset.hotLink !== undefined) hotspotLink(Number(target.dataset
            .hotLink));
        else if (target.dataset.hotSlot !== undefined) hotspotSlot(Number(target.dataset
            .hotSlot));
    });
    $('timeline').addEventListener('click', event => {
        let rect = $('timeline').getBoundingClientRect(),
            x = event.clientX - rect.left,
            y = event.clientY - rect.top;
        let hit = hitBoxes.find(h => x >= h.a && x <= h.b && y >= h.y && y < h.y + h.height);
        if (hit) {
            focusEvent(hit.id);
            return;
        }
        if (x >= 128) {
            stop();
            seek(localTime().offset + viewLo + (x - 128) / (rect.width - 142) * (viewHi -
                viewLo), false);
        }
    });
    $('timelineScroll').addEventListener('wheel', event => {
        if (event.ctrlKey || event.metaKey) {
            event.preventDefault();
            zoom(event.deltaY > 0 ? 1.25 : .8);
        }
    }, {
        passive: false
    });
    document.addEventListener('keydown', event => {
        if (event.target.closest('input,select,textarea')) return;
        if (event.key === 'Enter' && event.target.matches(
                '[data-node],[data-link],[data-hot-link],[data-hot-slot]')) {
            event.target.dispatchEvent(new MouseEvent('click', {
                bubbles: true
            }));
            return;
        }
        if (event.code === 'Space') {
            event.preventDefault();
            togglePlay();
        } else if (event.key === 'ArrowRight' || event.key === 'ArrowLeft') {
            event.preventDefault();
            stop();
            let direction = event.key === 'ArrowRight' ? 1 : -1;
            if (event.shiftKey) stepEvent(direction);
            else seek(cycle + direction);
        }
    });
    $('importButton').onclick = () => $('fileInput').click();
    $('fileInput').onchange = async () => {
        const file = $('fileInput').files[0];
        if (!file) return;
        stop();
        $('loadStatus').textContent = '正在索引轨迹…';
        load(JSON.parse(await file.text()));
        $('fileInput').value = '';
    };
    $('downloadButton').onclick = () => {
        const url = URL.createObjectURL(new Blob([JSON.stringify(S)], {
                type: 'application/json'
            })),
            a = document.createElement('a');
        a.href = url;
        a.download = 'dqc-simulation.json';
        a.click();
        setTimeout(() => URL.revokeObjectURL(url), 1000);
    };
    window.addEventListener('resize', requestRender);
    load(JSON.parse($('simulation-data').textContent));
    // This diagnostic surface supports offline browser interaction tests.
    window.dqcViewer = {
        seek,
        get cycle() {
            return cycle;
        },
        get data() {
            return S;
        },
        get snapshot() {
            return lastSnapshot;
        },
        get selected() {
            return selected;
        },
        select: focusEvent,
        load
    };
})();
</script>
</body></html>)DQC";
} // namespace dqc::detail::viewer
