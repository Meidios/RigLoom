import hashlib
import json
import shutil
import sys
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

import EditModeWindows as harness
from EditModeWindows import wait_until


MODULES = [
    ("operatorFm", "Operator", ("audio", "value")),
    ("harmonicBand", "Band", ("audio",)),
    ("crystal", "Crystal", ("audio",)),
    ("loom", "Loom", ("audio",)),
    ("cistern", "Cistern", ("audio",)),
    ("slide", "Slide", ("audio",)),
    ("paperTrace", "Trace", ("gate", "value")),
    ("wake", "Wake", ("midi", "gate", "value")),
    ("strata", "Strata", ("audio", "gate", "value")),
]


def check_port_geometry(page):
    problems = page.evaluate("""()=>{
        const errors=[],scale=camera.scale;
        for(const node of document.querySelectorAll('.patchNode.modNode')){
            const box=node.getBoundingClientRect(),kind=node.dataset.modKind;
            for(const side of ['input','output']){
                const ports=[...node.querySelectorAll('.port.'+side)];
                const rows=[];
                for(const p of ports){
                    const r=p.getBoundingClientRect(),x=r.left+r.width/2;
                    const y=(r.top+r.height/2-box.top)/scale;
                    if(Math.abs(x-(side==='input'?box.left:box.right))>.1)
                        errors.push([kind,p.dataset.port,'off edge',x]);
                    if(Math.abs(r.width/scale-22)>.1||Math.abs(r.height/scale-22)>.1)
                        errors.push([kind,p.dataset.port,'hit area',r.width,r.height]);
                    if(p.dataset.port==='mapping'){
                        if(Math.abs(y-15)>.1)errors.push([kind,'mapping',y]);
                    }else if(!p.closest('.macroLane'))rows.push(y);
                }
                rows.forEach((y,i)=>{
                    if(Math.abs(y-(39+24*i))>.1)errors.push([kind,side,'row',i,y]);
                });
            }
        }
        for(const hit of document.querySelectorAll('.cableHit')){
            const edge=hit.graphLink;
            for(const output of [true,false]){
                const id=output?edge.from:edge.to,side=output?'output':'input';
                const key=(output?edge.out:edge.input)??'audio';
                const selector='.port.'+side+'[data-id="'+CSS.escape(id)+'"][data-port="'+key+'"]';
                const channel=output?(edge.type==='control'?edge.channel:edge.fromPort)
                    :(['analysis','scope'].includes(edge.type)?edge.channel:edge.toPort);
                const exact=channel==null?null:document.querySelector(selector+'[data-channel="'+CSS.escape(String(channel))+'"]');
                const r=(exact??document.querySelector(selector)).getBoundingClientRect();
                const point=hit.getPointAtLength(output?0:hit.getTotalLength()).matrixTransform(hit.getScreenCTM());
                if(Math.hypot(point.x-r.left-r.width/2,point.y-r.top-r.height/2)>.1)
                    errors.push([id,side,key,'wire misses center']);
            }
        }
        return errors;
    }""")
    assert not problems, problems


