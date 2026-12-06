"""Exercise the Instrument editor on the private desktop with an isolated plug-in index."""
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


def verify(page, work):
    wait_until(lambda: (work / "workspace-ready").exists())
    page.set_default_timeout(8000)
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.on("console", lambda msg: errors.append(msg.text) if msg.type in ("error", "warning") else None)
    index = work / "local" / "Snapshot Tool" / "library-index-v1.json"
    digest = hashlib.sha256(index.read_bytes()).hexdigest()
    assert page.title() == "RigLoom" and page.url.startswith("https://studio.local/")
    assert page.evaluate("builtinControlCatalog.instrumentHost === true")
    print(page.url, page.title(), page.evaluate("[innerWidth, innerHeight]"), flush=True)
    page.evaluate("()=>addMod('osc')")
    original = page.evaluate("state.patch")
    keys = next(m["id"] for m in original["mods"] if m["kind"] == "midi")
    osc = next(m["id"] for m in original["mods"] if m["kind"] == "osc")
    assert original["midiLinks"] == [{"from": keys, "to": osc}]
    node = page.locator('.patchNode[data-mod-kind="midi"]')
    assert node.locator(".port.input").count() == 0
    assert node.locator(".port.output").evaluate_all("ps=>ps.map(p=>p.dataset.label??p.dataset.port)") == [
        "midi", "gate", "Pitch", "Velocity", "Modwheel", "Pitchwheel"]
    assert node.evaluate("""n=>{
        const osc=document.querySelector('.patchNode[data-mod-kind="osc"]');
        return n.offsetLeft+n.offsetWidth<osc.offsetLeft;
    }""")
    page.evaluate("()=>insertGraphNodes({duplicate:true})")
    assert page.evaluate("""id=>state.patch.midiLinks.length===2 &&
        state.patch.midiLinks.every(l=>l.from===id) &&
        new Set(state.patch.midiLinks.map(l=>l.to)).size===2""", keys)
    page.evaluate("()=>replayHistory('undo')")
    page.evaluate("()=>replayHistory('undo')")
    assert page.evaluate("!state.patch.mods?.length && !state.patch.midiLinks?.length")
    page.evaluate("()=>replayHistory('redo')")
    assert page.evaluate("state.patch.midiLinks") == original["midiLinks"]
    page.evaluate("()=>addMod('operatorFm',{x:980,y:90})")
    assert page.evaluate("""id=>state.patch.mods.filter(m=>m.kind==='midi').length===1 &&
        state.patch.midiLinks.length===2 && state.patch.midiLinks.every(l=>l.from===id)""", keys)
    page.evaluate("""async()=>{await deleteGraphNodes([state.patch.mods.find(m=>m.kind==='operatorFm').id]);
        await addMod('ar',{x:480,y:434});await addMod('invert',{x:810,y:440});
        await commit(p=>{
            const put=(kind,x,y)=>p.positions[p.mods.find(m=>m.kind===kind).id]={x,y};
            put('midi',216,78);put('osc',525,78);put('ar',525,364);put('invert',525,638);
            p.positions.IN={x:22,y:16};p.positions.OUT={x:942,y:78};
        });}""")

    def add_cc(cc):
        node.get_by_label("CC Number", exact=True).fill(str(cc))
        node.get_by_role("button", name="Add CC", exact=True).evaluate("b=>b.click()")
        page.evaluate("edits")

    add_cc(1)
    assert "Modwheel" in page.locator("#notice").inner_text()
    add_cc(11)
    add_cc(74)
    add_cc(74)
    assert "already" in page.locator("#notice").inner_text()
    assert page.evaluate("id=>modById(id).ccs", keys) == [11, 74]
    node.locator('.port[data-port="gate"]').evaluate("b=>b.click()")
    page.locator('.patchNode[data-mod-kind="ar"] .port[data-port="reset"]').evaluate("b=>b.click()")
    page.evaluate("edits")
    assert page.evaluate("state.patch.mods.find(m=>m.kind==='ar').gates") == [keys]
    # Exercise the actual wire gesture with DOM events, without moving the system cursor.
    page.evaluate("""async()=>{
        camera.scale=.72;mapRenderer.viewport.fit({x:160,y:28},true);
        const start=document.querySelector('[data-mod-kind=midi] .port[data-channel="78"]');
        const end=document.querySelector('[data-mod-kind=invert] .port[data-port=target]');
        const dispatch=(type,node)=>{
            const r=node.getBoundingClientRect();
            start.dispatchEvent(new PointerEvent(type,{pointerId:64,isPrimary:true,bubbles:true,
                button:0,buttons:type==='pointerup'?0:1,clientX:r.left+r.width/2,clientY:r.top+r.height/2}));
        };
        const capture=start.setPointerCapture;
        try{start.setPointerCapture=()=>{};dispatch('pointerdown',start);dispatch('pointermove',end);dispatch('pointerup',end);}
        finally{start.setPointerCapture=capture;}
        await edits;
    }""")
    assert page.evaluate("state.patch.modRoutes?.[0]?.fromPort") == 78
    page.evaluate("""async id=>{await commit(p=>{p.panelWidgets=[{id:'cc-scope',kind:'modulationScope',
        name:'CC 74',source:id,sourcePort:78,bounds:{x:0,y:0,width:260,height:112}}]});
        selectNodes([id]);await renderParams()}""", keys)
    assert page.locator("#params .modBinding").count() == 1
    for cc in (11, 74):
        node.get_by_role("button", name=f"Remove CC {cc}", exact=True).evaluate("b=>b.click()")
        page.evaluate("edits")
        assert page.evaluate("state.patch.modRoutes.length") == (1 if cc == 11 else 0)
        assert page.evaluate("state.patch.panelWidgets[0].source") == (keys if cc == 11 else "")
    page.evaluate("()=>replayHistory('undo')")
    assert page.evaluate("state.patch.modRoutes[0].fromPort===78 && state.patch.panelWidgets[0].sourcePort===78")
    (work / "midi-monitor").touch()
    wait_until(lambda: node.locator(".midiRow output").all_text_contents() ==
               ["All channels", "On", "C4 · 60", "101", "72", "-2048", "92"], 8)
    for theme in ("dark", "light"):
        page.evaluate("""async name=>{
            const palette=(await (await fetch('./theme.json')).json())[name];
            for(const [key,value] of Object.entries(palette))document.body.style.setProperty('--'+key,value);
            document.body.dataset.theme=name;document.body.style.colorScheme=name;
        }""", theme)
        for scale in (.25, .72, 1, 1.25, 2, 4):
            page.evaluate("scale=>{camera.scale=scale;mapRenderer.viewport.fit({x:170,y:28},true);mapRenderer.redraw()}", scale)
            check_port_geometry(page)
            assert node.evaluate("""n=>{
                const ports=n.querySelectorAll('.port.output'),rows=n.querySelectorAll('.midiRow');
                return rows.length===ports.length&&[...ports].every((p,i)=>{
                    const row=rows[i],r=row.getBoundingClientRect();
                    if(row.scrollWidth>row.clientWidth)return false;
                    const box=p.getBoundingClientRect(),y=box.top+box.height/2;
                    if(Math.abs(y-r.top-r.height/2)>.1)return false;
                    mapRenderer.viewport.fit({x:n.offsetLeft+n.offsetWidth-120/camera.scale,
                        y:n.offsetTop+(39+i*24)-100/camera.scale},true);
                    const b=p.getBoundingClientRect();
                    return [[0,0],[0,8],[0,-8],[-7,0],[7,0]].every(([dx,dy])=>
                        document.elementFromPoint(b.left+b.width/2+dx*camera.scale,b.top+b.height/2+dy*camera.scale)?.closest('.port')===p);
                });
            }"""), (theme, scale)
        page.evaluate("()=>{camera.scale=1;mapRenderer.viewport.fit({x:175,y:40},true);mapRenderer.redraw()}")
        if output:
            page.screenshot(path=str(output/f"midi-{theme}.png"), animations="disabled")
            rect = node.bounding_box()
            page.screenshot(path=str(output/f"midi-{theme}-node.png"), animations="disabled",
                            clip={"x":rect["x"]-15, "y":rect["y"]-15,
                                  "width":rect["width"]+30, "height":rect["height"]+30})
    (work / "midi-monitor").unlink()
    page.evaluate("()=>$('save').click()")
    portable = work / "portable.vspst"
    wait_until(lambda: page.evaluate("!state.dirty && !$('save').disabled"))
    with zipfile.ZipFile(portable) as archive:
        xml = ET.fromstring(archive.read("chain.xml"))
        saved = json.loads(xml.find("Patch").text)
        label = json.loads(archive.read("preset.json"))["name"] if "preset.json" in archive.namelist() else portable.stem
    assert xml.attrib["version"] == "44"
    shutil.copy2(portable, work / "presets" / portable.name)
    harness.start_preset_draft(page, work)
    assert page.evaluate("!state.patch.mods?.length")
    page.evaluate("()=>$('open').click()")
    marker = work / "preset-action.txt"
    marker.write_text(label, encoding="utf-8")
    wait_until(lambda: not marker.exists() and page.evaluate("!$('open').disabled"))
    for key in ("links", "midiLinks", "mods", "modRoutes", "panelWidgets"):
        assert page.evaluate("key=>state.patch[key]", key) == saved[key], key
    check_port_geometry(page)
    harness.start_preset_draft(page, work)
    page.evaluate("()=>{camera.scale=1;mapRenderer.viewport.fit({x:0,y:0},true)}")
    page.evaluate("()=>addMod('osc',{x:144,y:72})")
    assert node.evaluate("""n=>{
        const box=$('chain').getBoundingClientRect();
        return [n,document.querySelector('.patchNode[data-mod-kind="osc"]')].every(element=>{
            const r=element.getBoundingClientRect();
            return r.left>=box.left&&r.right<=box.right&&r.top>=box.top&&r.bottom<=box.bottom;
        });
    }""")
    assert not errors, errors
    assert hashlib.sha256(index.read_bytes()).hexdigest() == digest and not index.with_name("library-scan.lock").exists()
    print("PASS: Instrument auto-routing, live host MIDI, CC add/remove, undo/redo, 12 theme/zoom combinations and v44 recall.")


if __name__ == "__main__":
    output = Path(sys.argv[3]) if len(sys.argv) > 3 else None
    harness.check_alt_warper_workspace = verify
    harness.main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), False, True,
                 fixture={"instrumentHost": True}, warper_only=True)
