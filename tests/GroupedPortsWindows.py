import hashlib
import json
import math
import os
import shutil
import sys
import wave
import xml.etree.ElementTree as ET
import zipfile
from array import array
from pathlib import Path

import EditModeWindows as harness
from EditModeWindows import preview_palette, wait_until


MODULES = [
    ("operatorFm", "Operator", ("audio", "value")),
    ("macroOscillator", "Macro Oscillator", ("audio", "audio")),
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
                    }else if(!p.closest('.macroLane,.bandPort'))rows.push(y);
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


def check_loom_layout(page, work, loom_id):
    node = page.locator(f'.patchNode[data-node="{loom_id}"]')
    panel = node.locator('.modPanel')
    captures = os.environ.get('RIGLOOM_LOOM_CAPTURES')
    if captures:
        capture_session = page.context.new_cdp_session(page)
        capture_session.send('Emulation.setDeviceMetricsOverride',
                             dict(width=1740, height=960, deviceScaleFactor=1, mobile=False))
        wait_until(lambda: page.evaluate('innerWidth') == 1740)

    def check_columns(host, stacked=False):
        assert host.evaluate("""(p, stacked)=>{
            const box=q=>p.querySelector(q).getBoundingClientRect();
            const scope=box('.patchModuleDisplay'),strings=box('.loomStringControls');
            const tone=box('.loomTone'),pickup=box('.loomPickup'),tuning=box('.loomTuning'),output=box('.loomOutput');
            return stacked?strings.top>=tuning.bottom:
              strings.left>scope.right&&Math.abs(tone.top-pickup.top)<1&&Math.abs(tuning.top-output.top)<1;
        }""", stacked)

    def parameters(host, group):
        return host.locator(f'{group} [data-param]:visible').evaluate_all('fields=>fields.map(f=>f.dataset.param)')

    assert panel.locator('.moduleString').count() == 8
    assert parameters(panel, '.loomTone') == ['pitchOctave', 'pitchCents', 'stringDecay', 'stringDamp', 'loomBody', 'stringCouple', 'loomExcite']
    assert parameters(panel, '.loomTuning') == ['stringRoot', 'loomTuning', 'stringScale', 'loomPattern', 'stringAuto']
    assert parameters(panel, '.loomPickup') == ['stringPick', 'stringWidth', 'stringRate', 'stringDensity', 'loomSpread', 'loomOctave']
    assert parameters(panel, '.loomOutput') == ['stringOutputDb']
    for n in range(1, 9):
        panel.get_by_role('combobox', name='String', exact=True).select_option(str(n))
        assert parameters(panel, '.loomStringControls') == [f'loom{key}{n}' for key in ('On', 'Tune', 'Decay', 'Stiff', 'Position', 'Color', 'Level')]
    power = panel.get_by_role('button', name='String 8 Enable')
    assert 'power.svg' in power.locator('i').get_attribute('style') and not power.text_content()
    power.evaluate('b=>b.click()')
    wait_until(lambda: power.get_attribute('aria-pressed') == 'false')

    (work / 'band-monitor').touch()
    wait_until(lambda: panel.locator('.moduleString .graphLabel').first.text_content().endswith('Hz'))
    assert panel.locator('.moduleString.inactive').count() == 1
    panel.get_by_role('combobox', name='String', exact=True).select_option('1')
    for theme in ('dark', 'graphite'):
        preview_palette(page, theme)
        check_columns(panel)
        root = panel.get_by_role('spinbutton', name='Root', exact=True)
        assert root.get_attribute('aria-valuetext') == 'C3 · MIDI 48'
        assert panel.locator('.noteValue .sampleNoteName').is_visible()
        for scale in (.65, 1):
            page.evaluate('scale=>{camera.scale=scale;mapRenderer.viewport.fit({x:835,y:440},true);mapRenderer.redraw()}', scale)
            check_port_geometry(page)
        if captures:
            page.evaluate('id=>{selectNodes([id],id);return renderParams()}', loom_id)
            node.screenshot(path=str(Path(captures) / f'{theme}.png'))
    (work / 'band-monitor').unlink()

    page.evaluate("async id=>{await addSurfacePreset(sharinganPreset,undefined,[id]);await activateView('panel')}", loom_id)
    mirror = page.locator('.sharingan .modPanel[data-kind=loom]')
    check_columns(mirror)
    body = mirror.locator('..')
    w, h, content_w, content_h = body.evaluate('e=>[e.clientWidth,e.clientHeight,e.scrollWidth,e.scrollHeight]')
    assert content_w <= w and content_h <= h, (w, h, content_w, content_h)
    body.evaluate("e=>e.style.width='320px'")
    check_columns(mirror, stacked=True)
    assert body.evaluate('e=>e.scrollWidth===e.clientWidth')
    body.evaluate("e=>e.style.removeProperty('width')")
    mirror.get_by_role('combobox', name='String', exact=True).select_option('8')
    level = mirror.locator('input[data-param=loomLevel8]')
    level.fill('81.2345')
    level.press('Enter')
    level.blur()
    wait_until(lambda: page.evaluate('id=>Math.abs(modById(id).loomLevel8-.812345)<1e-10', loom_id))
    assert level.input_value() == '81.2'
    root = mirror.get_by_role('spinbutton', name='Root', exact=True)
    root.fill('61')
    assert not mirror.locator('.noteValue .sampleNoteName').is_visible()
    root.press('Enter')
    root.blur()
    wait_until(lambda: root.get_attribute('aria-valuetext') == 'C♯4 · MIDI 61')
    page.evaluate("activateView('map')")


