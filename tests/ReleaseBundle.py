"""Exercise the shipped editor and engine offline, without loading a user plug-in index."""
import argparse
import ctypes
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
import zipfile

from playwright.sync_api import sync_playwright
from LibraryWindows import verify_shelf


def check_mirror_header(page):
    page.evaluate("""async()=>{
        const patch=await request('patch');
        patch.mods=[{...modDefaults('lfo'),id:'source',name:'LFO'}];
        patch.mirrors=[{kind:'sharingan',id:'mirror',source:'source',showName:true,
            bounds:{x:100,y:100,width:320,height:288}}];
        state.patch=await request('editPatch',{patch});
        renderPatch();
        if(!document.querySelector('.patchNode[data-node="source"] > .bypass'))throw Error('Routing power missing');
        await activateView('panel');await waitForCanvasPaint();
        const card=document.querySelector('.widget.sharingan[data-control="mirror"]');
        if(!card?.querySelector('.modPanel')||card.querySelector(':scope > .bypass'))throw Error('Mirror header');
        const title=card.querySelector('.widgetTitle'),style=getComputedStyle(title);
        if(title.textContent!=='LFO'||style.paddingLeft!==style.paddingRight)throw Error('Mirror title');
        for(const off of [true,false]){
            panelRenderer.showMirrors({levels:{},bypassed:{source:off}});
            if(card.classList.contains('bypassed')!==off)throw Error('Mirror power feedback');
        }
        await activateView('map');
    }""")
    print("PASS Sharingan header, bypass feedback and Routing switch")


def check_power(page):
    page.evaluate("""async()=>{
        const p=await request('patch');
        p.mods=['gain','lfo','audioMixer'].map(kind=>({...modDefaults(kind),id:kind}));
        const id=appendSurfacePreset(p,surfacePresets.find(c=>c.key==='knob-vertical-uni'),{x:80,y:96});
        state.patch=await request('editPatch',{patch:p});renderPatch();await paintInspector();
        const check=(ok,msg)=>{if(!ok)throw Error(msg);};
        await chooseMappedParameter(id,'gain',300,300);
        const power=document.querySelector('.patchNode[data-node="gain"] .bypass');
        power.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true,cancelable:true,button:0,isPrimary:true}));
        check(document.activeElement.dataset.key==='@enabled','Locate node power');
        document.activeElement.click();await edits;
        check(!modById('gain').bypass&&state.patch.controls[0].maps[0].key==='@enabled','Connect preserves power');
        for(const value of [50,51,100,0]){
            await setLive(state.patch.controls[0],value,()=>{});
            const status=await request('graphStatus');mapRenderer.showActivity(status);
            check(status.bypassed.gain===(value<=50),'Engine threshold');
            check(document.querySelector('.patchNode[data-node="gain"] .bypass').getAttribute('aria-pressed')===String(value<=50),'Routing switch');
        }
        await chooseMappedParameter(null,'audioMixer',300,300,'lfo');
        graphMenu.querySelector('[data-key="@enabled"]').click();await edits;
        const route=state.patch.modRoutes.find(r=>r.to==='audioMixer');
        check(route.key==='@enabled'&&route.depth===1,'Power modulation defaults to full depth');
        const xml=await request('snapshot',{name:'Power'});
        await request('restore',{xml});const saved=await request('patch');
        check(saved.mods[0].bypass&&saved.modRoutes[0].key==='@enabled','Power snapshot');
    }""")
    print("PASS Controller and modulation On/Off, routing feedback and recall")


