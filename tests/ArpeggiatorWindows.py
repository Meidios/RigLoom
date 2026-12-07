"""Check MIDI insertion and Arpeggiator on the isolated Instrument desktop."""
import hashlib
import json
import shutil
import sys
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

import EditModeWindows as harness
from EditModeWindows import wait_until
from GroupedPortsWindows import check_port_geometry


def check(page, work):
    wait_until(lambda: (work / "workspace-ready").exists())
    page.set_default_timeout(6500)
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.on("console", lambda msg: errors.append(msg.text) if msg.type in ("error", "warning") else None)
    index = work / "local" / "Snapshot Tool" / "library-index-v1.json"
    digest = hashlib.sha256(index.read_bytes()).digest()
    assert page.title() == "RigLoom" and page.url.startswith("https://studio.local/")
    assert page.evaluate("builtinControlCatalog.instrumentHost === true")
    print(page.url, page.title(), page.evaluate("[innerWidth,innerHeight]"), flush=True)
    page.evaluate("()=>addMod('osc')")
    original = page.evaluate("state.patch")
    edge = original["midiLinks"][0]
    page.evaluate("""()=>{$('library').classList.add('open');$('search').value='Arpeggiator';$('search').oninput()}""")
    tile = page.get_by_role("button", name="Add Arpeggiator", exact=True)
    # Native drag/drop handlers, synthesized in the private WebView without moving the OS cursor.
    result = tile.evaluate("""async tile=>{
        const wire=[...document.querySelectorAll('.cableHit')].find(w=>w.graphLink.type==='midi');
        const pt=wire.getPointAtLength(wire.getTotalLength()/2).matrixTransform(wire.getScreenCTM());
        const dt=new DataTransfer(),frame=document.querySelector('.graphWorld').parentElement;
        const drag=(target,type)=>target.dispatchEvent(new DragEvent(type,{bubbles:true,cancelable:true,
            dataTransfer:dt,clientX:pt.x,clientY:pt.y}));
        drag(tile,'dragstart');drag(frame,'dragover');
        const highlighted=!!document.querySelector('.midiCable.insertTarget');
        drag(frame,'drop');drag(tile,'dragend');await edits;return highlighted;
    }""")
    assert result, "The MIDI cable did not highlight"
    node = page.locator('.patchNode[data-mod-kind="arpeggiator"]')
    node.wait_for()
    ident = node.get_attribute("data-node")
    linked = [{"from": edge["from"], "to": ident}, {"from": ident, "to": edge["to"]}]
    assert page.evaluate("state.patch.midiLinks") == linked
    assert page.evaluate("state.patch.links") == original["links"]
    page.evaluate("()=>replayHistory('undo')")
    assert page.evaluate("state.patch.midiLinks") == [edge]
    page.evaluate("()=>replayHistory('redo')")
    assert page.evaluate("state.patch.midiLinks") == linked
    page.evaluate("""async id=>{await commit(p=>{
        for(const m of p.mods)p.positions[m.id]={x:{midi:16,arpeggiator:292,osc:796}[m.kind],y:150};
        p.positions.IN={x:-136,y:-50};p.positions.OUT={x:1200,y:150};
    });camera.scale=1;mapRenderer.viewport.fit({x:196,y:48},true);mapRenderer.redraw();
    selectNodes([id],id);await renderParams()}""", ident)
    assert node.locator('.port.input').evaluate_all('a=>a.map(p=>p.dataset.port)') == ['midi', 'target', 'mapping']
    assert node.locator('.port.output').evaluate_all('a=>a.map(p=>p.dataset.port)') == ['midi']

    def change(key, value):
        field = node.locator(f'[data-param="{key}"]')
        field.evaluate("""(el,v)=>{if(el.tagName==='BUTTON')el.click();
            else{el.value=String(v);el.dispatchEvent(new Event('change',{bubbles:true}));}}""",
            100*value if key in ("arpGate", "arpSwing") else value)
        page.evaluate("edits")
        assert page.evaluate("([id,key])=>modById(id)[key]", [ident, key]) == value, key

    def capture_node(name):
        if output:
            box = node.bounding_box()
            page.screenshot(path=str(output / f"arpeggiator-{name}.png"), animations="disabled",
                            clip={"x":box["x"]-19,"y":box["y"]-15,"width":box["width"]+38,"height":box["height"]+30})

    assert node.locator('[data-param=arpStyle] option').count() == 18
    for name, expected in (("Previous Style", 1), ("Next Style", 2)):
        node.get_by_role("button", name=name).evaluate("b=>b.click()")
        page.evaluate("edits")
        assert page.evaluate("id=>modById(id).arpStyle", ident) == expected
    change("arpSync", False)
    change("arpTime", 138.5)
    change("arpSync", True)
    for key in ("arpRate","arpInterval"):
        labels=node.locator(f'select[data-param="{key}"] option').all_text_contents()
        assert labels==['1/256','1/128','1/64','1/32','1/16','1/8','1/4','1/2','1/1','1 Bar','2 Bars','4 Bars']
    node.locator('.arpRate [role=slider]').evaluate("""b=>b.dispatchEvent(
        new KeyboardEvent('keydown',{key:'ArrowUp',bubbles:true,cancelable:true}))""")
    page.evaluate("edits")
    assert page.evaluate("id=>modById(id).arpRate", ident) == 10
    change("arpRate", 7)
    change("arpHold", True)
    change("arpOffset", 1)
    change("arpOffset", 0)
    dial = node.locator('.arpTiming [role=slider]')
    swing = node.locator('input[data-param=arpSwing]')
    assert page.locator('#params [data-param]').count() == 0

    def check_swing(visible, percent):
        assert dial.count() == 1 and dial.is_visible() == visible
        assert swing.count() == 1 and swing.is_visible() == visible
        assert float(swing.input_value()) == percent
        assert float(dial.get_attribute("aria-valuenow")) == percent

    check_swing(False, 60)
    capture_node("straight")
    change("arpGroove", 1)
    check_swing(True, 60)
    dial.evaluate("""b=>b.dispatchEvent(new KeyboardEvent('keydown',{key:'End',bubbles:true,cancelable:true}))""")
    page.evaluate("edits")
    check_swing(True, 100)
    change("arpSwing", .375)
    change("arpGroove", 0)
    check_swing(False, 37.5)
    page.evaluate("()=>replayHistory('undo')")
    check_swing(True, 37.5)
    page.evaluate("()=>replayHistory('redo')")
    check_swing(False, 37.5)
    change("arpGroove", 3)
    check_swing(True, 37.5)
    change("arpGroove", 2)
    change("arpSwing", .625)
    check_swing(True, 62.5)
    change("arpRetrigger", 2)
    change("arpInterval", 6)
    change("arpVelocity", True)
    change("arpVelRetrig", True)
    change("arpTarget", 52)
    change("arpDecay", 680)
    change("arpScale", 0)
    change("arpRoot", 2)
    change("arpDegrees", 3)
    change("arpScale", 11)
    change("arpDistance", 12)
    change("arpSteps", 1)
    change("arpGate", 0.03)
    change("arpRepeats", 3)
    change("arpRepeats", 0)
    change("arpStyle", 8)
    wait_until(lambda: node.locator(".arpNote").count() == 6, 4)
    change("arpStyle", 2)
    (work / "arpeggio-start").touch()
    (work / "arpeggio-monitor").touch()
    wait_until(lambda: node.locator(".active .arpNote").count() == 1, 5)
    step = node.evaluate("n=>[...n.querySelectorAll('.arpNote')].findIndex(r=>r.parentElement.matches('.active'))")
    wait_until(lambda: node.evaluate("""(n,i)=>![...n.querySelectorAll('.arpNote')][i].parentElement.matches('.active')""", step), 5)
    for theme in ("dark", "light"):
        page.evaluate("""async name=>{const paint=(await (await fetch('./theme.json')).json())[name];
            for(const [key,v] of Object.entries(paint))document.body.style.setProperty('--'+key,v);
            document.body.dataset.theme=name;document.body.style.colorScheme=name;}""", theme)
        for scale in (.25, .72, 1, 1.25, 2, 4):
            page.evaluate("s=>{camera.scale=s;mapRenderer.viewport.fit({x:196,y:48},true);mapRenderer.redraw()}", scale)
            check_port_geometry(page)
            assert node.evaluate("""n=>[...n.querySelectorAll('.port')].every(p=>{
                const x=n.offsetLeft+p.offsetLeft+11-150/camera.scale;
                const y=n.offsetTop+p.offsetTop+11-110/camera.scale;
                mapRenderer.viewport.fit({x,y},true);
                const b=p.getBoundingClientRect();
                return [[0,0],[-8,0],[8,0],[0,-8],[0,8]].every(([dx,dy])=>
                    document.elementFromPoint(b.left+b.width/2+dx*camera.scale,b.top+b.height/2+dy*camera.scale)?.closest('.port')===p);
            })"""), (theme, scale)
        page.evaluate("()=>{camera.scale=1;mapRenderer.viewport.fit({x:196,y:48},true);mapRenderer.redraw()}")
        assert node.evaluate("""n=>{
            const row=[...n.querySelector('.modOptions').children].map(el=>el.getBoundingClientRect());
            return row.every((r,i)=>!i||r.left>row[i-1].right)&&
                [...n.querySelectorAll('.field,.modValue,.modNumber,.modDial')].every(f=>f.scrollWidth<=f.clientWidth+2);
        }""")
        capture_node(theme)
    page.evaluate("""async()=>{const p=(await (await fetch('./theme.json')).json()).dark;
        for(const [key,v] of Object.entries(p))document.body.style.setProperty('--'+key,v);
        document.body.dataset.theme='dark';document.body.style.colorScheme='dark';
        camera.scale=.55;mapRenderer.viewport.fit({x:-24,y:-155},true);mapRenderer.redraw()}""")
    if output:
        page.screenshot(path=str(output / "arpeggiator-routing.png"), animations="disabled")
    connect = """()=>{
        const start=document.querySelector('[data-mod-kind=midi] .port[data-channel="2"]');
        const end=document.querySelector('[data-mod-kind=arpeggiator] .port[data-port=target]');
        const send=(type,el)=>{
            const r=el.getBoundingClientRect();
            start.dispatchEvent(new PointerEvent(type,{pointerId:42,isPrimary:true,bubbles:true,
                button:0,buttons:type==='pointerup'?0:1,clientX:r.left+r.width/2,clientY:r.top+r.height/2}));
        };
        const capture=start.setPointerCapture;
        try {start.setPointerCapture=()=>{};send('pointerdown',start);send('pointermove',end);send('pointerup',end);}
        finally {start.setPointerCapture=capture;}
    }"""
    for key in ("arpGate", "arpSwing"):
        page.evaluate(connect)
        page.locator(f'.parameterChoices [data-key="{key}"]').evaluate('b=>b.click()')
        page.evaluate("edits")
        assert page.evaluate("key=>state.patch.modRoutes.some(r=>r.fromPort===2&&r.key===key)", key)
    for key in (edge["from"], ident):
        page.evaluate("async id=>{selectNodes([id],id);await renderParams()}",key)
        assert page.locator("#params .modBinding").count() == 2
    (work / "arpeggio-monitor").unlink()
    page.evaluate("()=>$('save').click()")
    portable = work / "portable.vspst"
    wait_until(lambda: page.evaluate("!state.dirty && !$('save').disabled"))
    with zipfile.ZipFile(portable) as archive:
        xml = ET.fromstring(archive.read("chain.xml"))
        saved = json.loads(xml.find("Patch").text)
        label = json.loads(archive.read("preset.json"))["name"] if "preset.json" in archive.namelist() else portable.stem
    assert xml.attrib["version"] == "45"
    shutil.copy2(portable, work / "presets" / portable.name)
    harness.start_preset_draft(page, work)
    assert page.evaluate("!state.patch.mods?.length")
    page.evaluate("()=>$('open').click()")
    marker = work / "preset-action.txt"
    marker.write_text(label, encoding="utf-8")
    wait_until(lambda: not marker.exists() and page.evaluate("!$('open').disabled"))
    for key in ("links","mods","midiLinks","modRoutes"):
        assert page.evaluate("key=>state.patch[key]", key) == saved[key], key
    assert swing.is_visible() and float(swing.input_value()) == 62.5
    assert node.locator('.active .arpNote').count() == 0
    check_port_geometry(page)
    assert not errors, errors
    assert digest == hashlib.sha256(index.read_bytes()).digest() and not index.with_name("library-scan.lock").exists()
    print("PASS: Arpeggiator insertion, Swing visibility and undo/redo, controls, live chord, 12 theme/zoom combinations, mappings and v45 recall.")


if __name__ == "__main__":
    output = Path(sys.argv[3]) if len(sys.argv) > 3 else None
    harness.check_alt_warper_workspace = check
    harness.main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), False, True,
                 fixture={"instrumentHost": True}, warper_only=True)