def check_root_readouts(page, ids):
    targets = dict(loom='stringRoot', slide='stringRoot', wake='wakeRoot', strata='strataRoot', operatorFm='rootNote')
    page.evaluate("""async ([ids,roots])=>{
        await commit(p=>{
            p.panelWidgets=Object.entries(roots).map(([kind,key],i)=>{
                const node=ids[kind];
                p.mods.find(m=>m.id===node)[key]=61;
                return {id:'root-'+kind,kind:'parameterReadout',name:'Root',node,key,showBase:true,
                    bounds:{x:i*184,y:550,width:176,height:88}};
            });
            p.controls.push({id:'root-dial',type:'knob',name:'Root Note',autoName:true,min:0,max:100,value:100*37/72,
                maps:[{node:ids.loom,key:'stringRoot',label:'Root Note',low:0,high:1}]});
            p.modRoutes.push({from:ids.paperTrace,to:ids.loom,key:'stringRoot',label:'Root Note',depth:0});
        });
    }""", [ids, targets])
    assert page.evaluate("state.patch.controls.find(c=>c.id==='root-dial').name") == 'Root'
    assert page.evaluate("state.patch.modRoutes.find(r=>r.key==='stringRoot').label") == 'Root'
    readings = page.evaluate("request('panelMeters')")
    assert readings['@readouts']['root-dial']['x'] == 'C♯4'
    for kind, key in targets.items():
        choices = page.evaluate("node=>request('panelParameters',{node})", ids[kind])
        assert next(item['name'] for item in choices if item['key'] == key) == 'Root'
        assert readings[f'root-{kind}']['base'] == 'C♯4'


def check_macro_root(page, macro_id):
    node = page.locator(f'.patchNode[data-node="{macro_id}"]')
    panel = node.locator('.modPanel')
    mode = panel.get_by_role('combobox', name='Play Mode')
    root = panel.locator('.macroStatus input[data-param=rootNote]')
    assert not root.is_visible()
    for theme in ('dark', 'graphite'):
        preview_palette(page, theme)
        metrics = []
        for play_mode in ('gate', 'strike', 'drone'):
            mode.select_option(play_mode)
            wait_until(lambda: page.evaluate('([id,mode])=>modById(id).macroMode===mode', [macro_id, play_mode]))
            assert root.is_visible() == (play_mode == 'drone')
            metrics.append(node.evaluate("""n=>[n.offsetWidth,n.offsetHeight,
                ...Array.from(n.querySelectorAll('.macroLane'),row=>row.offsetTop)]"""))
        assert metrics[0] == metrics[1] == metrics[2], metrics
        assert root.evaluate("""input=>{
            const header=input.closest('.macroStatus'),r=input.getBoundingClientRect(),h=header.getBoundingClientRect();
            return input.offsetWidth<=40&&input.offsetHeight<=18&&Math.abs(r.right-h.right)<1;
        }""")
        check_port_geometry(page)
        if captures := os.environ.get('RIGLOOM_MACRO_CAPTURES'):
            page.evaluate("""id=>{
                const {x,y}=state.patch.positions[id];
                camera.scale=1;mapRenderer.viewport.fit({x:x-32,y:y-24},true);mapRenderer.redraw();
            }""", macro_id)
            node.screenshot(path=str(Path(captures) / f'{theme}.png'))
    root.fill('74')
    root.press('Enter')
    root.blur()
    wait_until(lambda: root.get_attribute('aria-valuetext') == 'D5 · MIDI 74')
    mode.select_option('gate')
    wait_until(lambda: not root.is_visible())
    mode.select_option('drone')
    wait_until(lambda: root.is_visible())
    assert root.input_value() == '74'
    page.evaluate("async id=>{await addSurfacePreset(sharinganPreset,undefined,[id]);await activateView('panel')}", macro_id)
    mirror = page.locator('.sharingan .modPanel[data-kind=macroOscillator]')
    root = mirror.get_by_role('spinbutton', name='Root', exact=True)
    assert root.is_visible() and root.input_value() == '74'
    mirror.get_by_role('combobox', name='Play Mode').select_option('strike')
    wait_until(lambda: not root.is_visible())
    mirror.get_by_role('combobox', name='Play Mode').select_option('drone')
    wait_until(lambda: root.is_visible())
    page.evaluate("activateView('map')")