def check_controller(page):
    page.evaluate("""async()=>{
        const patch=await request('patch');
        patch.mods=[{...modDefaults('filter'),id:'filter',cutoffHz:3456.7,resonance:.37,inputGainDb:6}];
        const id=appendSurfacePreset(patch,surfacePresets.find(c=>c.key==='knob-vertical-uni'),{x:80,y:96});
        state.patch=await request('editPatch',{patch});
        setPanelSelection([id],id);await activateView('panel');renderPatch();await paintInspector();
        await chooseMappedParameter(id,'filter',250,250);
    }""")
    page.locator('.parameterMenu button[data-key="cutoffHz"]').press("Enter")

    def values():
        page.evaluate("edits")
        return page.evaluate("""async()=>{
            const p=await request('patch'),m=p.mods[0];
            return [m.cutoffHz,m.resonance,m.inputGainDb,p.controls[0].maps.length];
        }""")

    def recall():
        page.evaluate("""async()=>{
            const xml=await request('snapshot',{name:'Release acceptance'});
            await request('restore',{xml});state.patch=await request('patch');renderPatch();await paintInspector();
        }""")

    def move(value):
        page.evaluate("v=>setLive(state.patch.controls[0],v,()=>panelRenderer.update())", value)

    def readout(expected):
        page.wait_for_function("""text=>{
            const card=document.querySelector('.widget[data-control="'+state.patch.controls[0].id+'"]');
            return card?.querySelector('output')?.textContent===text &&
                card.querySelector('.faceInput').getAttribute('aria-valuetext')===text;
        }""",arg=expected,timeout=3000)
    assert values() == [3456.7,.37,6,1]
    readout("3.5 kHz")
    recall()
    readout("3.5 kHz")
    assert values() == [3456.7,.37,6,1]
    assert page.locator("#editValue").count() == 0
    move(50)
    assert math.isclose(values()[0],20*1000**.5)
    readout("632.5 Hz")
    page.get_by_role("button", name="Add Target", exact=True).press("Enter")
    target=page.get_by_label("Target Parameter", exact=True)
    for key in ("resonance","inputGainDb","resonance"):
        target.select_option(key)
        assert values()[1:] == [.37,6,2]
    readout("50.0%")
    def field(label, row):
        return page.get_by_label(label+" (%)",exact=True).nth(row)
    for label,row,value in [("Min",0,20),("Min",1,5),("Max",1,45),
                            ("Start",0,100),("End",0,0)]:
        entry=field(label,row)
        entry.fill(str(value))
        entry.press("Tab")
        page.evaluate("edits")
    recall()
    for v,t,r in [(0,.2,.95),(100,1,.55)]:
        move(v)
        a,b,_,_=values()
        assert math.isclose(a,20*1000**t) and math.isclose(b,r), (a,b)
    page.get_by_label("Polarity",exact=True).select_option("bipolar")
    page.evaluate("edits")
    assert float(field("Min",0).input_value()) == -60
    move(0)
    assert math.isclose(values()[0],20*1000**.6)
    readout("0.0%")
    page.evaluate("""async()=>{await commit(p=>{p.controls[0].maps.pop();});}""")
    readout("1.3 kHz")
    page.evaluate("""async()=>{
        await commit(p=>{
            const add=(key,x)=>appendSurfacePreset(p,surfacePresets.find(c=>c.key===key),{x,y:400});
            const group=panelItem(p,add('slider-2',200)),xy=panelItem(p,add('vector-xy',600));
            const map=(key,output=0)=>({node:'filter',key,low:0,high:1,output});
            const [a,b]=group.members.map(id=>panelItem(p,id));
            a.maps=[map('inputGainDb')];b.maps=[map('cutoffHz'),map('resonance')];
            xy.maps=[map('cutoffHz'),map('inputGainDb',1)];
        });
    }""")
    page.wait_for_function("""()=>{
        const bank=[...document.querySelectorAll('.channelCell output')].map(e=>e.textContent);
        const axes=[...document.querySelectorAll('.widget .vectorFields .field')].map(e=>e.dataset.readout);
        return bank[0]==='6 dB'&&bank[1]==='0.0%'&&axes[0]==='1.3 kHz'&&axes[1]==='6 dB';
    }""",timeout=3000)
    page.evaluate("""async()=>{await commit(p=>{
        p.controls.find(c=>c.type==='vector').maps.push({node:'filter',key:'resonance',low:0,high:1,output:0});
    });}""")
    page.wait_for_function("""()=>{
        const axes=[...document.querySelectorAll('.widget .vectorFields .field')].map(e=>e.dataset.readout);
        return axes[0]==='0.0%'&&axes[1]==='6 dB';
    }""",timeout=3000)
    print("PASS Controller units, groups, XY axes, connection, ranges, Bipolar and recall")


