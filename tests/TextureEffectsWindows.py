"""Check the built-in effects in the isolated RigLoom editor."""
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
    "typhoonUnified": ("Typhoon", 350, 11),
    "ametista": ("Ametista", 350, 0),
    "spectralCompressor": ("Spectral Compressor", 384, 0),
}


def check_effect_nodes(page, work):
    index = work / "local" / "Snapshot Tool" / "library-index-v1.json"
    digest = hashlib.sha256(index.read_bytes()).digest()
    wait_until(lambda: (work / "workspace-ready").exists())
    failures = []
    page.on("pageerror", lambda error: failures.append(str(error)))
    cdp = page.context.new_cdp_session(page)
    cdp.send("Emulation.setDeviceMetricsOverride", dict(width=1740, height=960, deviceScaleFactor=1, mobile=False))
    page.set_default_timeout(8000)
    page.evaluate("()=>{$('library').classList.add('open');$('search').value='Granular';$('search').oninput();}")
    assert page.locator('.modTile').evaluate_all('tiles=>tiles.map(tile=>tile.dataset.kind)') == ['typhoonUnified']
    for kind, (name, _, _) in EFFECTS.items():
        page.evaluate("name=>{$('library').classList.add('open');$('search').value=name;$('search').oninput();}", name)
        tile = page.get_by_role("button", name="Add " + name, exact=True)
        wait_until(lambda: tile.locator("svg use").evaluate("use=>use.getBBox().width>60"))
        tile.evaluate("button=>button.click()")
        wait_until(lambda: page.evaluate("kind=>state.patch.mods?.some(m=>m.kind===kind)", kind))
    page.evaluate("""async()=>{
      $('library').classList.remove('open');
      await commit(p=>{
        p.mods.forEach((m,i)=>p.positions[m.id]={x:60+(i%3)*410,y:85+Math.floor(i/3)*390});
        const ids=Object.fromEntries(p.mods.map(m=>[m.kind,m.id]));
        p.positions.IN={x:-120,y:35};p.positions.OUT={x:1010,y:480};
        p.links=[{from:'IN',to:ids.typhoonUnified},{from:ids.typhoonUnified,to:ids.ametista},
          {from:ids.ametista,to:ids.spectralCompressor},{from:'IN',to:ids.spectralCompressor,toPort:1},
          {from:ids.spectralCompressor,to:'OUT'}];
        p.midiLinks=[{from:'IN',to:ids.ametista}];
      });
      camera.scale=.65;mapRenderer.viewport.fit({x:-145,y:10},true);
    }""")

    def node(kind):
        return page.locator(f'.patchNode[data-mod-kind="{kind}"]')

    def choose(kind, key, value):
        control = node(kind).locator(f'select[data-param="{key}"]')
        control.select_option(str(value))
        wait_until(lambda: page.evaluate(
            "([kind,key,value])=>state.patch.mods.find(m=>m.kind===kind)?.[key]===value",
            [kind, key, value]))

    dimensions = []
    previous_selection = []
    for theme in ("dark", "graphite"):
        preview_palette(page, theme)
        for scale in (.65, 1):
            page.evaluate("s=>{camera.scale=s;mapRenderer.viewport.fit({x:-145,y:10},true);mapRenderer.redraw()}", scale)
            check_port_geometry(page)
        for kind, (_, width, modes) in EFFECTS.items():
            panel = node(kind).locator(".modPanel")
            assert node(kind).evaluate("node=>node.offsetWidth") == width
            assert panel.locator(".moduleMonitor").count() == 1
            assert node(kind).locator(".port.input").evaluate_all(
                "ports=>new Set(ports.map(p=>p.dataset.signal)).size===ports.length")
            if modes:
                select = panel.locator('select[data-param="textureMode"]')
                assert select.locator("option").count() == modes
                assert select.locator("option").all_text_contents()[6:] == [
                    "Beat Repeat", "Spectral Clouds", "Shoegaze", "Chaotic Pendulum", "ADSR Envelope"
                ]
                for mode in range(modes):
                    choose(kind, "textureMode", mode)
                    assert panel.locator('input[data-param="textureMix"]').is_visible()
                    assert panel.locator('input[data-param="textureWetGain"]').is_visible()
                    assert panel.locator(".textureFaders input[type=number]:visible").count() >= 2
                    assert panel.locator(".textureFaders .controlFace:visible").first.evaluate("face=>face.offsetHeight") == 68
                choose(kind, "textureMode", 0)
            if kind != "spectralCompressor":
                icon = panel.get_by_role("button", name="Crystallize" if kind == "ametista" else "Freeze", exact=True)
                assert icon.evaluate("b=>!b.textContent&&b.offsetWidth===28&&b.offsetHeight===28")
                assert "snowflake.svg" in icon.locator("i").get_attribute("style")
                if icon.get_attribute("aria-pressed") == "true":
                    icon.evaluate("b=>b.click()")
                icon.evaluate("b=>{b.focus();b.click();}")
                wait_until(lambda: icon.get_attribute("aria-pressed") == "true")
                previous_selection.append(icon.evaluate("b=>getComputedStyle(b).backgroundColor"))
                icon.evaluate("b=>b.click()")
                wait_until(lambda: icon.get_attribute("aria-pressed") == "false")
        current = [node(kind).evaluate("n=>[n.offsetWidth,n.offsetHeight]") for kind in EFFECTS]
        dimensions.append(current)
        page.evaluate("()=>{camera.scale=.78;mapRenderer.viewport.fit({x:-145,y:10},true);mapRenderer.redraw()}")
        if captures := os.environ.get("RIGLOOM_EFFECTS_CAPTURES"):
            page.screenshot(path=str(Path(captures) / f"{theme}.png"))
    assert dimensions[0] == dimensions[1], dimensions
    assert set(previous_selection[:2]) != set(previous_selection[2:]), previous_selection

    choose("typhoonUnified", "textureMode", 9)
    trim = node("typhoonUnified").locator('input[data-param="textureWetGain"]')
    trim.fill('6.125')
    trim.press('Enter')
    trim.blur()
    wait_until(lambda: page.evaluate("state.patch.mods.find(m=>m.kind==='typhoonUnified').textureWetGain===6.125"))
    choose("ametista", "amInterval", 2)
    choose("spectralCompressor", "specMode", 1)
    choose("spectralCompressor", "specWindow", 6)
    page.evaluate("()=>$('save').click()")
    portable = work / "portable.vspst"
    wait_until(lambda: portable.exists() and page.evaluate("!state.dirty&&!$('save').disabled"))
    with zipfile.ZipFile(portable) as archive:
        chain = ET.fromstring(archive.read("chain.xml"))
        assert chain.get("version") == "53"
        patch = json.loads(chain.find("Patch").text)
        label = json.loads(archive.read("preset.json"))["name"] if "preset.json" in archive.namelist() else portable.stem
    shutil.copy2(portable, work / "presets" / portable.name)
    start_preset_draft(page, work)
    (work / "preset-action.txt").write_text(label, encoding="utf-8")
    page.evaluate("()=>$('open').click()")
    wait_until(lambda: page.evaluate("state.patch.mods?.length") == len(EFFECTS))
    for key in ("mods", "links", "midiLinks"):
        assert page.evaluate("key=>state.patch[key]", key) == patch[key]
    check_port_geometry(page)

    page.evaluate("commit(p=>{p.links=[];p.midiLinks=[];p.modRoutes=[]})")
    assert page.evaluate(Path(__file__).with_name("BuiltinParameterPanels.js").read_text(encoding="utf-8")) == 66
    assert hashlib.sha256(index.read_bytes()).digest() == digest
    assert not index.with_name("library-scan.lock").exists()
    assert not failures, failures
    print("PASS: unified Typhoon, 11 modes, Mix and Wet Gain, dual themes, ports, v53 recall and compatible parameter panels.", flush=True)


if __name__ == "__main__":
    harness.check_edit_history = check_effect_nodes
    harness.main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), False, True, history_only=True)