def check_strata_layout(page, work, strata_id):
    node = page.locator(f'.patchNode[data-node="{strata_id}"]')
    panel = node.locator('.modPanel')

    def check_columns(host, stacked=False):
        assert host.evaluate("""(p,stacked)=>{
            const [table,voice]=p.querySelector('.strataLayout').children;
            const a=table.getBoundingClientRect(),b=voice.getBoundingClientRect();
            return (stacked?b.top>=a.bottom:b.left>=a.right&&b.top===a.top)&&
              [...p.querySelectorAll('.modDial .controlFace')].every(e=>e.offsetWidth<=36);
        }""", stacked)

    file = work / 'Test Square Table.wav'
    with wave.open(str(file), 'wb') as audio:
        audio.setparams((1, 2, 48000, 0, 'NONE', 'not compressed'))
        audio.writeframes(array('h', (int(12000 * math.sin(math.tau * i / 256)) for i in range(1024))).tobytes())
    panel.get_by_role('combobox', name='WAV Frame Size').select_option('256')
    panel.get_by_role('checkbox', name='Square Grid for Plain WAV').evaluate('b=>b.click()')
    picker = panel.locator('input[type=file]')
    picker.set_input_files(file)
    filename = panel.locator('.modOptions .moduleFile')
    wait_until(lambda: filename.get_attribute('title') == 'Test Square Table · 2 × 2 × 1')
    factory_button = panel.get_by_role('button', name='Use Factory Table')
    factory_button.evaluate('b=>b.click()')
    factory_choice = panel.get_by_role('combobox', name='Factory Table')
    wait_until(lambda: factory_choice.is_visible())
    picker.set_input_files(file)
    wait_until(lambda: filename.is_visible() and not factory_choice.is_visible())

    add = panel.get_by_role('button', name='Add Waypoint')
    clear = panel.get_by_role('button', name='Clear Waypoints')
    add.evaluate('b=>b.click()')
    wait_until(lambda: clear.is_enabled())
    clear.evaluate('b=>b.click()')
    wait_until(lambda: clear.is_disabled())
    add.evaluate('b=>b.click()')
    for label in ('Grid Path', 'Wrap X', 'Wrap Z', 'Fixed Glide Time'):
        toggle = panel.get_by_role('button', name=label, exact=True)
        toggle.evaluate('b=>b.click()')
        wait_until(lambda: toggle.get_attribute('aria-pressed') == 'true')
    timer = panel.get_by_role('button', name='Fixed Glide Time')
    assert 'timer.svg' in timer.locator('i').get_attribute('style') and not timer.text_content()
    assert panel.locator('.strataWrap button').all_text_contents() == ['X', 'Y', 'Z']

    (work / 'band-monitor').touch()
    wait_until(lambda: bool(panel.locator('.patchModuleDisplay .moduleTrace').get_attribute('d')))
    captures = os.environ.get('RIGLOOM_STRATA_CAPTURES')
    if captures:
        session = page.context.new_cdp_session(page)
        session.send('Emulation.setDeviceMetricsOverride', dict(width=1740, height=960, deviceScaleFactor=1, mobile=False))
        wait_until(lambda: page.evaluate('innerWidth') == 1740)
    for theme in ('dark', 'graphite'):
        preview_palette(page, theme)
        check_columns(panel)
        for scale in (.65, 1):
            page.evaluate("""([id,scale])=>{
                const {x,y}=state.patch.positions[id];
                camera.scale=scale;mapRenderer.viewport.fit({x:x-32,y:y-24},true);mapRenderer.redraw();
            }""", [strata_id, scale])
            check_port_geometry(page)
        if captures:
            page.evaluate('id=>{selectNodes([id],id);return renderParams()}', strata_id)
            node.screenshot(path=str(Path(captures) / f'{theme}.png'))
    (work / 'band-monitor').unlink()

    page.evaluate("async id=>{await addSurfacePreset(sharinganPreset,undefined,[id]);await activateView('panel')}", strata_id)
    mirror = page.locator('.sharingan .modPanel[data-kind=strata]')
    check_columns(mirror)
    body = mirror.locator('..')
    w, h, content_w, content_h = body.evaluate('e=>[e.clientWidth,e.clientHeight,e.scrollWidth,e.scrollHeight]')
    assert content_w <= w and content_h <= h, (w, h, content_w, content_h)
    body.evaluate("e=>e.style.width='320px'")
    check_columns(mirror, stacked=True)
    assert body.evaluate('e=>e.scrollWidth===e.clientWidth')
    body.evaluate("e=>e.style.removeProperty('width')")
    warp = mirror.locator('input[data-param=strataWarp]')
    warp.fill('31.2345')
    warp.press('Enter')
    warp.blur()
    wait_until(lambda: page.evaluate('id=>Math.abs(modById(id).strataWarp-.312345)<1e-10', strata_id))
    assert warp.input_value() == '31.2'
    page.evaluate("activateView('map')")


