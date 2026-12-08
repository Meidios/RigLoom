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


def check_ott_layout(panel, columns=6):
    monitor = panel.locator(".moduleMonitor")
    assert monitor.locator(".graphKey").all_text_contents() == ["Low", "Mid", "High"]
    knobs = panel.locator(".modKnobs .modDial")
    assert knobs.locator(".modCaption").all_text_contents() == ["Depth", "Time", "Input", "Output", "Upward", "Downward"]
    assert knobs.evaluate_all("""(dials,columns)=>{
      const rects=dials.map(d=>d.getBoundingClientRect());
      return rects.every((r,i)=>i%columns?r.top===rects[i-1].top&&r.left>=rects[i-1].right:
        !i||r.top>=rects[i-1].bottom);
    }""", columns)
    assert panel.locator(".ottBandHeadings").locator("span").all_text_contents() == ["Band", "Threshold"]
    rows = panel.locator(".ottBandRow")
    assert rows.locator(":scope > span").all_text_contents() == ["High", "Mid", "Low"]
    for i, band in enumerate(("High", "Mid", "Low")):
        row = rows.nth(i)
        assert row.locator(f'input[data-param="ott{band}Gain"]').is_visible()
        assert row.locator(f'input[data-param="ott{band}Threshold"]').is_visible()
        assert row.locator(".nodeFader").evaluate("""fader=>{
          const track=fader.querySelector('.controlFace').getBoundingClientRect();
          const value=fader.querySelector('.modValue').getBoundingClientRect();
          const threshold=fader.nextElementSibling.getBoundingClientRect();
          return track.width>value.width&&track.right<value.left&&value.right<threshold.left;
        }""")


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
        p.mods.forEach((m,i)=>p.positions[m.id]={x:64+(i%3)*409,y:77+Math.floor(i/3)*460});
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
    assert node("ott").locator(".graphReading").all_text_contents() == ["+0.0 dB"] * 3
    (work / "band-monitor").touch()
    wait_until(lambda: float(node("gBus").locator(".classicMeterFill").get_attribute("width")) > 10)
    wait_until(lambda: float(node("ott").locator(".classicMeterFill").first.get_attribute("width")) > 1)
    wait_until(lambda: node("eqp1a").locator(".moduleTrace").get_attribute("d").count("L") > 90)

    page.evaluate("async id=>{await addSurfacePreset(sharinganPreset,undefined,[id]);}", ids["ott"])
    mirror = page.locator('.sharingan .modPanel[data-kind="ott"]')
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

        check_ott_layout(node("ott"))
        page.evaluate("activateView('panel')")
        check_ott_layout(mirror)
        body = mirror.locator("..")
        width, height, content_width, content_height = body.evaluate(
            "e=>[e.clientWidth,e.clientHeight,e.scrollWidth,e.scrollHeight]")
        assert content_width <= width and content_height <= height, (width, height, content_width, content_height)
        body.evaluate("e=>e.style.width='260px'")
        check_ott_layout(mirror, 3)
        body.evaluate("e=>e.style.removeProperty('width')")
        page.evaluate("activateView('map')")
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
        if captures := os.environ.get("RIGLOOM_CLASSIC_CAPTURES"):
            page.evaluate("id=>selectNodes([id],id)", ids["ott"])
            node("ott").screenshot(path=str(Path(captures) / f"ott-{theme}.png"))
            page.evaluate("()=>{camera.scale=.73;mapRenderer.viewport.fit({x:-116,y:10},true);mapRenderer.redraw()}")
            page.screenshot(path=str(Path(captures) / f"{theme}.png"))
    assert dimensions[0] == dimensions[1], dimensions
    (work / "band-monitor").unlink()

    value = node("eqp1a").locator('input[data-param="eqpLowBoost"]')
    value.fill("7.123")
    value.press("Enter")
    wait_until(lambda: page.evaluate("id=>modById(id).eqpLowBoost===7.123", ids["eqp1a"]))
    for view, panel, key, exact, displayed in (
        ("map", node("ott"), "ottMidGain", 3.4567, "3.5"),
        ("panel", mirror, "ottHighThreshold", -31.2345, "-31.2"),
    ):
        page.evaluate("view=>activateView(view)", view)
        value = panel.locator(f'input[data-param="{key}"]')
        value.fill(str(exact))
        value.press("Enter")
        value.blur()
        wait_until(lambda: page.evaluate("([id,k,v])=>modById(id)?.[k]===v", [ids["ott"], key, exact]))
        assert value.input_value() == displayed
    page.evaluate("activateView('map')")
    page.evaluate("()=>$('save').click()")
    portable = work / "portable.vspst"
    wait_until(lambda: portable.exists() and page.evaluate("!state.dirty&&!$('save').disabled"))
    with zipfile.ZipFile(portable) as archive:
        chain = ET.fromstring(archive.read("chain.xml"))
        assert chain.get("version") == "50"
        patch = json.loads(chain.find("Patch").text)
        ott = next(mod for mod in patch["mods"] if mod["kind"] == "ott")
        assert ott["ottMidGain"] == 3.4567 and ott["ottHighThreshold"] == -31.2345
        label = json.loads(archive.read("preset.json"))["name"] if "preset.json" in archive.namelist() else portable.stem
    shutil.copy2(portable, work / "presets" / portable.name)
    start_preset_draft(page, work)
    (work / "preset-action.txt").write_text(label, encoding="utf-8")
    page.evaluate("()=>$('open').click()")
    wait_until(lambda: page.evaluate("state.patch.mods?.length") == len(EFFECTS))
    assert page.evaluate("state.patch.mods") == patch["mods"]
    assert page.evaluate("state.patch.links") == patch["links"]
    assert page.evaluate("state.patch.mirrors") == patch["mirrors"]
    check_ott_layout(node("ott"))
    check_port_geometry(page)
    page.evaluate("commit(p=>{p.links=[];p.midiLinks=[];p.modRoutes=[];p.mirrors=[]})")
    assert page.evaluate(Path(__file__).with_name("BuiltinParameterPanels.js").read_text(encoding="utf-8")) == 66
    assert hashlib.sha256(index.read_bytes()).digest() == initial_index
    assert not index.with_name("library-scan.lock").exists()
    assert not errors, errors
    print("PASS: six classic effects, live meters and EQ, dual themes, OTT layout and Sharingan, sidechain, precise v50 recall and 66 parameter panels.", flush=True)


if __name__ == "__main__":
    harness.check_edit_history = check_classic_effects
    harness.main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), False, True, history_only=True)
