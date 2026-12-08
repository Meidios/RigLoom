"""Exercise modulation editing through the VST3 editor on an isolated desktop."""

from pathlib import Path
from statistics import median
import json
import os
import shutil
import sys
import xml.etree.ElementTree as ET
import zipfile

import EditModeWindows as harness


def verify(page, work):
    page.evaluate("""async () => {
        await commit(p=>{
            p.mods=[
                {...modDefaults('filter'),id:'filter'},
                {...modDefaults('scanner'),id:'scanner',scan:.4},
                {...modDefaults('lfo'),id:'lfo-a',name:'LFO A',phase:.2,rate:1.5},
                {...modDefaults('lfo'),id:'lfo-b',name:'LFO B',bipolar:false},
                {...modDefaults('modMixer'),id:'mod-mixer'},
                ...Array.from({length:48},(_,i)=>({...modDefaults('bandSplit'),id:'bands-'+i,
                    cuts:[40,80,160,320,640,1280,2560,5120]}))];
            p.positions={filter:{x:30,y:30},scanner:{x:370,y:40},
                'mod-mixer':{x:30,y:680},
                'lfo-a':{x:30,y:350},'lfo-b':{x:300,y:350},OUT:{x:760,y:80},IN:{x:-160,y:60}};
            for(let i=0;i<48;i++)p.positions['bands-'+i]={x:1000+i%8*250,y:40+Math.floor(i/8)*500};
            p.links=[{from:'IN',to:'filter'},{from:'filter',to:'scanner'},{from:'scanner',to:'OUT'},
                ...Array.from({length:48},(_,i)=>[{from:'IN',to:'bands-'+i},
                    {from:'bands-'+i,to:'OUT',fromPort:i%9}]).flat()];
            p.modRoutes=[
                {from:'lfo-a',to:'filter',key:'cutoffHz',label:'Cutoff',depth:.2},
                {from:'lfo-b',to:'filter',key:'cutoffHz',label:'Cutoff',depth:.1},
                {from:'lfo-a',to:'scanner',key:'scanCv',label:'Scan CV',depth:.15},
                {from:'lfo-a',to:'mod-mixer',key:'outputDepth',label:'Output',depth:.15}];
        });
        selectNodes(['filter'],'filter');await renderParams();
        canvasViews.map.scale=1;mapRenderer.viewport.fit({x:0,y:0},true);
        window.handleTimings=[];
        const send=request;
        request=async (cmd,args,files)=>{
            const before=performance.now(),result=await send(cmd,args,files);
            if(cmd==='editModRoute')handleTimings.push(performance.now()-before);
            return result;
        };
    }""")
    knob = page.locator('[data-node=filter] .modDial:has([data-param=cutoffHz]) .modulationHandle')
    scanner = page.locator('[data-node=scanner] .scannerFader .modulationHandle')
    assert knob.count() == scanner.count() == 1
    assert page.locator('[data-node=filter] .modulationHandle').count() == 1
    index = work/'local'/'Snapshot Tool'/'library-index-v1.json'
    initial_index = index.read_bytes()
    cdp = page.context.new_cdp_session(page)

    def mouse(kind, x, y, alt=False):
        args = dict(type=kind, button='left', x=x, y=y, modifiers=1 if alt else 0,
                    buttons=0 if kind == 'mouseReleased' else 1, clickCount=1)
        cdp.send('Input.dispatchMouseEvent', args)

    def center(target):
        box = target.bounding_box()
        assert box, 'Missing modulation handle'
        x, y = box['x']+box['width']/2, box['y']+box['height']/2
        assert page.evaluate("([x,y])=>!!document.elementFromPoint(x,y)?.closest('.modulationHandle')", [x,y])
        return x, y

    def click(target, alt=False):
        x, y = center(target)
        mouse('mousePressed', x, y, alt)
        mouse('mouseReleased', x, y, alt)
        page.evaluate('()=>edits')

    def route(index):
        return page.evaluate('i=>state.patch.modRoutes[i]', index)

    def history(mode):
        page.evaluate('mode=>replayHistory(mode)', mode)

    audio = work/'band-monitor'
    try:
        audio.touch()
        harness.wait_until(lambda: page.evaluate("async()=>Boolean((await request('graphStatus')).rendered)"))
        for theme, zoom in [('dark', 1), ('graphite', .8)]:
            harness.preview_palette(page, theme)
            page.evaluate('scale=>{canvasViews.map.scale=scale;mapRenderer.viewport.fit({x:0,y:0},true);}', zoom)
            if 'LFO B' in knob.get_attribute('aria-label'):
                click(knob)
                page.get_by_role('menuitemradio', name='LFO A', exact=False).press('Enter')
            before = route(0)
            base = page.locator('[data-node=filter] input[data-param=cutoffHz]').input_value()
            page.evaluate("window.originalHandle=document.querySelector('[data-node=filter] .modulationHandle');"
                          "window.originalCable=document.querySelector('.cableHit[data-from=lfo-a][data-to=filter]');"
                          "window.originalPath=originalCable.getAttribute('d');")
            assert knob.get_attribute('data-polarity') in ('bipolar', 'unipolar')
            assert knob.evaluate("e=>getComputedStyle(e).boxShadow==='none'") == (theme == 'graphite')
            if output := os.environ.get('RIGLOOM_HANDLE_PREVIEWS'):
                page.locator('[data-node=filter]').screenshot(path=str(Path(output)/f'route-handle-{theme}.png'))
            x, y = center(knob)
            mouse('mousePressed', x, y)
            for step in range(1, 13):
                mouse('mouseMoved', x, y-2*step*zoom)
                page.evaluate('()=>new Promise(requestAnimationFrame)')
            harness.wait_until(lambda: route(0)['depth'] > before['depth']+.05)
            assert knob.evaluate("e=>!e.nextElementSibling.hidden")
            mouse('mouseReleased', x, y-24*zoom)
            page.evaluate('()=>edits')
            assert abs(route(0)['depth']-(before['depth']+.24)) < .015
            assert page.locator('[data-node=filter] input[data-param=cutoffHz]').input_value() == base
            assert page.evaluate("originalHandle.isConnected && originalCable.isConnected && originalCable.getAttribute('d')===originalPath")
            assert abs(float(page.locator('[data-mapping] input[aria-label="Depth (%)"]').first.input_value())/100-route(0)['depth']) < .001
            after = route(0)
            history('undo')
            assert route(0) == before
            history('redo')
            assert route(0) == after

            click(knob)
            menu = page.get_by_role('menu', name='Modulation Source')
            assert menu.get_by_role('menuitemradio', name='LFO A', exact=False).get_attribute('aria-checked') == 'true'
            menu.get_by_role('menuitemradio', name='LFO B', exact=False).press('Enter')
            b = route(1)
            click(knob, alt=True)
            assert 'LFO B' in knob.get_attribute('aria-label')
            assert route(0) == after and route(1).get('polarity') == ('unipolar' if b.get('polarity') == 'bipolar' else 'bipolar')
            assert route(1)['depth'] == b['depth']
            click(scanner, alt=True)
            assert route(2).get('polarity') == ('unipolar' if theme == 'dark' else 'bipolar')
            x, y = center(scanner)
            mouse('mousePressed', x, y)
            mouse('mouseMoved', x, y-10*zoom)
            mouse('mouseReleased', x, y-10*zoom)
            page.evaluate('()=>edits')
            assert abs(route(2)['depth']-.25) < .015
            assert page.locator('[data-node=scanner] .scannerReadout').input_value() == '40.0'
            history('undo')
            assert route(2)['depth'] == .15

            page.evaluate("mapRenderer.viewport.fit({x:0,y:630},true)")
            horizontal = page.locator('[data-node=mod-mixer] .levelFaderTrack .modulationHandle')
            x, y = center(horizontal)
            mouse('mousePressed', x, y)
            mouse('mouseMoved', x, y+8*zoom)
            mouse('mouseReleased', x, y+8*zoom)
            page.evaluate('()=>edits')
            assert abs(route(3)['depth']-.07) < .015
            history('undo')
            assert route(3)['depth'] == .15

        page.evaluate("async()=>{selectNodes(['filter'],'filter');await renderParams();}")
        side = page.locator('[data-mapping] select[aria-label="Mapping Polarity · LFO A"]')
        side.select_option('unipolar')
        page.evaluate('()=>edits')
        assert route(0)['polarity'] == 'unipolar' and route(2)['polarity'] == 'bipolar'
        side.select_option('')
        page.evaluate('()=>edits')
        assert 'polarity' not in route(0)
        depth = page.locator('[data-mapping] input[aria-label="Depth (%)"]').first
        depth.fill('-23.5')
        depth.press('Enter')
        page.evaluate('()=>edits')
        assert abs(route(0)['depth']+.235) < 1e-9
        saved = [route(i) for i in range(4)]
        audio.unlink()
        page.evaluate("()=>$('save').click()")
        harness.wait_until(lambda: page.evaluate("!$('saveMenuButton').disabled && !state.dirty"))
        with zipfile.ZipFile(work/'portable.vspst') as archive:
            chain = ET.fromstring(archive.read('chain.xml'))
            assert chain.attrib['version'] == '55'
            assert json.loads(chain.find('Patch').text)['modRoutes'] == saved
        shutil.copy2(work/'portable.vspst', work/'presets'/'Modulation Handles QA.vspst')
        harness.start_preset_draft(page, work)
        marker = work/'preset-action.txt'
        marker.write_text('Modulation Handles QA', encoding='utf-8')
        page.evaluate("()=>$('open').click()")
        harness.wait_until(lambda: not marker.exists() and page.evaluate("!$('open').disabled && !!modById('filter')"))
        assert [route(i) for i in range(4)] == saved
        assert index.read_bytes() == initial_index and not index.with_name('library-scan.lock').exists()

        timings = sorted(page.evaluate('handleTimings'))
        assert len(timings) >= 16
        p95 = timings[int(.95*(len(timings)-1))]
        assert median(timings) < 30 and p95 < 100, timings
        print(f'PASS: both themes, 100%/80% zoom, live drag, one undo, source selection, polarity, precise edit and v55 recall. '
              f'{len(timings)} edits with 53 nodes and 99 audio links. '
              f'Median {median(timings):.1f} ms, p95 {p95:.1f} ms.', flush=True)
    finally:
        audio.unlink(missing_ok=True)
        cdp.detach()


if __name__ == '__main__':
    harness.check_alt_warper_workspace = verify
    harness.main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), False, True, warper_only=True)