def check_mixer_wire_order(page):
    fan = page.locator('.cableHit[data-from="height-split"][data-to="height-mixer"]')
    assert fan.count() == 16
    problems = fan.evaluate_all("""paths=>{
        paths.sort((a,b)=>a.graphLink.fromPort-b.graphLink.fromPort);
        const problems=[],samples=[];
        for(const hit of paths){
            const length=hit.getTotalLength(),start=hit.getPointAtLength(0),end=hit.getPointAtLength(length);
            const ranks=[];
            for(let i=1;i<20;++i){
                const x=start.x+(end.x-start.x)*i/20;
                let low=0,high=length;
                for(let j=0;j<22;++j){
                    const middle=(low+high)/2;
                    if(hit.getPointAtLength(middle).x<x)low=middle;else high=middle;
                }
                const p=hit.getPointAtLength((low+high)/2);
                if(Math.abs(p.x-x)>.06||p.y<Math.min(start.y,end.y)-.06||p.y>Math.max(start.y,end.y)+.06)
                    problems.push(['overshoot',hit.graphLink.fromPort,i,p.x,p.y]);
                ranks.push(p.y);
            }
            const previous=samples.at(-1);
            if(previous&&ranks.some((y,i)=>y<=previous[i]))problems.push(['crossing',hit.graphLink.fromPort]);
            if(hit.getAttribute('d')!==hit.previousElementSibling.getAttribute('d')||
                hit.getAttribute('d')!==hit.nextElementSibling.getAttribute('d'))problems.push(['path mismatch',hit.graphLink.fromPort]);
            samples.push(ranks);
        }
        return problems;
    }""")
    assert not problems, problems


