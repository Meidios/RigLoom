"""Check the classic effects inside the background Windows editor fixture."""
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


EFFECTS = {
    "ott": ("OTT", 350),
    "fet76": ("FET 76", 320),
    "opto2a": ("Opto 2A", 320),
    "gBus": ("G Bus Compressor", 350),
    "el8": ("EL8 Dynamics", 350),
    "eqp1a": ("Passive EQP-1A", 374),
}


def check_classic_effects(page, work):
    index = work / "local" / "Snapshot Tool" / "library-index-v1.json"
    initial_index = hashlib.sha256(index.read_bytes()).digest()
    wait_until(lambda: (work / "workspace-ready").exists())
    page.set_default_timeout(8000)
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    cdp = page.context.new_cdp_session(page)
    cdp.send("Emulation.setDeviceMetricsOverride", dict(width=1740, height=960, deviceScaleFactor=1, mobile=False))
    for kind, (name, _) in EFFECTS.items():
        page.evaluate("name=>{$('library').classList.add('open');$('search').value=name;$('search').oninput();}", name)
        tile = page.get_by_role("button", name="Add " + name, exact=True)
        wait_until(lambda: tile.locator("svg use").evaluate("use=>use.getBBox().width>50"))
        tile.evaluate("button=>button.click()")
        wait_until(lambda: page.evaluate("kind=>state.patch.mods?.some(m=>m.kind===kind)", kind))

    ids = page.evaluate("""async()=>{
      $('library').classList.remove('open');
      const ids=Object.fromEntries(state.patch.mods.map(m=>[m.kind,m.id]));
      await commit(p=>{
        p.mods.forEach((m,i)=>p.positions[m.id]={x:64+(i%3)*409,y:77+Math.floor(i/3)*410});
        p.positions.IN={x:-98,y:24};p.positions.OUT={x:1305,y:540};
        p.links=['IN',...Object.values(ids)].map((from,i)=>({from,to:[...Object.values(ids),'OUT'][i]}));
        p.mods.find(m=>m.kind==='eqp1a').eqpLowBoost=8.25;
        p.mods.find(m=>m.kind==='eqp1a').eqpLowAtten=6.25;
        p.mods.find(m=>m.kind==='el8').el8Input=6;
        p.mods.find(m=>m.kind==='gBus').busThreshold=-27;
      });
      camera.scale=.76;mapRenderer.viewport.fit({x:-116,y:10},true);mapRenderer.redraw();
      return ids;
    }""")

    def node(kind):
        return page.locator(f'.patchNode[data-mod-kind="{kind}"]')

    def choose(kind, key, value):
        node(kind).locator(f'select[data-param="{key}"]').select_option(str(value))
        wait_until(lambda: page.evaluate(
            "([id,k,v])=>modById(id)?.[k]===v", [ids[kind], key, value]))

    page.locator('.port.output[data-id=IN][data-port=audio]').evaluate("port=>port.click()")
    node("gBus").locator('.port.input[data-port=audio]').evaluate("port=>port.click()")
    menu = page.get_by_role("menu", name="G Bus Compressor Audio Input", exact=True)
    menu.get_by_role("menuitem", name="Sidechain", exact=True).evaluate("button=>button.click()")
    wait_until(lambda: page.evaluate(
        "id=>state.patch.links.some(e=>e.to===id&&e.toPort===1&&e.from==='IN')", ids["gBus"]))
    (work / "band-monitor").touch()
    wait_until(lambda: float(node("gBus").locator(".classicMeterFill").get_attribute("width")) > 10)
    wait_until(lambda: float(node("ott").locator(".classicMeterFill").first.get_attribute("width")) > 1)
    wait_until(lambda: node("eqp1a").locator(".moduleTrace").get_attribute("d").count("L") > 90)

    dimensions = []
    for theme in ("dark", "graphite"):
        preview_palette(page, theme)
        for scale in (.65, 1):
            page.evaluate("scale=>{camera.scale=scale;mapRenderer.viewport.fit({x:-116,y:10},true);mapRenderer.redraw()}", scale)
            check_port_geometry(page)
        for kind, (_, width) in EFFECTS.items():
            assert node(kind).evaluate("node=>node.offsetWidth") == width
            assert node(kind).locator(".moduleMonitor").count() == 1
            assert node(kind).locator(".port.input").evaluate_all(
                "ports=>new Set(ports.map(p=>p.dataset.signal)).size===ports.length")

        band = node("ott").get_by_role("combobox", name="Band", exact=True)
        for name in ("Low", "Mid", "High"):
            band.select_option(name)
            assert node("ott").locator(f'input[data-param="ott{name}Gain"]').is_visible()
            assert node("ott").locator(f'input[data-param="ott{name}Threshold"]').is_visible()
        band.select_option("Low")
        for kind, key, value in (
            ("fet76", "fetRatio", 4), ("opto2a", "optoMode", 1),
            ("gBus", "busRelease", 0), ("gBus", "busRelease", 4),
            ("el8", "el8Ratio", 7), ("el8", "el8Dist", 2), ("eqp1a", "eqpHigh", 5),
        ):
            choose(kind, key, value)
        for key, icon in (("el8DetectorHp", "filter-hp"), ("el8DetectorBand", "filter-bp"), ("el8AudioHp", "filter-hp")):
            button = node("el8").locator(f'button[data-param="{key}"]')
            assert button.evaluate("b=>!b.textContent&&b.offsetWidth===28&&b.offsetHeight===28&&!!b.title")
            assert icon + ".svg" in button.locator("i").get_attribute("style")
            button.evaluate("b=>{b.focus();b.click();}")
            wait_until(lambda: button.get_attribute("aria-pressed") == "true")
            button.evaluate("b=>b.click()")
            wait_until(lambda: button.get_attribute("aria-pressed") == "false")
        choose("fet76", "classicMeter", 2)
        wait_until(lambda: node("fet76").locator(".moduleMonitor .graphKey").text_content() == "Output")
        choose("fet76", "classicMeter", 0)
        dimensions.append([node(kind).evaluate("n=>[n.offsetWidth,n.offsetHeight]") for kind in EFFECTS])
        page.evaluate("()=>{camera.scale=.73;mapRenderer.viewport.fit({x:-116,y:10},true);mapRenderer.redraw()}")
        if captures := os.environ.get("RIGLOOM_CLASSIC_CAPTURES"):
            page.screenshot(path=str(Path(captures) / f"{theme}.png"))
    assert dimensions[0] == dimensions[1], dimensions
    (work / "band-monitor").unlink()

    value = node("eqp1a").locator('input[data-param="eqpLowBoost"]')
    value.fill("7.123")
    value.press("Enter")
    wait_until(lambda: page.evaluate("id=>modById(id).eqpLowBoost===7.123", ids["eqp1a"]))
    page.evaluate("()=>$('save').click()")
    portable = work / "portable.vspst"
    wait_until(lambda: portable.exists() and page.evaluate("!state.dirty&&!$('save').disabled"))
    with zipfile.ZipFile(portable) as archive:
        chain = ET.fromstring(archive.read("chain.xml"))
        assert chain.get("version") == "50"
        patch = json.loads(chain.find("Patch").text)
        label = json.loads(archive.read("preset.json"))["name"] if "preset.json" in archive.namelist() else portable.stem
    shutil.copy2(portable, work / "presets" / portable.name)
    start_preset_draft(page, work)
    (work / "preset-action.txt").write_text(label, encoding="utf-8")
    page.evaluate("()=>$('open').click()")
    wait_until(lambda: page.evaluate("state.patch.mods?.length") == len(EFFECTS))
    assert page.evaluate("state.patch.mods") == patch["mods"]
    assert page.evaluate("state.patch.links") == patch["links"]
    check_port_geometry(page)
    page.evaluate("commit(p=>{p.links=[];p.midiLinks=[];p.modRoutes=[]})")
    assert page.evaluate(Path(__file__).with_name("BuiltinParameterPanels.js").read_text(encoding="utf-8")) == 64
    assert hashlib.sha256(index.read_bytes()).digest() == initial_index
    assert not index.with_name("library-scan.lock").exists()
    assert not errors, errors
    print("PASS: six classic effects, live meters and EQ, compact dual themes, sidechain connection, v50 recall and 64 parameter panels.", flush=True)


if __name__ == "__main__":
    harness.check_edit_history = check_classic_effects
    harness.main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), False, True, history_only=True)
