"""Exercise Limiter controls and routing on the isolated Windows editor."""
import hashlib
import json
import os
import shutil
import sys
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

import EditModeWindows as harness
from EditModeWindows import preview_palette, start_preset_draft, wait_until
from GroupedPortsWindows import check_port_geometry


def check_limiter(page, work):
    index = work / "local" / "Snapshot Tool" / "library-index-v1.json"
    original_index = hashlib.sha256(index.read_bytes()).digest()
    wait_until(lambda: (work / "workspace-ready").exists())
    page.set_default_timeout(8000)
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    cdp = page.context.new_cdp_session(page)
    cdp.send("Emulation.setDeviceMetricsOverride", dict(width=1260, height=700, deviceScaleFactor=1, mobile=False))
    page.evaluate("()=>{$('search').value='Limiter';$('search').oninput();}")
    tile = page.get_by_role("button", name="Add Limiter", exact=True)
    wait_until(lambda: tile.locator("svg use").evaluate("use=>use.getBBox().width>55"))
    tile.evaluate("b=>b.click()")
    node = page.locator('.patchNode[data-mod-kind=limiter]')
    wait_until(lambda: node.count() == 1)
    node_id = node.get_attribute("data-node")
    page.evaluate("commit(p=>{p.links=[]})")
    program_input = page.locator('.port.output[data-id=IN][data-port=audio]')
    program_input.evaluate("b=>b.click()")
    node.locator(".port.input[data-port=audio]").evaluate("b=>b.click()")
    wait_until(lambda: page.evaluate("id=>state.patch.links.some(e=>e.from==='IN'&&e.to===id)", node_id))
    node.locator(".port.output[data-port=audio]").evaluate("b=>b.click()")
    page.locator('.port.input[data-id=OUT][data-port=audio]').evaluate("b=>b.click()")
    wait_until(lambda: page.evaluate("state.patch.links.length") == 2)
    page.evaluate("""id=>commit(p=>{
        p.positions.IN={x:32,y:120};p.positions[id]={x:186,y:94};p.positions.OUT={x:536,y:120};
        const limiter=p.mods.find(m=>m.id===id);
        limiter.limitGain=12;limiter.limitCeiling=-6.345;
    })""", node_id)
    (work / "band-monitor").touch()
    wait_until(lambda: float(node.locator(".classicMeterFill").get_attribute("width")) > 4)
    graph_readings = node.locator(".moduleMonitor .graphReading")
    wait_until(lambda: graph_readings.nth(1).text_content().endswith("dBFS"))

    def choose_lookahead(value):
        node.locator('[data-param=limitLookahead]').select_option(str(value))
        wait_until(lambda: page.evaluate("([id,v])=>modById(id).limitLookahead===v", [node_id, value]))

    sizes, pressed_styles = [], []
    for theme in ("dark", "graphite"):
        preview_palette(page, theme)
        for scale in (.75, 1):
            page.evaluate("s=>{camera.scale=s;mapRenderer.viewport.fit({x:0,y:0},true);mapRenderer.redraw()}", scale)
            check_port_geometry(page)
        assert node.evaluate("n=>n.offsetWidth") == 280
        assert node.locator(".port.input").evaluate_all(
            "ports=>ports.map(p=>p.dataset.port).sort()") == ["audio", "mapping", "target"]
        assert node.locator(".port.output").evaluate_all("ports=>ports.map(p=>p.dataset.port)") == ["audio"]
        assert node.locator('[data-param=limitLookahead] option').all_text_contents() == ["1.5 ms", "3 ms", "6 ms"]
        for choice in (0, 2, 1):
            choose_lookahead(choice)
        button = node.get_by_role("button", name="Auto Release")
        assert button.evaluate("b=>!b.textContent&&b.offsetWidth===28&&b.offsetHeight===28&&!!b.title")
        assert "timer.svg" in button.locator("i").get_attribute("style")
        button.evaluate("b=>{b.focus();b.click()}")
        wait_until(lambda: button.get_attribute("aria-pressed") == "true")
        pressed_styles.append(button.evaluate("b=>getComputedStyle(b).backgroundColor"))
        assert not node.locator('input[data-param=limitRelease]').is_visible()
        button.evaluate("b=>b.click()")
        wait_until(lambda: button.get_attribute("aria-pressed") == "false")
        assert node.locator('input[data-param=limitRelease]').is_visible()
        sizes.append(node.evaluate("n=>[n.offsetWidth,n.offsetHeight]"))
        if captures := os.environ.get("RIGLOOM_LIMITER_CAPTURES"):
            page.screenshot(path=str(Path(captures) / f"{theme}.png"))
    assert sizes[0] == sizes[1] and pressed_styles[0] != pressed_styles[1]

    value = node.locator('input[data-param=limitCeiling]')
    value.fill("-5.724")
    value.press("Enter")
    wait_until(lambda: page.evaluate("id=>modById(id).limitCeiling===-5.724", node_id))
    choose_lookahead(2)
    node.get_by_role("button", name="Auto Release").evaluate("b=>b.click()")
    wait_until(lambda: page.evaluate("id=>modById(id).limitAuto", node_id))
    (work / "band-monitor").unlink()
    page.evaluate("()=>$('save').click()")
    portable = work / "portable.vspst"
    wait_until(lambda: portable.exists() and page.evaluate("!state.dirty&&!$('save').disabled"))
    with zipfile.ZipFile(portable) as archive:
        chain = ET.fromstring(archive.read("chain.xml"))
        assert chain.get("version") == "51"
        patch = json.loads(chain.find("Patch").text)
        label = json.loads(archive.read("preset.json"))["name"] if "preset.json" in archive.namelist() else portable.stem
    shutil.copy2(portable, work / "presets" / portable.name)
    start_preset_draft(page, work)
    (work / "preset-action.txt").write_text(label, encoding="utf-8")
    page.evaluate("()=>$('open').click()")
    wait_until(lambda: page.evaluate("id=>!!modById(id)", node_id))
    assert page.evaluate("state.patch.mods") == patch["mods"]
    assert page.evaluate("state.patch.links") == patch["links"]
    check_port_geometry(page)
    page.evaluate("commit(p=>{p.links=[];p.midiLinks=[];p.modRoutes=[]})")
    assert page.evaluate(Path(__file__).with_name("BuiltinParameterPanels.js").read_text(encoding="utf-8")) == 64
    assert hashlib.sha256(index.read_bytes()).digest() == original_index
    assert not index.with_name("library-scan.lock").exists()
    assert not errors, errors
    print("PASS: Limiter meters, Auto Release, compact geometry, wiring, both themes, v51 recall and 64 parameter panels.", flush=True)


if __name__ == "__main__":
    harness.check_edit_history = check_limiter
    harness.main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), False, True, history_only=True)