def check_mixer_height(page):
    page.evaluate("""async()=>{
        await commit(p=>{
            p.mods.push({...modDefaults('bandSplit'),id:'height-split',cuts:Array.from({length:15},(_,i)=>100*(i+1))},
                        {...modDefaults('audioMixer'),id:'height-mixer'});
            p.positions['height-split']={x:100,y:2200};
            p.positions['height-mixer']={x:1220,y:2240};
            p.links.push({from:'IN',to:'height-split'},{from:'height-mixer',to:'OUT'});
        });
    }""")
    mixer = page.locator('.patchNode[data-node="height-mixer"]')
    channels = mixer.locator('.mixerChannels')
    empty = channels.locator('.mixerEmpty')

    def set_input_count(count):
        page.evaluate("""count=>commit(p=>{
            p.links=p.links.filter(link=>link.to!=='height-mixer');
            for(let i=0;i<count;i++)p.links.push({from:'height-split',fromPort:i,to:'height-mixer'});
        })""", count)
        assert channels.locator('.mixerChannel').count() == count
        assert empty.is_visible() == (count == 0)
        assert channels.evaluate('e=>e.scrollHeight===e.clientHeight')
        return mixer.evaluate('e=>e.offsetHeight')

    for theme in ('dark', 'graphite'):
        preview_palette(page, theme)
        heights = [set_input_count(n) for n in (0, 1, 8, 16)]
        assert heights[0] < heights[1] < heights[2] < heights[3], heights
        assert set_input_count(1) == heights[1]
        assert set_input_count(0) == heights[0]
        set_input_count(16)
        for scale in (.65,1):
            page.evaluate('scale=>{camera.scale=scale;mapRenderer.viewport.fit({x:670,y:2180},true);mapRenderer.redraw()}',scale)
            check_port_geometry(page)
            check_mixer_wire_order(page)
            assert page.evaluate("""()=>[0,7,15].every(channel=>{
                const world=$('chain').querySelector('.graphWorld');
                const hit=[...world.querySelectorAll('.cableHit[data-from="height-split"][data-to="height-mixer"]')]
                    .find(p=>p.graphLink.fromPort===channel);
                const at=hit.getPointAtLength(hit.getTotalLength()*.7).matrixTransform(hit.getScreenCTM());
                return wireAtPoint(world,at.x,at.y)===hit;
            })""")
        output = os.environ.get('RIGLOOM_WIRE_PREVIEW_DIR')
        if output:
            page.locator('#chain').screenshot(path=Path(output)/f'wire-fan-{theme}.png',animations='disabled')
        page.evaluate('()=>commit(p=>{p.links.reverse();})')
        check_mixer_wire_order(page)
        page.evaluate('()=>commit(p=>{p.links.reverse();})')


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
                slide:[465,900],strata:[885,1030],macroOscillator:[55,1450]};
            for(const [kind,[x,y]] of Object.entries(positions))p.positions[ids[kind]]={x,y};
            p.positions.IN={x:20,y:28};p.positions.OUT={x:1340,y:210};
            p.links=[{from:'IN',to:ids.harmonicBand},
                ...['cistern','loom','slide','operatorFm','strata','macroOscillator'].map(k=>({from:ids[k],to:'OUT'}))];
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

    def assert_separate_curves(source, dest, signal, check_picking=False):
        hits = page.locator(f'.cableHit[data-from="{ids[source]}"][data-to="{ids[dest]}"][data-signal="{signal}"]')
        assert hits.count() == 2
        assert hits.evaluate_all("""([a,b])=>{
            const at=(p,end)=>p.getPointAtLength(end?p.getTotalLength():0);
            const coincident=(p,q)=>Math.hypot(p.x-q.x,p.y-q.y)<.01;
            return a.getAttribute('d')!==b.getAttribute('d')&&coincident(at(a,false),at(b,false))&&coincident(at(a,true),at(b,true));
        }""")
        if not check_picking:
            return
        assert hits.evaluate_all("""paths=>{
            const world=$('chain').querySelector('.graphWorld'),before={...camera};
            try{
                return paths.every(hit=>{
                    const middle=hit.getPointAtLength(hit.getTotalLength()/2),scale=camera.scale;
                    mapRenderer.viewport.fit({x:middle.x-$('chain').clientWidth/(2*scale),y:middle.y-$('chain').clientHeight/(2*scale)},true);
                    const at=middle.matrixTransform(hit.getScreenCTM());
                    return wireAtPoint(world,at.x,at.y)===hit;
                });
            }finally{mapRenderer.viewport.fit(before,true);}
        }""")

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
    assert_separate_curves("harmonicBand", "crystal", "audio", check_picking=True)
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
    check_loom_layout(page, work, ids['loom'])
    check_root_readouts(page, ids)
    check_macro_root(page, ids['macroOscillator'])
    check_strata_layout(page, work, ids['strata'])
    check_mixer_height(page)

    page.evaluate("()=>$('save').click()")
    portable = work / "portable.vspst"
    def saved_snapshot():
        review = page.locator('#exportReview[open]')
        assert not review.count(), review.inner_text()
        return portable.exists() and page.evaluate("!state.dirty&&!$('save').disabled")

    wait_until(saved_snapshot)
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
    assert all(page.evaluate("key=>state.patch[key]",key)==saved[key] for key in (
        "links", "midiLinks", "modRoutes", "mods", "mirrors", "controls", "panelWidgets"))
    macro = page.locator('.patchNode[data-mod-kind=macroOscillator]')
    assert macro.locator('.macroStatus input[data-param=rootNote]:visible').input_value() == '74'
    assert page.locator('.patchNode[data-mod-kind=strata] .moduleFile').get_attribute('title') == 'Test Square Table · 2 × 2 × 1'
    mixer = page.locator('.patchNode[data-node="height-mixer"] .mixerChannels')
    assert mixer.locator('.mixerChannel').count() == 16 and mixer.evaluate('e=>e.scrollHeight===e.clientHeight')
    check_port_geometry(page)
    check_mixer_wire_order(page)
    assert hashlib.sha256(index.read_bytes()).hexdigest() == index_hash
    assert not index.with_name("library-scan.lock").exists()
    assert not errors, errors
    print("PASS: adaptive Audio Mixer height, Loom and Strata layouts, grouped routing, Sharingan and v42 recall.", flush=True)


if __name__ == "__main__":
    harness.check_alt_warper_workspace = check_grouped_ports
    harness.main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), False, True, warper_only=True)
