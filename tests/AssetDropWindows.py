"""Exercise external files in the hosted WebView without moving the system cursor."""
import json
import shutil
import sys
import wave
import zipfile
from pathlib import Path

from PIL import Image

import EditModeWindows as harness
from EditModeWindows import preview_palette, start_preset_draft, wait_until


def check_asset_drop(page, work):
    media = work / 'External media'
    media.mkdir()
    first, second = (media / name for name in ('鼓组.wav', 'Second.WAV'))
    for path, frames in ((first, 256), (second, 512)):
        with wave.open(str(path), 'wb') as audio:
            audio.setparams((1, 2, 48000, 0, 'NONE', 'not compressed'))
            audio.writeframes(b'\x00\x08' * frames)
    image = media / 'Grid.jpg'
    Image.new('RGB', (32, 24), (128, 144, 160)).save(image)
    broken = media / 'Broken.wav'
    broken.write_bytes(b'invalid audio')
    index = work / 'local' / 'Snapshot Tool' / 'library-index-v1.json'
    initial_index = index.read_bytes()
    wait_until(lambda: (work / 'workspace-ready').exists())
    page.evaluate("""async()=>{
        await activateView('map');
        const kinds=['sampler','tinySampler','imageScanner','gain'];
        for(const kind of kinds)await addMod(kind);
        await commit(p=>{
            const ids=kinds.map(kind=>p.mods.find(m=>m.kind===kind).id),gain=ids.at(-1);
            ids.forEach((id,i)=>p.positions[id]={x:300+i*350,y:350});
            for(const from of ['IN',...ids.slice(0,-1)])p.links.push({from,to:gain});
            p.links.push({from:gain,to:'OUT'});
        });
        mapRenderer.viewport.fit({x:260,y:310},true);
    }""")

    session = page.context.new_cdp_session(page)

    def drag(selector, files, *, cancel=False):
        target = page.locator(selector)
        point = target.evaluate("""node=>{
            const face=node.querySelector('.nodeTitle')??node;
            face.scrollIntoView({block:'center',inline:'center'});
            const r=face.getBoundingClientRect();
            const x=r.left+r.width/2,y=r.top+Math.min(r.height/2,12);
            const hit=document.elementFromPoint(x,y);
            if(!node.contains(hit))throw Error(JSON.stringify({target:node.dataset.modKind,x,y,hit:hit?.className,view}));
            return {x,y};
        }""")
        payload = {**point, 'data': {'items': [], 'files': list(map(str, files)), 'dragOperationsMask': 1}}
        for event in ('dragEnter', 'dragOver'):
            session.send('Input.dispatchDragEvent', {**payload, 'type': event})
        if target.evaluate('node=>!!node.loadDroppedAsset'):
            wait_until(lambda: 'fileDropActive' in target.get_attribute('class'))
            assert target.evaluate('n=>getComputedStyle(n).outlineColor') == page.evaluate("""()=>
                document.body.dataset.skin==='graphite'?'rgb(194, 254, 12)':'rgb(236, 238, 241)'""")
        else:
            assert not page.locator('.fileDropActive').count()
        if cancel:
            # Leave the node before ending the drag source through CDP.
            outside = page.locator('#title').evaluate('node=>{const r=node.getBoundingClientRect();return {x:r.x+2,y:r.y+2}}')
            session.send('Input.dispatchDragEvent', {**payload, **outside, 'type': 'dragOver'})
            session.send('Input.dispatchDragEvent', {**payload, **outside, 'type': 'dragCancel'})
        else:
            session.send('Input.dispatchDragEvent', {**payload, 'type': 'drop'})
        wait_until(lambda: not page.locator('.fileDropActive').count())

    def asset(kind):
        return page.evaluate("""kind=>{
            const m=state.patch.mods?.find(m=>m.kind===kind);return m?.sample??m?.image??null;
        }""", kind)

    sampler = '.patchNode[data-mod-kind=sampler]'
    tiny = '.patchNode[data-mod-kind=tinySampler]'
    scanner = '.patchNode[data-mod-kind=imageScanner]'
    preview_palette(page, 'dark')
    drag(sampler, [first], cancel=True)
    assert asset('sampler') is None
    drag(sampler, [first])
    wait_until(lambda: (asset('sampler') or {}).get('name') == first.name)
    assert asset('sampler')['frames'] == 256
    preview_palette(page, 'graphite')
    drag(tiny, [second])
    wait_until(lambda: (asset('tinySampler') or {}).get('name') == second.name)
    drag(scanner, [image])
    wait_until(lambda: (asset('imageScanner') or {}).get('name') == image.name)
    assert (asset('imageScanner')['width'], asset('imageScanner')['height']) == (32, 24)
    drag('.patchNode[data-mod-kind=gain]', [first])
    drag(scanner, [first])
    wait_until(lambda: 'Drop a PNG or JPEG image.' in page.locator('#notice').inner_text())
    drag(sampler, [first, second])
    wait_until(lambda: 'Drop one file at a time.' in page.locator('#notice').inner_text())
    drag(sampler, [broken])
    wait_until(lambda: 'readable mono or stereo audio file' in page.locator('#notice').inner_text())
    assert asset('sampler')['name'] == first.name and asset('imageScanner')['name'] == image.name
    page.evaluate("""async()=>{
        const tile=document.querySelector('.modTile[data-kind=trigger]'),frame=document.querySelector('.graphFrame');
        const dataTransfer=new DataTransfer(),r=$('chain').getBoundingClientRect();
        const options={dataTransfer,bubbles:true,cancelable:true,clientX:r.left+60,clientY:r.top+60};
        tile.dispatchEvent(new DragEvent('dragstart',options));
        if(frame.dispatchEvent(new DragEvent('dragover',options)))throw Error('Internal drag was rejected');
        frame.dispatchEvent(new DragEvent('drop',options));
    }""")
    wait_until(lambda: page.evaluate("state.patch.mods.some(m=>m.kind==='trigger')"))

    page.evaluate("""async()=>{
        const sampler=state.patch.mods.find(m=>m.kind==='sampler');
        await addSurfacePreset(sharinganPreset,undefined,[sampler.id]);await activateView('panel');
        panelRenderer.viewport.fit();
    }""")
    drag('.sharingan', [second])
    wait_until(lambda: asset('sampler')['name'] == second.name)
    page.evaluate("replayHistory('undo')")
    assert asset('sampler')['name'] == first.name
    page.evaluate("replayHistory('redo')")
    assert asset('sampler')['name'] == second.name

    kinds = ('sampler', 'tinySampler', 'imageScanner')
    saved = [asset(kind) for kind in kinds]
    page.evaluate("()=>$('save').click()")
    portable = work / 'portable.vspst'
    def saved_snapshot():
        review = page.locator('#exportReview[open]')
        assert not review.count(), review.inner_text()
        return portable.exists() and page.evaluate("!state.dirty && !$('save').disabled")

    wait_until(saved_snapshot)
    media.rename(work / 'Moved media')
    shutil.copy2(portable, work / 'presets' / portable.name)
    with zipfile.ZipFile(portable) as archive:
        title = json.loads(archive.read('preset.json'))['name'] if 'preset.json' in archive.namelist() else portable.stem
    start_preset_draft(page, work)
    assert all(asset(kind) is None for kind in kinds)
    (work / 'preset-action.txt').write_text(title, encoding='utf-8')
    page.evaluate("()=>$('open').click()")
    wait_until(lambda: all(asset(kind) for kind in kinds))
    assert [asset(kind) for kind in kinds] == saved
    assert index.read_bytes() == initial_index and not index.with_name('library-scan.lock').exists()
    session.detach()
    print('PASS: hosted file drops, both themes, all three nodes, Sharingan, rejected files, undo/redo and portable recall.', flush=True)


if __name__ == '__main__':
    harness.check_edit_history = check_asset_drop
    harness.main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), False, True, history_only=True)