def check_mixer_inputs(page):
    page.evaluate("""async()=>{
        await commit(p=>{
            p.mods=['audioMixer','modMixer','gain','lfo','random'].map((kind,i)=>{
                p.positions[kind]={x:1800+300*(i%2),y:1000+300*Math.floor(i/2)};
                return {...modDefaults(kind),id:kind};
            });
            p.links=[{from:'IN',to:'audioMixer',gainDb:-9},{from:'IN',to:'gain'},
                     {from:'gain',to:'audioMixer'},{from:'audioMixer',to:'OUT'}];
            p.modRoutes=[{from:'lfo',to:'modMixer',key:'mix',depth:-.35},
                         {from:'random',to:'modMixer',key:'mix',depth:.6}];
        });
        canvasViews.map.scale=1;mapRenderer.viewport.fit({x:1780,y:980},true);await waitForCanvasPaint();
    }""")
    for kind in ('audioMixer','modMixer'):
        panel=page.locator(f'[data-node="{kind}"]')
        assert panel.locator('.mixerOutput button').count()==0
        rows=panel.locator('.mixerChannel')
        assert rows.count()==2
        for index,action in enumerate(('solo','mute')):
            row=rows.nth(index)
            assert row.evaluate("""row=>{
                const [track,field,unit,s,m]=[...row.children].slice(1).map(el=>el.getBoundingClientRect());
                return track.width>70 && track.right<=field.left && unit.right<=s.left &&
                    s.right<m.left && m.right<=row.getBoundingClientRect().right+1 && s.top===m.top;
            }""")
            button=row.locator(f'[data-switch="{action}"]')
            assert button.get_attribute('aria-pressed')=='false'
            button.dispatch_event("click")
            page.evaluate("edits")
            assert button.get_attribute('aria-pressed')=='true'
    page.evaluate("""async()=>{
        const xml=await request('snapshot',{name:'Mixer switches'});
        await request('restore',{xml});state.patch=await request('patch');renderPatch();
        for(const [routes,target] of [[state.patch.links,'audioMixer'],[state.patch.modRoutes,'modMixer']]){
            const [a,b]=routes.filter(r=>r.to===target);
            if(!a.solo||a.mute||!b.mute||b.solo||(a.gainDb??a.depth)!==(target==='audioMixer'?-9:-.35))
                throw Error('Mixer switches or fader changed during recall');
        }
    }""")
    print("PASS mixer input switches, layout, fader values and snapshot recall")