def check_grouped_ports(page, work):
    index = work / "local" / "Snapshot Tool" / "library-index-v1.json"
    index_hash = hashlib.sha256(index.read_bytes()).hexdigest()
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.set_default_timeout(8000)
    wait_until(lambda: (work / "workspace-ready").exists())
    ids = {}
    for kind, name, outputs in MODULES:
        page.evaluate("name=>{$('library').classList.add('open');$('search').value=name;$('search').oninput();}", name)
        page.get_by_role("button", name="Add " + name, exact=True).evaluate("b=>b.click()")
        ids[kind] = wait_until(lambda: page.evaluate("k=>state.patch.mods?.find(m=>m.kind===k)?.id", kind))
        node = page.locator(f'.patchNode[data-node="{ids[kind]}"]')
        assert node.locator(".port").evaluate_all("ports=>ports.every(p=>!p.textContent)")
        assert node.locator(".port.output").evaluate_all("ports=>ports.map(p=>p.dataset.port)") == list(outputs)
        assert node.locator(".port.input").evaluate_all(
            "ports=>new Set(ports.map(p=>p.dataset.signal)).size===ports.length"
        )

    page.evaluate("""async ids=>{
        await commit(p=>{
            const positions={harmonicBand:[65,90],crystal:[475,90],cistern:[885,90],
                paperTrace:[55,465],wake:[465,475],loom:[875,465],operatorFm:[55,900],
                slide:[465,900],strata:[885,900]};
            for(const [kind,[x,y]] of Object.entries(positions))p.positions[ids[kind]]={x,y};
            p.positions.IN={x:20,y:28};p.positions.OUT={x:1340,y:210};
            p.links=[{from:'IN',to:ids.harmonicBand},
                ...['cistern','loom','slide','operatorFm','strata'].map(k=>({from:ids[k],to:'OUT'}))];
        });
        $('library').classList.remove('open');
    }""", ids)

    def jack(kind, side, signal):
        return page.locator(f'.patchNode[data-node="{ids[kind]}"] .port.{side}[data-port="{signal}"]')

    def click_wire(source, out, dest, into):
        jack(source, "output", out).evaluate("b=>b.click()")
        jack(dest, "input", into).evaluate("b=>b.click()")

    def drag_wire(a, side, a_port, b, b_port):
        page.evaluate("""async ([a,side,ap,b,bp])=>{
            camera.scale=.72;
            const world=$('chain').querySelector('.graphWorld');
            const first=world.querySelector('[data-node="'+a+'"]'),last=world.querySelector('[data-node="'+b+'"]');
            mapRenderer.viewport.fit({x:Math.max(0,Math.min(first.offsetLeft,last.offsetLeft)-45),
                y:Math.max(0,Math.min(first.offsetTop,last.offsetTop)-40)},true);
            const opposite=side==='input'?'output':'input';
            const source=first.querySelector('.port.'+side+'[data-port="'+ap+'"]');
            const dest=last.querySelector('.port.'+opposite+'[data-port="'+bp+'"]');
            const start=source.getBoundingClientRect(),stop=dest.getBoundingClientRect();
            const pointer=(type,r)=>source.dispatchEvent(new PointerEvent(type,{pointerId:46,isPrimary:true,
                bubbles:true,buttons:type==='pointerup'?0:1,button:0,clientX:r.left+r.width/2,clientY:r.top+r.height/2}));
            const capture=source.setPointerCapture;
            try{source.setPointerCapture=()=>{};pointer('pointerdown',start);pointer('pointermove',stop);pointer('pointerup',stop);}
            finally{source.setPointerCapture=capture;}
            await edits;
        }""", [ids[a], side, a_port, ids[b], b_port])

    def menu(title):
        return page.get_by_role("menu", name=title, exact=True)

    def choose(title, label):
        menu(title).get_by_role("menuitem", name=label, exact=True).evaluate("b=>b.click()")

    def routed(key, source, dest, out=0, into=0):
        return page.evaluate("""([key,source,dest,out,into])=>{
            const routes=key==='gates'?modById(dest).gates.map(gateEdge):state.patch[key];
            return routes?.some(r=>r.from===source&&(key==='gates'||r.to===dest)
                &&(r.fromPort??0)===out&&(r.toPort??0)===into);
        }""", [key, ids[source], ids[dest], out, into])

    def assert_separate_curves(source, dest, signal):
        hits = page.locator(f'.cableHit[data-from="{ids[source]}"][data-to="{ids[dest]}"][data-signal="{signal}"]')
        paths = hits.evaluate_all("paths=>paths.map(p=>p.getAttribute('d'))")
        assert len(paths) == 2 and len(set(paths)) == 2
        assert paths[0].split("C")[0] == paths[1].split("C")[0]
        assert paths[0].rsplit(",", 1)[1] == paths[1].rsplit(",", 1)[1]

    click_wire("harmonicBand", "audio", "crystal", "audio")
    choose("Band Audio Output", "Band B")
    choose("Crystal Audio Input", "Emitter A")
    wait_until(lambda:routed("links", "harmonicBand", "crystal", 2, 1))
    drag_wire("crystal", "input", "audio", "harmonicBand", "audio")
    choose("Band Audio Output", "Band B")
    assert menu("Crystal Audio Input").get_by_role("menuitem", name="Emitter A Connected", exact=True).is_disabled()
    page.keyboard.press("Escape")
    assert not routed("links", "harmonicBand", "crystal", 2, 2)
    drag_wire("crystal", "input", "audio", "harmonicBand", "audio")
    choose("Band Audio Output", "Band B")
    choose("Crystal Audio Input", "Emitter B")
    wait_until(lambda:routed("links", "harmonicBand", "crystal", 2, 2))
    assert_separate_curves("harmonicBand", "crystal", "audio")
    click_wire("crystal", "audio", "cistern", "audio")
    choose("Crystal Audio Output", "Quad D")
    choose("Cistern Audio Input", "Source R")
    wait_until(lambda:routed("links", "crystal", "cistern", 4, 2))
    click_wire("operatorFm", "audio", "cistern", "audio")
    choose("Operator Audio Output", "VCO")
    choose("Cistern Audio Input", "Source L")
    wait_until(lambda:routed("links", "operatorFm", "cistern", 1, 1))

    click_wire("wake", "midi", "operatorFm", "midi")
    choose("Wake MIDI Output", "MIDI 2")
    wait_until(lambda:routed("midiLinks", "wake", "operatorFm", 2))
    click_wire("wake", "midi", "operatorFm", "midi")
    assert menu("Wake MIDI Output").get_by_role("menuitem", name="MIDI All In Use", exact=True).is_disabled()
    choose("Wake MIDI Output", "MIDI 4")
    wait_until(lambda:routed("midiLinks", "wake", "operatorFm", 4))
    assert_separate_curves("wake", "operatorFm", "midi")
    for label,input_name,out,into in (("Gate 2","String 3",1,5),("Crash 1","Reset",4,2)):
        click_wire("wake", "gate", "loom", "reset")
        choose("Wake Gate Output", label)
        choose("Loom Gate Input", input_name)
        wait_until(lambda:routed("gates", "wake", "loom", out, into))
    assert_separate_curves("wake", "loom", "gate")

    for label,output in (("Offset 3",6),("Value 2",1)):
        drag_wire("paperTrace", "output", "value", "crystal", "target")
        choose("Trace Modulation Output", label)
        page.get_by_role("dialog", name="Select a Mapping Target").locator("[data-key=crystalFeedback]").evaluate("b=>b.click()")
        wait_until(lambda:routed("modRoutes", "paperTrace", "crystal", output))
    assert_separate_curves("paperTrace", "crystal", "mod")
    check_port_geometry(page)

    page.evaluate("()=>$('save').click()")
    portable = work / "portable.vspst"
    wait_until(lambda:portable.exists() and page.evaluate("!state.dirty&&!$('save').disabled"))
    with zipfile.ZipFile(portable) as archive:
        xml = ET.fromstring(archive.read("chain.xml"))
        saved = json.loads(xml.find("Patch").text)
        label = json.loads(archive.read("preset.json"))["name"] if "preset.json" in archive.namelist() else portable.stem
    assert xml.attrib["version"] == "42"
    shutil.copy2(portable, work / "presets" / portable.name)
    harness.start_preset_draft(page, work)
    assert page.evaluate("!state.patch.mods?.length")
    page.evaluate("()=>$('open').click()")
    marker = work / "preset-action.txt"
    marker.write_text(label, encoding="utf-8")
    wait_until(lambda:not marker.exists() and page.evaluate("!$('open').disabled"))
    assert all(page.evaluate("key=>state.patch[key]",key)==saved[key] for key in ("links","midiLinks","modRoutes","mods"))
    check_port_geometry(page)
    assert hashlib.sha256(index.read_bytes()).hexdigest() == index_hash
    assert not index.with_name("library-scan.lock").exists()
    assert not errors, errors
    print("PASS: nine compact nodes, grouped audio/MIDI/Gate/modulation routing, parallel cables and v42 recall.", flush=True)


if __name__ == "__main__":
    harness.check_alt_warper_workspace = check_grouped_ports
    harness.main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), False, True, warper_only=True)
