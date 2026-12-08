"""Check shared modulation inputs in the isolated editor without system pointer input."""
import json
import shutil
import sys
import zipfile
from pathlib import Path

import EditModeWindows as harness
from EditModeWindows import preview_palette, start_preset_draft, wait_until
from GroupedPortsWindows import check_port_geometry


def check_shared_inputs(page, work):
    wait_until(lambda: (work / 'workspace-ready').exists())
    index = work / 'local' / 'Snapshot Tool' / 'library-index-v1.json'
    initial_index = index.read_bytes()
    page.evaluate("""async()=>{
        await activateView('map');
        await commit(p=>{
            const nodes=[['source','lfo',240,168],['old','lfo',240,480],['gain','gain',560,168],
                ['invert','invert',560,440],['quantizer','quantizer',744,168]];
            p.mods=nodes.map(([id,kind])=>({...modDefaults(kind),id}));
            for(const [id,kind,x,y] of nodes)p.positions[id]={x,y};
            p.links=[{from:'IN',to:'gain'},{from:'gain',to:'quantizer'},{from:'quantizer',to:'OUT'}];
            p.modRoutes=[{from:'old',to:'quantizer',key:'input',depth:-.6,label:'Shaper Input'}];
        });
        camera.scale=.75;mapRenderer.viewport.fit({x:175,y:112},true);
    }""")
    menu = page.get_by_role('dialog', name='Select a Mapping Target', exact=True)

    def drag(target, *, reverse=False, body=False):
        page.evaluate("""async([target,reverse,body])=>{
            const output=document.querySelector('[data-node="source"] .port.output[data-port=value]');
            const node=document.querySelector('[data-node="'+target+'"]');
            const input=node.querySelector('.port.input[data-port=target]');
            const [start,end]=reverse?[input,output]:[output,body?node.querySelector('.nodeTitle'):input];
            const capture=start.setPointerCapture;
            const send=(type,el)=>{
                const r=el.getBoundingClientRect();
                start.dispatchEvent(new PointerEvent(type,{pointerId:46,isPrimary:true,bubbles:true,button:0,
                    buttons:type==='pointerup'?0:1,clientX:r.left+r.width/2,clientY:r.top+r.height/2}));
            };
            try{
                start.setPointerCapture=()=>{};send('pointerdown',start);send('pointermove',end);
                if(!(reverse?output:input).classList.contains('wireHover'))throw Error('Wire target was not hit: '+target);
                send('pointerup',end);
            }finally{start.setPointerCapture=capture;}
        }""", [target, reverse, body])
        menu.wait_for(state='visible')

    def choose(key):
        menu.locator(f'button[data-key="{key}"]').press('Enter')
        wait_until(lambda: menu.is_hidden())

    def routes():
        return page.evaluate('state.patch.modRoutes')

    check_port_geometry(page)
    drag('gain')
    assert menu.locator('button[data-key]').evaluate_all('items=>items.map(item=>item.dataset.key)') == ['amplitude', '@enabled']
    menu.get_by_role('searchbox').press('Escape')
    assert all(route['to'] != 'gain' for route in routes())
    drag('gain')
    choose('amplitude')
    wait_until(lambda: any(r['to'] == 'gain' and r['key'] == 'amplitude' and r['depth'] == 1 for r in routes()))
    drag('gain', reverse=True)
    assert menu.locator('button[data-key=amplitude]').is_disabled()
    choose('@enabled')
    wait_until(lambda: len([r for r in routes() if r['to'] == 'gain']) == 2)
    drag('invert')
    choose('input')
    drag('quantizer', body=True)
    choose('stepDb')
    drag('quantizer')
    choose('input')
    wait_until(lambda: sorted((r['key'], r['depth'], r['from']) for r in routes() if r['to'] == 'quantizer') ==
               [('input', 1, 'source'), ('stepDb', .25, 'source')])

    for palette in ('dark', 'graphite'):
        preview_palette(page, palette)
        for scale in (.75, 1):
            page.evaluate('s=>{camera.scale=s;mapRenderer.viewport.fit({x:175,y:112},true);mapRenderer.redraw()}', scale)
            check_port_geometry(page)
    paths = page.locator('.cableHit[data-from=source][data-to=quantizer]')
    assert paths.count() == 2
    assert len(set(paths.evaluate_all("paths=>paths.map(p=>p.getAttribute('d'))"))) == 2

    saved = routes()
    page.evaluate("()=>$('save').click()")
    portable = work / 'portable.vspst'
    wait_until(lambda: portable.exists() and page.evaluate("!state.dirty&&!$('save').disabled"))
    shutil.copy2(portable, work / 'presets' / portable.name)
    with zipfile.ZipFile(portable) as archive:
        name = json.loads(archive.read('preset.json'))['name'] if 'preset.json' in archive.namelist() else portable.stem
    start_preset_draft(page, work)
    (work / 'preset-action.txt').write_text(name, encoding='utf-8')
    page.evaluate("()=>$('open').click()")
    wait_until(lambda: routes() == saved)
    check_port_geometry(page)
    page.evaluate("commit(p=>{p.links=[];p.modRoutes=[]})")
    assert page.evaluate(Path(__file__).with_name('BuiltinParameterPanels.js').read_text(encoding='utf-8')) == 66
    assert index.read_bytes() == initial_index and not index.with_name('library-scan.lock').exists()
    print('PASS: shared modulation inputs, forward and reverse drags, signal replacement, parallel wires, both themes, portable recall and all 66 node panels.', flush=True)


if __name__ == '__main__':
    harness.check_edit_history = check_shared_inputs
    harness.main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), False, True, history_only=True)