def check_parameter_reset(page):
    page.evaluate("""async()=>{
        await commit(p=>{
            p.mods=[{...modDefaults('lfo'),id:'reset-clock',rate:8},
                    {...modDefaults('modMixer'),id:'reset-mixer',outputDepth:-.6}];
            p.modRoutes=[{from:'reset-clock',to:'reset-mixer',key:'mix',depth:.37}];
            p.controls=['knob-vertical-uni','slider-horizontal-uni','slider-vertical-uni'].map((key,i)=>({
                ...surfacePresets.find(c=>c.key===key),id:'reset-'+i,name:key,value:41,maps:[],
                bounds:{x:80+180*i,y:96,width:144,height:160}
            }));
            p.controls.push({id:'reset-xy',type:'vector',name:'XY',vectorMode:'xy',min:-100,max:100,
                value:42,y:-36,maps:[],bounds:{x:80,y:300,width:180,height:180}});
        });
        const dbl=(selector,options={},handled=true)=>{
            const target=document.querySelector(selector);
            if(!target)throw Error('Missing reset control '+selector);
            const e=new MouseEvent('dblclick',{bubbles:true,cancelable:true,button:0,detail:2,...options});
            if(target.dispatchEvent(e)===handled)throw Error('Unexpected double-click handling '+selector);
        };
        const dial='[data-node="reset-clock"] .modDial .faceInput';
        dbl(dial,{shiftKey:true},false);
        dbl('[data-node="reset-mixer"] .mixerOutput input[type=number]',{},false);
        await edits;
        if(modById('reset-clock').rate!==8||modById('reset-mixer').outputDepth!==-.6)throw Error('Unintended reset');
        dbl(dial);await edits;
        dbl('[data-node="reset-mixer"] .mixerChannel input[type=range]');await edits;
        const output=document.querySelector('[data-node="reset-mixer"] .mixerOutput input[type=range]');
        const init={bubbles:true,cancelable:true,isPrimary:true,pointerId:7,pointerType:'mouse',button:0};
        output.dispatchEvent(new PointerEvent('pointerdown',{...init,buttons:1,ctrlKey:true}));
        output.dispatchEvent(new PointerEvent('pointerup',init));
        output.dispatchEvent(new PointerEvent('click',{...init,detail:1}));
        await edits;
        if(modById('reset-clock').rate!==1||state.patch.modRoutes[0].depth!==1||
            modById('reset-mixer').outputDepth!==1)throw Error('Incorrect factory default');
        await activateView('panel');await waitForCanvasPaint();
        for(let i=0;i<3;i++)dbl('[data-control="reset-'+i+'"] .faceInput');
        dbl('[data-control="reset-xy"] .vectorGrid');
        const stored=await request('patch');
        if(stored.controls.length!==4||stored.controls.some(c=>c.value!==0)||stored.controls[3].y!==0)throw Error('Panel reset');
        await activateView('map');
    }""")
    print("PASS double-click and Ctrl reset, factory defaults, number editing and both fader orientations")


def check_parameter_picker(page):
    page.evaluate("""async()=>{
        const patch=await request('patch');
        patch.mods=[{...modDefaults('filter'),id:'filter',cutoffHz:3456.7,resonance:.37},
                    {...modDefaults('lfo'),id:'lfo'}];
        const id=appendSurfacePreset(patch,surfacePresets.find(c=>c.key==='knob-vertical-uni'),{x:80,y:96});
        state.patch=await request('editPatch',{patch});
        renderPatch();await paintInspector();
        const assert=(ok,msg)=>{if(!ok)throw Error(msg);};
        const dial=document.querySelector('[data-node="filter"] [data-param="cutoffHz"]').closest('.modDial').querySelector('.faceInput');
        const tap=()=>dial.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true,cancelable:true,button:0,isPrimary:true}));
        await chooseMappedParameter(id,'filter',300,300);
        assert(!tap()&&document.activeElement.dataset.key==='cutoffHz','Locate clicked built-in dial');
        const style=getComputedStyle(document.activeElement);
        assert(style.outlineStyle==='none'&&style.boxShadow==='none'&&style.borderTopWidth==='0px','No frame on located parameter');
        assert(!state.patch.controls[0].maps.length&&modById('filter').cutoffHz===3456.7,'Locating should not bind or change the dial');
        document.activeElement.click();await edits;
        assert(state.patch.controls[0].maps[0].key==='cutoffHz','Explicit confirmation');
        await chooseMappedParameter(id,'filter',300,300);tap();
        assert(graphMenu.querySelector('.locatedParameter:disabled'),'Mapped row remains unavailable');
        closeGraphMenu();
        await chooseMappedParameter(null,'filter',300,300,'lfo');tap();
        assert(document.activeElement.dataset.key==='cutoffHz','Modulation picker');
        document.activeElement.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true,cancelable:true}));
        assert(!graphMenu&&!state.patch.modRoutes?.length,'Escape cancels the mapping');

        const previous=request,chain=state.chain;
        let token;
        try{
            state.chain=[{id:'qa-plugin',name:'QA plug-in'}];
            request=async(cmd,args)=>{
                if(cmd!=='parameters')return previous(cmd,args);
                token=args.parameterWatch;
                return [{key:'global',name:'Bypass',globalBypass:true},{key:'band',name:'Band 1 Bypass'},
                    ...Array.from({length:2400},(_,i)=>({key:'id:'+i,name:'Gain '+(i%10)}))];
            };
            for(const mod of [false,true]){
                await chooseMappedParameter(mod?null:id,'qa-plugin',300,300,mod?'lfo':null);
                const has=key=>graphMenu.querySelector('[data-key="'+key+'"]');
                assert(has('@enabled')&&!has('global')&&has('band'),'Only hide the declared global bypass');
                closeGraphMenu();
            }
            await chooseMappedParameter(id,'qa-plugin',300,300);
            const menu=graphMenu,search=menu.querySelector('input'),list=menu.querySelector('.parameterChoices');
            assert(list.querySelector('[data-key="@enabled"]'),'Host power is independent of plug-in parameters');
            assert(token&&list.querySelectorAll('[data-key]').length===80,'Initial page');
            search.value='not found';search.dispatchEvent(new Event('input'));
            window.dispatchEvent(new Event('blur'));
            followParameterGesture({node:'unrelated',token,key:'id:2105'});
            followParameterGesture({node:'qa-plugin',token:'previous',key:'id:2105'});
            assert(graphMenu===menu&&!list.querySelector('.locatedParameter'),'Ignore other plug-ins and stale gestures');
            const mockRequest=request;
            request=async(cmd,args)=>cmd==='canvasEditorStatus'
                ?{parameterTouch:{node:'qa-plugin',token,key:'id:2105'},sizes:{},floating:[],changed:[]}
                :mockRequest(cmd,args);
            await syncCanvasEditors(true);
            const hit=list.querySelector('.locatedParameter'),r=hit.getBoundingClientRect(),box=list.getBoundingClientRect();
            assert(hit.dataset.key==='id:2105'&&document.activeElement===hit&&r.top>=box.top&&r.bottom<=box.bottom&&
                list.querySelectorAll('[data-key]').length<=80&&!search.value,'Reveal deep item by stable key');
            followParameterGesture({node:'qa-plugin',token,key:'id:4'});
            assert(document.activeElement.dataset.key==='id:4','Jump back to earlier parameters');
            document.body.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true,button:0}));
            assert(!graphMenu,'Outside click dismisses picker');
        }finally{request=previous;state.chain=chain;closeGraphMenu();}
    }""")
    print("PASS built-in and plug-in parameter location, 2400 rows, disabled mappings, confirmation and cancellation")


def check_button_readouts(page):
    page.evaluate("""async()=>{
        await activateView('panel');
        const patch=await request('patch');
        const add=(key,x)=>appendSurfacePreset(patch,surfacePresets.find(p=>p.key===key),{x,y:96});
        const toggle=add('button-toggle',80),trigger=add('button-trigger',260),bank=add('button-2',440);
        Object.assign(patch.controls[0],{min:12,max:83,value:12});
        state.patch=await request('editPatch',{patch});
        const select=async id=>{setPanelSelection([id],id);renderPatch();await paintInspector();};
        const card=id=>document.querySelector('.widget[data-control="'+id+'"]');
        const show=()=>[...document.querySelectorAll('#params .autoName')].find(l=>l.textContent==='Show Value')?.querySelector('input');
        const check=(ok,msg)=>{if(!ok)throw Error(msg);};
        await select(toggle);
        check(show().checked&&card(toggle).querySelector('output').textContent==='Off','Default toggle readout');
        const hasWell=output=>getComputedStyle(output).backgroundColor!=='rgba(0, 0, 0, 0)'&&
            parseFloat(getComputedStyle(output).borderRadius)>0;
        check(hasWell(card(toggle).querySelector('output')),'Toggle readout has a rounded background');
        const current=$('editValue');
        current.value='on';current.dispatchEvent(new Event('change'));await edits;
        check(card(toggle).querySelector('output').textContent==='On'&&panelItem(state.patch,toggle).value===83,'On uses custom endpoint');
        show().click();await edits;
        check(!card(toggle).querySelector('output')&&panelItem(state.patch,toggle).value===83,'Hiding preserves state');
        await select(trigger);
        check(!show()&&!$('editValue')&&!card(trigger).querySelector('output'),'Trigger omits readout and current value');
        const face=card(trigger).querySelector('.faceInput');
        for(const [type,expected] of [['keydown',100],['keyup',0]]){
            face.dispatchEvent(new KeyboardEvent(type,{key:'Enter',bubbles:true,cancelable:true}));
            check(panelItem(state.patch,trigger).value===expected,'Momentary trigger action');
        }
        await select(bank);
        show().click();await edits;
        check(card(bank).querySelectorAll('output').length===1&&hasWell(card(bank).querySelector('output')),'Group visibility is per button');
        const xml=await request('snapshot',{name:'Button labels'});
        await request('restore',{xml});state.patch=await request('patch');await select(toggle);
        check(!show().checked&&!card(toggle).querySelector('output')&&$('editValue').value==='on','Recall hidden toggle');
        show().click();await edits;
        check(card(toggle).querySelector('output').textContent==='On','Restore the state label');
        card(toggle).querySelector('.faceInput').click();
        check(card(toggle).querySelector('output').textContent==='Off'&&$('editValue').value==='off','Live Off label');
        await activateView('map');
    }""")
    print("PASS toggle Off/On, per-button visibility, trigger press/release and snapshot recall")


def check_editor(browser, ui, command):
    page=browser.new_page(viewport={"width":1550,"height":1000})
    errors=[]
    page.on("pageerror",lambda error:errors.append(str(error)))
    page.expose_function("engine",command)
    page.add_init_script("""window.chrome??={};window.chrome.webview={
        addEventListener(type,handler){if(type==='message')window.receive=handler},postMessage(){}};""")
    def serve(route):
        url=route.request.url
        if not url.startswith("http://localhost/"):
            return route.abort()
        file=(ui/url.split("localhost/",1)[1]).resolve()
        if not file.is_relative_to(ui) or not file.is_file():
            return route.abort()
        route.fulfill(path=file)
    page.route("**/*",serve)
    page.goto("http://localhost/index.html")
    page.evaluate("""async()=>{
        request=(cmd,args={})=>['editPatch','patch','controlValue','parameters','restore','snapshot','graphStatus','panelMeters'].includes(cmd)
            ?engine({cmd,...args}):Promise.resolve(null);
        const theme=await (await fetch('theme.json')).json();
        receive({data:{theme:theme.dark,palette:'dark',toolbar:theme.toolbar}});
        builtinControlCatalog=await request('parameters',{builtinCatalog:true});
        state.patch=await request('patch');
        state.modules=['A','B','C','D'].map(id=>({Path:'QA Format '+id+'.vst3',Vendor:'QA',Category:'QA'}));
        view='map';renderPatch();renderLibrary();await paintInspector();
    }""")
    if page.locator("#library").evaluate("el=>!el.classList.contains('open')"):
        page.evaluate("$('library').classList.add('open')")
    toggle=page.locator("#nodePanels")
    initial=page.evaluate("state.patch")
    for i,expected in enumerate(["true","false","true"]):
        assert toggle.get_attribute("aria-pressed")==expected
        assert page.locator("#nodePanelLabel").inner_text()=="VST Window"
        if i<2:
            toggle.press("Enter")
    print("PASS VST Window label in both states")
    verify_shelf(page)
    def reset():
        page.evaluate("""async patch=>{
            await edits;state.patch=await request('editPatch',{patch});
            resetGraph();resetSurfaceCanvas();view='map';renderPatch();await paintInspector();
        }""",initial)
    reset()
    check_button_readouts(page)
    reset()
    check_parameter_picker(page)
    reset()
    check_parameter_reset(page)
    reset()
    check_mixer_inputs(page)
    reset()
    check_mirror_header(page)
    reset()
    check_power(page)
    reset()
    check_controller(page)
    reset()
    count=page.evaluate(Path(__file__).with_name("BuiltinParameterPanels.js").read_text(encoding="utf-8"))
    assert count>=52
    print(f"PASS {count} node panels and inspectors")
    page.close()
    assert not errors, errors


def run(bundle, probe):
    if probe:
        # The named tests instantiate only the supplied effect/instrument by class ID.
        binary=bundle/"Contents/x86_64-win/RigLoom.vst3"
        with tempfile.TemporaryDirectory() as profile:
            env=dict(os.environ,APPDATA=profile,LOCALAPPDATA=profile)
            for suite in ("--beat-grid", "--phase-dispersion", "--patch-modules", "--osc",
                          "--macro-oscillator", "--operator", "--routing-delete"):
                subprocess.run([probe,suite,binary],env=env,check=True,timeout=180)

    resources=bundle/"Contents/Resources"
    editor=resources/"Editor"
    dll=ctypes.CDLL(str(editor/"SnapshotEngine.dll"))
    dll.studio_open.restype=ctypes.c_void_p
    dll.studio_command.argtypes=[ctypes.c_void_p,ctypes.c_char_p]
    dll.studio_command.restype=ctypes.c_char_p
    dll.studio_close.argtypes=[ctypes.c_void_p]
    with sync_playwright() as pw:
        browser=pw.chromium.launch(headless=True,executable_path=os.getenv("RIGLOOM_CHROMIUM"))
        session=dll.studio_open()
        assert session
        def command(data):
            assert data["cmd"] in {"editPatch","editModRoute","patch","controlValue","parameters","restore","snapshot","graphStatus","panelMeters"}
            response=json.loads(dll.studio_command(session,json.dumps(data,ensure_ascii=False).encode()))
            if not response["ok"]:
                raise RuntimeError(response["error"])
            return response["data"]
        try:
            check_editor(browser,editor/"ui",command)
            presets=sorted((resources/"Factory").rglob("*.vspst"))
            assert len(presets)>=44
            rows=0
            for preset in presets:
                with zipfile.ZipFile(preset) as archive:
                    xml=archive.read("chain.xml").decode("utf-8-sig")
                root=ET.fromstring(xml)
                if root.find(".//Effect") is not None:
                    raise RuntimeError(f"External effect in Factory preset {preset.name}")
                bank=json.loads(root.attrib["rigLoomSnapshots"])["rows"]
                assert bank
                command({"cmd":"restore","xml":xml})
                assert command({"cmd":"patch"})["controls"]
                rows+=len(bank)
            print(f"PASS {len(presets)} Factory chains restored with {rows} stored snapshots")
        finally:
            dll.studio_close(session)
            browser.close()

    if probe:
        # Start the editor from the extracted bundle on a private desktop with a seeded index.
        tests = Path(__file__).resolve().parent
        for script, options in (
            ("EditModeWindows.py", ("--graphite-only",)),
            ("EditModeWindows.py", ("--osc-only", "--check-theme")),
            ("EditModeWindows.py", ("--history-only", "--check-theme")),
            ("EditModeWindows.py", ("--transport-only", "--check-theme")),
            ("AssetDropWindows.py", ()),
            ("GroupedPortsWindows.py", ()),
            ("LibraryWindows.py", ()),
            ("SharedModulationPortsWindows.py", ()),
            ("ModulationHandlesWindows.py", ()),
            ("TextureEffectsWindows.py", ()),
            ("ClassicEffectsWindows.py", ()),
            ("LimiterWindows.py", ()),
        ):
            subprocess.run([sys.executable, "-B", tests/script, probe, bundle, *options], check=True, timeout=120)


if __name__=="__main__":
    if not __debug__:
        raise RuntimeError("Release checks require Python assertions")
    args=argparse.ArgumentParser()
    args.add_argument("bundle",type=Path)
    args.add_argument("--probe",type=Path)
    options=args.parse_args()
    run(options.bundle.resolve(),options.probe.resolve() if options.probe else None)
