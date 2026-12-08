"""Exercise a real embedded WebView on a private Windows desktop. Requires pywin32 and Playwright."""
import ctypes
import os
import shutil
import subprocess
import sys
import tempfile
import time
import uuid
import json
import zipfile
import xml.etree.ElementTree as ET
from pathlib import Path

import win32con
import win32event
import win32job
import win32gui
import win32process
import win32service
from playwright.sync_api import Error, expect, sync_playwright


def wait_until(probe, timeout=35):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = probe()
        if result:
            return result
        time.sleep(0.1)
    raise TimeoutError(probe.__name__)


def start_preset_draft(page, work):
    button = page.get_by_role("button", name="Presets", exact=True)
    button.evaluate("button => button.click()")
    marker = work / "preset-action.txt"
    marker.write_text("new-draft", encoding="utf-8")
    wait_until(lambda: not marker.exists() and button.is_enabled())


def check_favorite_star(page, gold):
    page.evaluate("""() => { $('search').value='QA Format Compressor'; $('search').oninput(); }""")
    star = page.locator('.moduleRow .moduleStar')
    assert star.count() == 1
    for pressed in (True, False):
        star.evaluate("button => button.click()")
        wait_until(lambda: star.get_attribute('aria-pressed') == str(pressed).lower())
        style = star.evaluate("""async button => {
            const face = getComputedStyle(button), icon = getComputedStyle(button.querySelector('i'));
            const image = new Image();
            image.src = icon.maskImage.slice(4,-1).replaceAll('"','');
            await image.decode();
            const ctx = document.createElement('canvas').getContext('2d');
            ctx.drawImage(image,0,0,24,24);
            return [icon.backgroundColor, ctx.getImageData(12,12,1,1).data[3],
                    face.backgroundColor, face.borderTopStyle, face.outlineStyle, face.boxShadow];
        }""")
        if pressed:
            assert style == [gold, 255, 'rgba(0, 0, 0, 0)', 'none', 'none', 'none'], style
        else:
            assert style[0] != gold and style[1] == 0, style
    page.evaluate("""() => { $('search').value=''; $('search').oninput(); }""")


def preview_palette(page, palette):
    page.evaluate("""async name=>{
        const palettes=(await (await fetch('./theme.json')).json());
        applyWorkspaceTheme(palettes[name],name,palettes.toolbar);
    }""", palette)


def check_module_shelf_art(page, theme):
    search = page.locator('#search')
    previous = search.input_value()
    cdp = page.context.new_cdp_session(page)
    try:
        cdp.send('Emulation.setDeviceMetricsOverride', dict(width=1360,height=1050,deviceScaleFactor=1,mobile=False))
        search.fill('Built-in Modules')
        tiles = page.locator('.modTile:has(.shelfPreview)')
        sprite_kinds, shaper_kinds, expected_references = page.evaluate("""()=>{
            const entries=Object.entries(modKinds).filter(([,spec])=>!spec.legacy);
            const sprites=entries.filter(([kind,spec])=>kind==='midi'||spec.audio||spec.mixer||patchModuleSpec(kind));
            return [sprites.map(([kind])=>kind).sort(),
                    entries.filter(([,spec])=>spec.group==='Shaper').map(([kind])=>kind).sort(),
                    sprites.map(([kind,spec])=>[kind,'icons/module-previews.svg#'+(spec.preview??kind)]).sort()];
        }""")
        kinds = tiles.evaluate_all("items=>items.map(tile=>tile.dataset.kind).sort()")
        assert kinds == sorted(sprite_kinds + shaper_kinds), kinds
        symbols = tiles.locator('.shelfPreview use')
        references = symbols.evaluate_all("""nodes=>nodes.map(n=>[
            n.closest('.modTile').dataset.kind,n.getAttribute('href')]).sort()""")
        assert references == expected_references, references
        # External symbols only acquire bounds after the packaged sprite loads.
        wait_until(lambda: symbols.evaluate_all(
            "nodes => nodes.every(n => n.getBBox().width>=40 && n.getBBox().height>12)"))
        shapers = tiles.locator('.shaperPreview')
        assert shapers.evaluate_all("nodes=>nodes.map(n=>n.closest('.modTile').dataset.kind).sort()") == shaper_kinds
        shapes = shapers.locator('.traceLine').evaluate_all("""lines => lines.map(line => {
            const length=line.getTotalLength();
            return Array.from({length:17},(_,i)=>{
                const p=line.getPointAtLength(i*length/16);
                return Math.round(p.y-(29-26*(p.x-2)/102));
            });
        })""")
        preview = os.environ.get('RIGLOOM_SHELF_PREVIEW_' + theme.upper())
        if preview:
            clip = page.evaluate("""() => {
                const first=[...document.querySelectorAll('.builtins h3')].find(h=>h.textContent==='Shaper');
                first.scrollIntoView({block:'start'});
                const a=first.getBoundingClientRect(),b=document.querySelector('.builtins').getBoundingClientRect();
                return {x:b.left,y:a.top-2,width:b.width,height:b.bottom-a.top+2};
            }""")
            page.screenshot(path=preview,clip=clip)
        assert len(shapes) == len(shaper_kinds) == len(set(map(tuple, shapes))), shapes
        assert all(max(map(abs,s)) >= 2 for s in shapes), shapes
        assert tiles.evaluate_all("""items => items.every(b=>{
            const drag=new DataTransfer();b.dispatchEvent(new DragEvent('dragstart',{dataTransfer:drag}));
            b.dispatchEvent(new DragEvent('dragend'));
            return drag.getData(modDragType)===b.dataset.kind && b.getAttribute('aria-label').includes(b.textContent);
        })""")
    finally:
        search.fill(previous)
        cdp.send('Emulation.clearDeviceMetricsOverride')
        cdp.detach()
    print(f'PASS: {theme} shelf, {len(sprite_kinds)} sprite icons and {len(shaper_kinds)} distinct Shaper previews.', flush=True)


def check_panel_shelf_previews(page, theme):
    page.evaluate("async()=>{await activateView('panel');$('library').classList.add('open')}")
    try:
        group = page.locator('.presetGroup:has([data-preset="vector-xy"])')
        tiles = group.locator('.presetTile')
        assert tiles.count() == 3
        for i, channels in enumerate(([], ['NW','NE','SE','SW'], ['NW','N','NE','E','SE','S','SW','W'])):
            size, anchors, positions, axes = tiles.nth(i).evaluate("""tile => {
                const plane=tile.querySelector('.vectorPlane'), marks=[...plane.querySelectorAll('.vectorAnchor')];
                const r=plane.getBoundingClientRect();
                return [Math.min(r.width,r.height), marks.map(m=>m.title),
                        marks.map(m=>[m.offsetLeft,m.offsetTop]), [...plane.querySelectorAll('.vectorAxisLabel')].map(m=>m.textContent)];
            }""")
            minimum = 28 if theme == 'graphite' else 35
            assert size >= minimum and anchors == channels and len(set(map(tuple,positions))) == len(channels), (size, anchors, positions)
            assert axes == (['X','Y'] if i == 0 else [])
        if preview := os.environ.get('RIGLOOM_VECTOR_SHELF_' + theme.upper()):
            group.screenshot(path=preview)
        if preview := os.environ.get('RIGLOOM_METER_SHELF_' + theme.upper()):
            page.locator('.presetGroup:has([data-preset="analyzer-peak-vertical"])').screenshot(path=preview)
    finally:
        page.evaluate("async()=>{$('library').classList.remove('open');await activateView('map')}")


def check_settings_theme(page, work, desktop, startup, job, env, graphite_only=False):
    preference = work / "local" / "RigLoom" / "appearance.txt"
    def scheme():
        return page.evaluate("document.body.style.colorScheme")
    def skin():
        return page.evaluate("document.body.dataset.skin")
    def check_materials(mode):
        materials = page.evaluate("""() => ['header','.search','.viewTabs','.modTile'].map(selector =>
            getComputedStyle(document.querySelector(selector)).backgroundImage)""")
        assert all(('linear-gradient' in fill) == (mode == 'dark') for fill in materials), (mode, materials)
    def check_english_workspace():
        assert page.locator('html').get_attribute('lang') == 'en'
        assert page.get_by_role('button', name='Settings', exact=True).count() == 1
        assert page.locator('#libraryGrouping option').all_text_contents() == ['By Type', 'By Vendor']
        assert page.locator('#save').inner_text().split('Ctrl+S')[0].strip() == 'Save'
        assert page.locator('#modules [data-section="category:Modulation"] .groupHeading span').text_content() == 'Modulation'
    def choose(expected, choice, action, gpu_from=None, prefer_from=None, opacity=None):
        page.evaluate("() => { window.settingsClosed = request('settings'); }")
        def settings_window():
            found = []
            callback_type = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_ssize_t)
            @callback_type
            def visit(hwnd, _):
                if win32gui.IsWindowVisible(hwnd) and win32gui.GetWindowText(hwnd) == "Settings":
                    found.append(hwnd)
                return True
            ctypes.windll.user32.EnumDesktopWindows(ctypes.c_void_p(int(desktop)), visit, 0)
            return next(iter(found), None)
        hwnd = wait_until(settings_window)
        error_file = work / "theme-error.txt"
        shell = Path(os.environ["SystemRoot"]) / "System32/WindowsPowerShell/v1.0/powershell.exe"
        args = [str(shell), "-NoProfile", "-NonInteractive", "-File", str(Path(__file__).with_name("ThemeSettings.ps1").resolve()),
                str(hwnd), expected, choice, action, str(error_file)]
        if opacity: args.extend(["-Ports",str(opacity[0]),"-Cables",str(opacity[1])])
        if gpu_from: args.extend(["-ToggleGpuFrom",gpu_from])
        if prefer_from: args.extend(["-TogglePreferVst3From",prefer_from])
        proc, thread, _, _ = win32process.CreateProcess(str(shell), subprocess.list2cmdline(args), None, None, False,
            win32con.CREATE_NO_WINDOW | win32con.CREATE_SUSPENDED, env, str(work), startup)
        win32job.AssignProcessToJobObject(job, proc)
        win32process.ResumeThread(thread)
        assert win32event.WaitForSingleObject(proc, 15000) == 0, "Settings automation timed out"
        assert win32process.GetExitCodeProcess(proc) == 0, error_file.read_text(errors="replace") if error_file.exists() else "Settings automation failed"
        page.evaluate("window.settingsClosed")
    assert not preference.exists() and scheme() == "dark"
    library = work / 'local' / 'Snapshot Tool' / 'library-index-v1.json'
    original_index = library.read_bytes()
    def set_stored_theme(value):
        staged = preference.with_suffix('.tmp')
        staged.write_text(value, encoding='utf-8')
        staged.replace(preference)

    if graphite_only:
        errors = []
        page.on('pageerror', lambda error: errors.append(str(error)))
        choose("NeumorphismTheme", "GraphicRealismTheme", "CancelSettings")
        assert skin() == "dark" and not preference.exists()
        compare = prepare_theme_preview(page)
        try:
            before = compare("dark")
            swatches = page.locator('.colorSwatches button')
            expect(swatches.nth(1)).to_have_attribute('aria-label', 'Green')
            def wait_for_panel_color(color):
                wait_until(lambda: page.evaluate(
                    "color=>(panelItem(state.patch,'skin-blend').color??'').toUpperCase()===color", color))
            swatches.nth(1).evaluate('button => button.click()')
            wait_for_panel_color('#3CA678')
            choose("NeumorphismTheme", "GraphicRealismTheme", "SaveSettings")
            wait_until(lambda: skin() == "graphite")
            assert scheme() == "dark"
            assert preference.read_text(encoding="utf-8-sig").strip() == "graphite"
            assert swatches.evaluate_all("buttons=>buttons.map(button=>getComputedStyle(button,'::before').backgroundColor)") == [
                'rgb(216, 216, 220)', 'rgb(255, 85, 0)', 'rgb(1, 255, 255)',
                'rgb(54, 1, 251)', 'rgb(194, 254, 12)', 'rgb(234, 2, 126)']
            expect(page.get_by_role('textbox', name='Hex color')).to_have_value('#3CA678')
            readout = page.locator('[data-control="skin-blend"] > output')
            expect(readout).to_have_css('color', 'rgb(60, 166, 120)')
            for index, color in enumerate(('#FF5500', '#01FFFF', '#3601FB', '#C2FE0C', '#EA027E'), 1):
                swatches.nth(index).evaluate('async button => {button.click();await edits;}')
                wait_for_panel_color(color)
                expect(swatches.nth(index)).to_have_attribute('aria-pressed', 'true')
                rgb = ', '.join(str(int(color[i:i+2], 16)) for i in (1, 3, 5))
                expect(readout).to_have_css('color', f'rgb({rgb})')
            swatches.nth(0).evaluate('async button => {button.click();await edits;}')
            wait_for_panel_color('')
            expect(swatches.nth(0)).to_have_attribute('aria-label', 'Follow theme')
            expect(swatches.nth(0)).to_have_attribute('aria-pressed', 'true')
            expect(readout).to_have_css('color', 'rgb(166, 233, 86)')
            if output := os.environ.get('RIGLOOM_GRAPHITE_PREVIEWS'):
                page.locator('.panelColors').screenshot(path=str(Path(output) / 'Graphite-swatches.png'), animations='disabled')
            after = compare("graphite")
            page.evaluate("commit(p=>{delete panelItem(p,'skin-trim').color;})")
            expect(page.locator('[data-control="skin-trim"] > output')).to_have_css('color', 'rgb(166, 233, 86)')
            expect(page.locator('[data-control="skin-trim"] .faderFill')).to_have_css('stroke', 'rgb(166, 233, 86)')
            check_graphite_channel_readout(page)
            check_graphite_button_toggles(page)
            check_graphite_vector_colors(page)
            check_graphite_panel_shelf(page)
            check_graphite_favorites(page)
            for old_view, new_view in zip(before, after):
                assert len(old_view) == len(new_view)
                differences = [(old, new) for old, new in zip(old_view, new_view) if old != new]
                assert not differences, differences[:10]
            choose("GraphicRealismTheme", "NeumorphismTheme", "CancelSettings")
            assert skin() == "graphite"
        finally:
            compare(None)
        for value in ('light', 'system', 'invalid'):
            set_stored_theme(value)
            wait_until(lambda: skin() == "dark" and scheme() == "dark")
            check_materials("dark")
            assert page.evaluate("document.body.style.getPropertyValue('--buttonActive')") == ''
            choose("NeumorphismTheme", "GraphicRealismTheme", "SaveSettings")
            wait_until(lambda: skin() == "graphite")
        choose("GraphicRealismTheme", "NeumorphismTheme", "SaveSettings")
        wait_until(lambda: skin() == "dark")
        assert preference.read_text(encoding='utf-8-sig').strip() == 'dark'
        set_stored_theme('graphite')
        wait_until(lambda: skin() == "graphite")
        for theme in ('dark', 'graphite'):
            preview_palette(page, theme)
            check_module_shelf_art(page, theme)
        assert library.read_bytes() == original_index and not library.with_name('library-scan.lock').exists()
        assert not library.with_name('CategoryCache-v2').exists() and not errors, errors
        print('PASS: Neumorphism and Graphic Realism, legacy fallback, saved and external preferences, matching geometry, and no library scan.', flush=True)
        return
    legacy_language = work / 'roaming' / 'Snapshot Tool' / 'category-language.txt'
    assert legacy_language.read_text(encoding='utf-8') == 'zh'
    check_english_workspace()
    check_library_formats(page, work, choose)
    check_materials("dark")
    check_module_shelf_art(page, "dark")
    check_panel_shelf_previews(page, "dark")
    check_trigger_module(page)
    check_favorite_star(page, "rgb(245, 196, 81)")
    gpu_preference = preference.with_name("gpu.txt")
    for previous, saved in [('On','off'),('Off','on')]:
        choose("NeumorphismTheme","NeumorphismTheme","SaveSettings",previous)
        assert gpu_preference.read_text(encoding='utf-8-sig').strip()==saved
    print("PASS: GPU acceleration defaults on and can be disabled and re-enabled in Settings.",flush=True)
    def opacity():
        return page.evaluate("""()=>[
            Number(getComputedStyle(document.querySelector('.port'),'::before').opacity),
            Number(getComputedStyle(document.querySelector('.wires')).opacity)]""")
    assert opacity() == [.5,.5]
    choose("NeumorphismTheme", "GraphicRealismTheme", "CancelSettings", opacity=(0,100))
    assert not preference.exists() and scheme() == "dark" and opacity() == [.5,.5]
    choose("NeumorphismTheme", "GraphicRealismTheme", "SaveSettings", opacity=(17,82))
    wait_until(lambda: opacity() == [.17,.82])
    wait_until(lambda: skin() == "graphite" and scheme() == "dark")
    check_english_workspace()
    check_materials("graphite")
    check_module_shelf_art(page, "graphite")
    check_panel_shelf_previews(page, "graphite")
    assert preference.read_text(encoding="utf-8-sig").strip() == "graphite"
    assert opacity() == [.17,.82]
    choose("GraphicRealismTheme", "NeumorphismTheme", "SaveSettings", opacity=(50,50))
    wait_until(lambda: opacity() == [.5,.5])
    wait_until(lambda: skin() == "dark")
    check_materials('dark')
    assert preference.read_text(encoding="utf-8-sig").strip() == "dark"
    # An already-open editor also follows a preference saved by another host process.
    set_stored_theme('graphite')
    wait_until(lambda: skin() == "graphite")
    assert library.read_bytes() == original_index and not library.with_name('CategoryCache-v2').exists()
    assert legacy_language.read_text(encoding='utf-8') == 'zh'
    print('PASS: English editor and Settings in both themes, no language selector, and legacy plugin categories read without a scan.', flush=True)


def check_graphite_panel_shelf(page):
    page.evaluate("activateView('panel')")
    try:
        assert page.evaluate("""()=>{
            for(const preset of surfacePresets){
                const tile=document.querySelector('#controlPresets [data-preset="'+preset.key+'"]');
                const caption=tile.querySelector(':scope > .presetCaption');
                const preview=tile.firstElementChild.getBoundingClientRect();
                const meter=preset.type==='analyzer'&&!analyzerTypes[preset.kind].plot;
                if(!tile.draggable||!tile.getAttribute('aria-label')?.includes(preset.title)||preview.width<16||preview.height<16)
                    throw Error('Invalid Panel preset '+preset.key);
                if(meter ? caption : caption?.textContent!==preset.title)
                    throw Error('Incorrect caption for '+preset.key);
                if(!caption)continue;
                const style=getComputedStyle(caption), bar=caption.getBoundingClientRect(), card=tile.getBoundingClientRect();
                if(style.backgroundColor!=='rgb(216, 216, 220)'||style.color!=='rgb(16, 17, 19)'||
                    Math.abs(bar.width-card.width+2)>1||Math.abs(card.bottom-bar.bottom-1)>1)
                    throw Error('Incorrect Graphite name strip for '+preset.key);
            }
            return true;
        }""")
        shelf = page.locator('#controlPresets')
        expect(shelf.locator('.plotLeft').first).to_have_css('stroke', 'rgb(166, 233, 86)')
        expect(shelf.locator('.analysisTrack > span').first).to_have_css('background-color', 'rgb(166, 233, 86)')
        if output := os.environ.get('RIGLOOM_GRAPHITE_PREVIEWS'):
            library = page.locator('#library')
            shelf.evaluate('shelf=>{shelf.scrollTop=0;}')
            library.screenshot(path=str(Path(output) / 'Graphite-panel-shelf-layout.png'), animations='disabled')
            shelf.get_by_role('heading', name='Panel Components').evaluate('heading=>heading.scrollIntoView({block:"start"})')
            library.screenshot(path=str(Path(output) / 'Graphite-panel-shelf-components.png'), animations='disabled')
            shelf.evaluate('shelf=>{shelf.scrollTop=shelf.scrollHeight;}')
            library.screenshot(path=str(Path(output) / 'Graphite-panel-shelf-analyzers.png'), animations='disabled')
    finally:
        page.evaluate("activateView('map')")


def check_graphite_vector_colors(page):
    green, silver, magenta = 'rgb(194, 254, 12)', 'rgb(216, 216, 220)', 'rgb(234, 2, 126)'
    saved = page.evaluate('({controls:state.patch.controls,controlGroups:state.patch.controlGroups})')
    try:
        page.evaluate("""async()=>{
            await commit(p=>{
                p.controlGroups=[];
                p.controls=['4','xy','8'].map((mode,i)=>({id:'skin-vector-'+mode,
                    type:'vector',vectorMode:mode,name:'Vector-'+mode.toUpperCase(),showName:true,min:-100,max:100,
                    value:mode==='xy'?-66:0,y:mode==='xy'?-56:0,maps:[],
                    bounds:{x:48+i*174,y:100,width:158,height:184}}));
            });
            await activateView('panel');panelRenderer.viewport.fit({x:0,y:0},true);
            setPanelSelection(['skin-vector-xy'],'skin-vector-xy');await renderParams();
        }""")
        for mode, count in (('4', 4), ('xy', 0), ('8', 8)):
            for vector in (page.locator(f'[data-control="skin-vector-{mode}"]'), page.locator(f'[data-preset="vector-{mode}"]')):
                expect(vector.locator('.vectorPuck')).to_have_css('background-color', green)
                anchors = vector.locator('.vectorAnchor')
                expect(anchors).to_have_count(count)
                for anchor in anchors.all():
                    expect(anchor).to_have_css('background-color', silver)
        expect(page.locator('#params input[type="color"]')).to_have_value('#c2fe0c')
        page.evaluate("commit(p=>{panelItem(p,'skin-vector-xy').color='#EA027E';})")
        puck = page.locator('[data-control="skin-vector-xy"] .vectorPuck')
        expect(puck).to_have_css('background-color', magenta)
        page.evaluate("commit(p=>{delete panelItem(p,'skin-vector-xy').color;})")
        expect(puck).to_have_css('background-color', green)
        if output := os.environ.get('RIGLOOM_GRAPHITE_PREVIEWS'):
            page.evaluate('choosePanelItems([])')
            clip = page.locator('.vectorWidget').evaluate_all("""cards=>{
                const first=cards[0].getBoundingClientRect(),last=cards.at(-1).getBoundingClientRect();
                return {x:first.left-5,y:first.top-5,width:last.right-first.left+10,height:first.height+10};
            }""")
            page.screenshot(path=str(Path(output) / 'Graphite-vectors.png'), clip=clip, animations='disabled')
    finally:
        page.evaluate("""async saved=>{
            await commit(p=>{Object.assign(p,saved);});await activateView('map');
        }""", saved)


def check_graphite_favorites(page):
    silver, green = 'rgb(216, 216, 220)', 'rgb(194, 254, 12)'
    mask = 'url("https://studio.local/icons/favorite-graphite.svg")'
    search = page.locator('#search')
    search.fill('QA Format Compressor')
    favorite = page.locator('.moduleRow .moduleStar')
    toggle = page.locator('#favoriteFilter')
    expect(favorite).to_have_count(1)
    expect(favorite.locator('i')).to_have_css('mask-image', mask)
    expect(favorite).to_have_attribute('aria-pressed', 'false')
    favorite.evaluate('button => button.click()')
    expect(favorite).to_have_attribute('aria-pressed', 'true')
    expect(favorite.locator('i')).to_have_css('background-color', green)
    expect(toggle.locator('i')).to_have_css('mask-image', mask)
    for pressed, face in (('false', silver), ('true', green)):
        expect(toggle).to_have_attribute('aria-pressed', pressed)
        expect(toggle).to_have_css('background-color', face)
        if output := os.environ.get('RIGLOOM_GRAPHITE_PREVIEWS'):
            clip = page.evaluate("""()=>{
                const shelf=$('pluginShelf').getBoundingClientRect();
                const row=document.querySelector('.moduleRow').getBoundingClientRect();
                return {x:shelf.left,y:shelf.top,width:shelf.width,height:row.bottom-shelf.top+8};
            }""")
            page.screenshot(path=str(Path(output) / f'Graphite-favorites-{pressed}.png'), clip=clip, animations='disabled')
        if pressed == 'false':
            toggle.evaluate('button => button.click()')
    search.fill('')
    expect(favorite).to_have_count(1)
    expect(page.locator('#moduleCount')).to_have_text('Plugins: 1')
    favorite.evaluate('button => button.click()')
    expect(favorite).to_have_count(0)
    toggle.evaluate('button => button.click()')
    expect(toggle).to_have_css('background-color', silver)
    expect(page.locator('#moduleCount')).to_have_text('Plugins: 8')
    search.fill('QA Format Compressor')
    expect(favorite).to_have_attribute('aria-pressed', 'false')
    search.fill('')


def check_graphite_channel_readout(page):
    channel = page.evaluate("""async()=>{
        let id;
        await commit(p=>{
            const preset=surfacePresets.find(preset=>preset.key==='slider-2');
            const group=panelItem(p,appendSurfacePreset(p,preset,{x:715,y:70}));
            id=group.members[0];panelItem(p,id).color='#D8D8DC';
        });
        return id;
    }""")
    readout = page.locator(f'[data-channel="{channel}"] > output')
    expect(readout).to_have_css('color', 'rgb(216, 216, 220)')
    page.evaluate('id=>commit(p=>{delete panelItem(p,id).color;})', channel)
    expect(readout).to_have_css('color', 'rgb(166, 233, 86)')


def check_graphite_button_toggles(page):
    silver, green = 'rgb(216, 216, 220)', 'rgb(194, 254, 12)'
    page.evaluate("activateView('map')")
    bypass = page.locator('[data-node="skin-ad"] > .bypass')
    for pressed in ('true', 'false'):
        bypass.evaluate('button => button.click()')
        expect(bypass).to_have_attribute('aria-pressed', pressed)
        expect(bypass.locator('i')).to_have_css('mask-image', 'url("https://studio.local/icons/bypass-graphite.svg")')
    for button_id in ('nodePanels', 'dualView', 'gridSnap'):
        toggle = page.locator('#' + button_id)
        pressed = toggle.get_attribute('aria-pressed')
        other = 'false' if pressed == 'true' else 'true'
        for value in (other, pressed):
            toggle.evaluate('button => button.click()')
            expect(toggle).to_have_attribute('aria-pressed', value)
            expect(toggle).to_have_css('background-color', green if value == 'true' else silver)
    save = page.locator('#saveMenuButton')
    save.evaluate('button => button.click()')
    expect(save).to_have_attribute('aria-expanded', 'true')
    expect(save).to_have_css('background-color', green)
    page.evaluate("window.dispatchEvent(new KeyboardEvent('keydown', {key:'Escape'}))")
    expect(save).to_have_attribute('aria-expanded', 'false')
    save.evaluate('button => {button.disabled=true;}')
    expect(save).to_have_css('background-color', green)
    expect(save).to_have_css('opacity', '1')
    save.evaluate('button => {button.disabled=false;}')
    page.evaluate('groupDialog()')
    dialog = page.locator('#libraryDialog')
    expect(dialog.locator('h2')).to_have_css('background-color', silver)
    expect(dialog.locator('button.primary')).to_have_css('background-color', green)
    if output := os.environ.get('RIGLOOM_GRAPHITE_PREVIEWS'):
        page.screenshot(path=str(Path(output)/'Graphite-dialog.png'), animations='disabled')
    dialog.locator('#cancelGroup').evaluate('button => button.click()')


def prepare_theme_preview(page):
    cdp = page.context.new_cdp_session(page)
    cdp.send('Emulation.setDeviceMetricsOverride', dict(width=1440, height=840, deviceScaleFactor=1, mobile=False))
    page.evaluate("""async()=>{
        window.beforeThemePreview={patch:structuredClone(state.patch), positions:{...camera},
            panel:{...canvasViews.panel}, title:$('title').textContent};
        const bounds=(x,y,width,height)=>({x,y,width,height});
        await commit(p=>{
            p.mods=['gain','ad','modMixer','trigger'].map(kind=>({...modDefaults(kind),id:'skin-'+kind}));
            p.mods[0].gainDb=-3;
            p.mods[1].gates=['skin-trigger'];
            p.positions={IN:{x:44,y:35},'skin-gain':{x:250,y:115},OUT:{x:625,y:35},
                'skin-ad':{x:95,y:283},'skin-modMixer':{x:493,y:303},'skin-trigger':{x:326,y:520}};
            p.controllerPosition={x:25,y:520};p.analyzerPosition={x:620,y:490};
            p.links=[{from:'IN',to:'skin-gain'},{from:'skin-gain',to:'OUT'}];
            p.midiLinks=[{from:'IN',to:'OUT'}];
            p.modRoutes=[{from:'skin-ad',to:'skin-modMixer',key:'mix',depth:.5}];
            p.regions=[{id:'skin-region',name:'Parallel Drum Bus',bounds:bounds(54,76,611,472)}];
            p.controls=[{id:'skin-blend',type:'knob',name:'Blend',showName:true,min:0,max:100,value:65,
                bounds:bounds(77,142,176,218),maps:[]},
                {id:'skin-trim',type:'slider',orientation:'vertical',name:'Output Trim',showName:true,min:0,max:100,value:45,
                color:'#9DC9BB',bounds:bounds(269,142,176,218),maps:[{node:'skin-gain',key:'gainDb',label:'Gain',low:0,high:1}]},
                {id:'skin-enable',type:'button',buttonMode:'toggle',name:'Enable',showName:true,min:0,max:100,value:100,
                bounds:bounds(461,142,177,218),maps:[]}];
            p.analyzers=[{id:'skin-output',kind:'peak',name:'Output',showName:true,source:'skin-gain',bounds:bounds(77,377,561,132)},
                {id:'skin-scope',kind:'oscilloscope',name:'Output Waveform',showName:true,source:'skin-gain',bounds:bounds(77,558,561,144)}];
        });
        $('title').textContent='Parallel Drum Bus';
    }""")

    def compare(mode):
        if mode is None:
            cdp.send('Emulation.clearDeviceMetricsOverride')
            cdp.detach()
            page.evaluate("""async()=>{
                selectNodes([]);setPanelSelection([]);await activateView('map');
                const saved=window.beforeThemePreview;
                await commit(p=>{for(const key of Object.keys(p))delete p[key];Object.assign(p,saved.patch);});
                Object.assign(camera,saved.positions);Object.assign(canvasViews.panel,saved.panel);
                mapRenderer.viewport.fit(saved.positions,true);$('title').textContent=saved.title;
            }""")
            return
        result = []
        for view, title in [('map', '.patchNode.selected > .nodeTitle'), ('panel', '.widget.selected > .widgetTitle')]:
            page.evaluate("""async mode=>{
                await activateView(mode);
                if(mode==='map'){
                    document.querySelector('.builtins').open=true;
                    selectNodes(['skin-ad'],'skin-ad');mapRenderer.viewport.fit({x:0,y:0},true);
                }
                else{setPanelSelection(['skin-blend'],'skin-blend');panelRenderer.viewport.fit({x:0,y:0},true);}
                await renderParams();await waitForCanvasPaint();
            }""", view)
            if view == 'map':
                icon = 'bypass-graphite' if mode == 'graphite' else 'power'
                expect(page.locator('[data-node="skin-ad"] > .bypass > i')).to_have_css(
                    'mask-image', f'url("https://studio.local/icons/{icon}.svg")')
                favorite_icon = 'favorite-graphite' if mode == 'graphite' else 'star'
                expect(page.locator('#favoriteFilter > i')).to_have_css(
                    'mask-image', f'url("https://studio.local/icons/{favorite_icon}.svg")')
                tile = page.locator('.builtins .modTile[data-kind="osc"]')
                label_fill = 'rgb(216, 216, 220)' if mode == 'graphite' else 'rgba(0, 0, 0, 0)'
                expect(tile.locator('span')).to_have_css('background-color', label_fill)
                if mode == 'graphite':
                    expect(tile.locator('svg')).to_have_css('background-color', 'rgba(0, 0, 0, 0)')
                    samples={'osc':'rgb(255, 85, 0)','filter':'rgb(255, 85, 0)',
                        'wavefolder':'rgb(255, 85, 0)','midi':'rgb(1, 255, 255)',
                        'arpeggiator':'rgb(1, 255, 255)','trigger':'rgb(54, 1, 251)',
                        'ad':'rgb(194, 254, 12)','follower':'rgb(194, 254, 12)','modMixer':'rgb(194, 254, 12)'}
                    for kind, color in samples.items():
                        preview=page.locator(f'.builtins .modTile[data-kind="{kind}"] svg')
                        line=preview.locator('use,.traceLine').first
                        expect(line).to_have_css('stroke', color)
                    assert tile.evaluate("""button=>{
                        const preview=button.firstElementChild.getBoundingClientRect();
                        const label=button.lastElementChild.getBoundingClientRect();
                        const card=button.getBoundingClientRect();
                        const drag=new DataTransfer();
                        button.dispatchEvent(new DragEvent('dragstart',{dataTransfer:drag}));
                        button.dispatchEvent(new DragEvent('dragend'));
                        return preview.bottom<label.top && Math.abs(label.width+2-card.width)<.1
                            && drag.getData(modDragType)==='osc';
                    }""")
            glow = page.evaluate("""view=>{
                const has=(selector,property)=>getComputedStyle(document.querySelector(selector))[property]!=='none';
                if(view==='map')return [has('[data-node="skin-ad"] .dialFill','filter'),
                    has('[data-node="skin-ad"] .modWave .traceLine','filter')];
                return [has('[data-control="skin-blend"] .dialFill','filter'),
                    has('[data-control="skin-trim"] .faderFill','filter'),
                    has('[data-control="skin-output"] .analysisValue','textShadow'),
                    getComputedStyle(document.querySelector('[data-control="skin-output"] .analysisTrack')).overflow==='visible',
                    has('[data-control="skin-scope"] .plotLeft','filter')];
            }""", view)
            assert all(active == (mode == 'graphite') for active in glow), (mode, view, glow)
            if view == 'panel':
                trim = page.locator('[data-control="skin-trim"] > output')
                expect(trim).to_have_css('color', 'rgb(157, 201, 187)' if mode == 'graphite' else 'rgb(236, 238, 241)')
                if mode != 'graphite':
                    expect(page.locator('[data-control="skin-enable"] .engaged .switchWell')).not_to_have_css('fill', 'rgb(216, 216, 220)')
                    expect(page.locator('#controlPresets [data-preset="analyzer-oscilloscope"] > .presetCaption')).to_be_hidden()
                    if output := os.environ.get('RIGLOOM_GRAPHITE_PREVIEWS'):
                        page.screenshot(path=str(Path(output) / 'Neumorphism-panel.png'), animations='disabled')
            if mode == 'graphite':
                assert page.locator(title).evaluate("""async (title,mode)=>{
                    await Promise.all(title.getAnimations().map(animation=>animation.finished));
                    const css=getComputedStyle(document.body), color=token=>{
                        const swatch=document.createElement('span');
                        swatch.style.color=css.getPropertyValue('--'+token).trim();
                        return swatch.style.color;
                    };
                    const routing=mode==='map';
                    const card=document.querySelector(routing?'[data-node="skin-ad"]':'[data-control="skin-blend"]');
                    const highlight=card.querySelector(routing?'.modWave .traceLine':'output');
                    const flat=getComputedStyle(card);
                    const field=getComputedStyle(document.querySelector('#params input[type="text"]'));
                    const tokens={audio:'routingAudio',midi:'routingMidi',mod:'routingMod',gate:'routingGate',control:'routingControl'};
                    const signals=Object.keys(tokens);
                    const ports=[...document.querySelectorAll('#chain .port[data-signal]')];
                    const cables=[...document.querySelectorAll('#chain .cable[data-signal]')];
                    const checkPaint=(e,pseudo)=>{
                        const style=getComputedStyle(e,pseudo),expected=color(tokens[e.dataset.signal]);
                        return style[pseudo?'borderTopColor':'stroke']===expected && style.filter.startsWith('drop-shadow(')
                            && (!pseudo || style.opacity==='0.5');
                    };
                    const neutral=['header','#library','#inspector','.workCanvas'].every(selector=>{
                        const channels=getComputedStyle(document.querySelector(selector)).backgroundColor.match(/[0-9]+/g).map(Number);
                        return Math.max(...channels)-Math.min(...channels)<=4;
                    });
                    const headings=routing?['#pluginShelf > .heading','.builtins > summary','#inspector > .heading','[data-mapping] > h3']
                        :['#controlShelf > .heading','#inspector > .heading','#params .configCard > h3','.mappingHeading'];
                    const headingsMatch=headings.every(selector=>{
                        const style=getComputedStyle(document.querySelector(selector));
                        return style.backgroundColor===color('sectionPlate') && style.color===color('canvas');
                    });
                    return getComputedStyle(title).backgroundColor===color('accent') && flat.boxShadow==='none'
                        && neutral && headingsMatch && flat.backgroundImage==='none'
                        && getComputedStyle(highlight)[routing?'stroke':'color']===color('activity')
                        && getComputedStyle(card.querySelector('.dialFill')).stroke===color('activity')
                        && field.backgroundColor===color('canvas') && field.backgroundImage==='none'
                        && (!routing || (getComputedStyle(document.querySelector('#chain .wires')).opacity==='0.5'
                            && new Set(Object.values(tokens).map(color)).size===signals.length
                            && signals.every(signal=>ports.some(e=>e.dataset.signal===signal)&&cables.some(e=>e.dataset.signal===signal))
                            && ports.every(e=>checkPaint(e,'::before')) && cables.every(e=>checkPaint(e,null))));
                }""", view)
                silver, green = 'rgb(216, 216, 220)', 'rgb(194, 254, 12)'
                for tab in ('map', 'panel'):
                    active = view == tab
                    button = page.locator(f'#{tab}Tab')
                    expect(button).to_have_attribute('aria-pressed', str(active).lower())
                    expect(button).to_have_css('background-color', green if active else 'rgba(0, 0, 0, 0)')
                expect(page.locator('#saveMenuButton')).to_have_css('background-color', green)
                for selector in ('#open', '#settings'):
                    expect(page.locator(selector)).to_have_css('background-color', silver)
                if view == 'map':
                    for name in ('Remove Component', 'Remove Modulation'):
                        expect(page.get_by_role('button', name=name, exact=True)).to_have_css('background-color', silver)
                else:
                    toggle = page.locator('[data-control="skin-enable"]')
                    button = toggle.locator('.faceInput')
                    well = toggle.locator('.switchWell')
                    for pressed, fill in (('true', silver), ('false', 'rgb(18, 19, 21)')):
                        expect(button).to_have_attribute('aria-pressed', pressed)
                        expect(well).to_have_css('fill', fill)
                        if output := os.environ.get('RIGLOOM_GRAPHITE_PREVIEWS'):
                            toggle.screenshot(path=str(Path(output) / f'Graphite-switch-{pressed}.png'), animations='disabled')
                        button.evaluate('button => button.click()')
                    expect(toggle.locator('.engaged .switchThumb .capBody')).to_have_css('fill', green)
                if output := os.environ.get('RIGLOOM_GRAPHITE_PREVIEWS'):
                    page.locator('.viewTabs').screenshot(path=str(Path(output) / f'Graphite-tabs-{view}.png'), animations='disabled')
                    if view == 'panel':
                        wait_until(lambda:page.locator('[data-control="skin-output"] .analysisValue').first.inner_text() not in ('—','−∞'))
                        wait_until(lambda:page.locator('[data-control="skin-scope"] .plotLeft').get_attribute('d'))
                    page.screenshot(path=str(Path(output) / f'Graphite-{view}.png'), animations='disabled')
                    if view == 'panel':
                        page.evaluate("commit(p=>{panelItem(p,'skin-blend').color='#EA027E';})")
                        expect(page.locator('[data-control="skin-blend"] > output')).to_have_css('color', 'rgb(234, 2, 126)')
                        page.screenshot(path=str(Path(output) / 'Graphite-colored-readouts.png'), animations='disabled')
                        page.evaluate("commit(p=>{delete panelItem(p,'skin-blend').color;})")
                    if view == 'map':
                        page.locator('[data-node="skin-ad"]').screenshot(path=str(Path(output) / 'Graphite-bypass.png'), animations='disabled')
                        shelf = page.locator('#library')
                        shelf.screenshot(path=str(Path(output) / 'Graphite-modules.png'), animations='disabled')
                        module_list = page.locator('.builtins').locator('..')
                        scroll = module_list.evaluate('list=>list.scrollTop')
                        page.locator('.builtins h3', has_text='Triggers').evaluate(
                            'heading=>heading.scrollIntoView({block:"start"})')
                        shelf.screenshot(path=str(Path(output) / 'Graphite-module-signals.png'), animations='disabled')
                        module_list.evaluate('(list,top)=>{list.scrollTop=top;}', scroll)
            result.append(sorted(page.evaluate("""()=>[...document.querySelectorAll(
                'header,aside,.workCanvas,.patchNode,.port,.cableHit,.widget,.faceInput')].map(e=>{
                    const r=e.getBoundingClientRect();
                    return [e.id||e.getAttribute('class')||e.localName,r.x,r.y,r.width,r.height,e.dataset.signal||''];
                })""")))
        return result
    return compare


def check_library_formats(page, work, choose):
    setting = work / "roaming" / "Snapshot Tool" / "prefer-vst3.txt"
    def formats(grouping):
        return page.evaluate("""async grouping=>{
            const mode=$('libraryGrouping');mode.value=grouping;await mode.onchange({target:mode});
            const search=$('search');search.value='QA Format';search.oninput();
            return Array.from($('modules').querySelectorAll('.moduleRow .module'), row=>
                row.querySelector('span').textContent+' '+row.querySelector('.format').textContent).sort();
        }""", grouping)
    expected = sorted(["QA Format Chorus VST3","QA Format Chorus VST2","QA Format Compressor VST2",
                       "QA Format Delay VST3","QA Format Delay 2 VST2","QA Format Legacy VST3"])
    both = sorted(expected + ["QA Format Chorus VST2","QA Format Legacy VST2"])
    assert not setting.exists() and formats("category") == expected
    assert page.locator('#modules [data-section="category:Modulation"] .groupHeading small').text_content() == '6'
    assert page.evaluate("""() => state.modules.some(m=>m.Category==='音响空间'
        && m.Vendor==='未桥 音讯' && m.Declaration==='厂商标签')""")
    assert page.evaluate("""() => !state.modules.some(m=>m.Vendor==='QA A' && m.Path.endsWith('Chorus.dll'))
        && state.modules.some(m=>m.Vendor==='QA B' && m.Path.endsWith('Chorus.dll'))""")
    choose("NeumorphismTheme","NeumorphismTheme","CancelSettings",prefer_from="On")
    assert not setting.exists() and formats("vendor") == expected
    choose("NeumorphismTheme","NeumorphismTheme","SaveSettings",prefer_from="On")
    assert setting.read_text()=="0" and formats("vendor")==both
    await_favorites = """async()=>{await changeLibrary(p=>{
        p.onlyFavorites=true;
        p.favorites=state.modules.filter(m=>m.Vendor==='QA A'&&m.Path.includes('Chorus')).map(m=>m.Path.toLowerCase());
        p.groups=[{id:'qa-formats',name:'QA Formats'}];p.assigned=Object.fromEntries(p.favorites.map(k=>[k,'qa-formats']));
    });}"""
    page.evaluate(await_favorites)
    assert formats("category")==["QA Format Chorus VST2","QA Format Chorus VST3"]
    choose("NeumorphismTheme","NeumorphismTheme","SaveSettings",prefer_from="Off")
    assert setting.read_text()=="1" and formats("category")==["QA Format Chorus VST3"]
    assert page.evaluate("""()=>$('moduleCount').textContent==='Plugins: 1'
        && $('modules').querySelector('[data-section="qa-formats"] .groupHeading small').textContent==='1'""")
    choose("NeumorphismTheme","NeumorphismTheme","SaveSettings",prefer_from="On")
    assert formats("category")==["QA Format Chorus VST2","QA Format Chorus VST3"]
    page.evaluate("""async()=>{await changeLibrary(p=>{p.onlyFavorites=false;p.favorites=[];p.groups=[];p.assigned={};});
        $('search').value='';$('search').oninput();}""")
    print("PASS: VST3 preference default, cancel, save, vendor collisions, search, counts, favorites and custom groups.",flush=True)


def check_depth_drag(page):
    page.evaluate("""async () => {
        window.originalDragPatch=structuredClone(state.patch);
        await commit(p=>{
            p.mods=[{...modDefaults('lfo'),id:'qa-source'},{...modDefaults('modMixer'),id:'qa-target'}];
            Object.assign(p.positions,{'qa-source':{x:600,y:300},'qa-target':{x:920,y:300}});
            p.modRoutes=[{from:'qa-source',to:'qa-target',key:'mix',depth:1}];
        });
        selectNodes(['qa-source'],'qa-source');await renderParams();
    }""")
    depth=page.locator('#params [data-mapping]').get_by_role('spinbutton',name='Depth (%)')
    peer=page.locator('[data-node="qa-target"] .mixerChannel input[type="number"]')
    cdp=page.context.new_cdp_session(page)
    cdp.send("Emulation.setTouchEmulationEnabled",{"enabled":True})
    def touch(kind,x=0,y=0):
        points=[] if kind in ("touchEnd","touchCancel") else [{"x":x,"y":y,"id":1}]
        cdp.send("Input.dispatchTouchEvent",{"type":kind,"touchPoints":points})
    def center(field):
        r=field.bounding_box()
        return r["x"]+r["width"]/2,r["y"]+r["height"]/2
    def synced(value):
        return abs(page.evaluate("state.patch.modRoutes[0].depth*100")-value)<1e-7 and peer.input_value()==f"{value:.1f}"
    try:
        source=page.locator('[data-node="qa-source"]')
        assert source.locator('.trialGate,.modGateSources,.modSections summary').count()==0
        assert depth.evaluate("(e)=>getComputedStyle(e).cursor")=="ns-resize"
        x,y=center(depth)
        touch("touchStart",x,y)
        touch("touchMove",x,y+15)
        wait_until(lambda:synced(80))
        assert depth.input_value()=="80.0"
        touch("touchMove",x,y-30)
        wait_until(lambda:synced(100))
        touch("touchMove",x,y+170)
        wait_until(lambda:synced(-100))
        touch("touchEnd")
        page.evaluate("""async()=>{selectNodes(['qa-target'],'qa-target');await renderParams();}""")
        assert depth.input_value()=="-100.0"
        x,y=center(depth)
        touch("touchStart",x,y)
        touch("touchMove",x,y-15)
        touch("touchEnd")
        wait_until(lambda:synced(-80))
        assert depth.input_value()=="-80.0"
        x,y=center(depth)
        touch("touchStart",x,y)
        touch("touchEnd")
        assert depth.evaluate("(e)=>document.activeElement===e")
        depth.fill("63.7")
        depth.press("Tab")
        wait_until(lambda:synced(63.7))
        x,y=center(depth)
        cdp.send("Input.dispatchTouchEvent",{"type":"touchStart","modifiers":2,"touchPoints":[{"x":x,"y":y,"id":1}]})
        touch("touchEnd")
        wait_until(lambda:synced(100))
        print("PASS: sidebar depth drag at both endpoints, live mixer level, decimal entry, limits and reset.")
    finally:
        cdp.send("Emulation.setTouchEmulationEnabled",{"enabled":False})
        cdp.detach()
        page.evaluate("""async () => {
            selectNodes([]); await commit(p=>{for(const k of Object.keys(p))delete p[k];Object.assign(p,originalDragPatch);});
        }""")


def check_envelope_readouts(page):
    node=page.locator('[data-node="qa-readout-adsr"]')
    def readouts():
        return node.locator('input[data-param]').evaluate_all("""fields=>Object.fromEntries(fields.map(f=>[
            f.dataset.param,[f.value+' '+f.nextElementSibling.textContent,
                f.closest('.modDial').querySelector('[role="slider"]').getAttribute('aria-valuetext')]
        ]))""")
    def attack_value():
        return page.evaluate("()=>modById('qa-readout-adsr').attack")
    try:
        page.evaluate("""async()=>{await commit(p=>{(p.mods??=[]).push({...modDefaults('adsr'),id:'qa-readout-adsr',
            attack:7251.8,decay:49142.7,sustain:.65,release:2024.9});});}""")
        expected={'attack':'7.3 s','decay':'49.1 s','sustain':'65.0 %','release':'2.0 s'}
        assert readouts()=={k:[v,v] for k,v in expected.items()}
        field=node.locator('[data-param="attack"]')
        field.focus();field.blur()
        assert attack_value()==7251.8
        for typed,stored,shown in [('1',1000,'1000.0 ms'),('1000.1',1000.1,'1.0 s'),('7.2518',7251.8,'7.3 s')]:
            field.fill(typed);field.press('Tab')
            page.wait_for_function("value=>modById('qa-readout-adsr').attack===value",arg=stored)
            assert readouts()['attack']==[shown,shown]
    finally:
        page.evaluate("""async()=>{await commit(p=>{p.mods=p.mods.filter(m=>m.id!=='qa-readout-adsr');
            delete p.positions['qa-readout-adsr'];});}""")


def check_builtin_control_sizes(page):
    cdp=page.context.new_cdp_session(page)
    errors=[]
    def console_error(message):
        if message.type=="error": errors.append(message.text)
    page.on("console",console_error)
    try:
        assert page.title()=="RigLoom" and page.url.startswith("https://studio.local/")
        cdp.send("Emulation.setDeviceMetricsOverride",{"width":1650,"height":940,"deviceScaleFactor":1,"mobile":False})
        page.evaluate("""async()=>{
            window.beforeSizes=structuredClone(state.patch);window.sizeCamera={...camera};
            await commit(p=>{['adsr','utility','lfo','hardClip','bandSplit','wavetable'].forEach((kind,i)=>{
                const id='size-'+kind;(p.mods??=[]).push({...modDefaults(kind),id});
                p.positions[id]={x:1024+272*(i%2),y:800+344*Math.floor(i/2)};
            });});
            selectNodes([]);canvasViews.map.scale=1;mapRenderer.viewport.fit({x:1004,y:780},true);
            await waitForCanvasPaint();
        }""")
        sizes=page.evaluate("""()=>{
            const node=k=>document.querySelector('[data-node="size-'+k+'"]');
            function dimensions(scope,selector){
                return [...scope.querySelectorAll(selector)].filter(el=>el.checkVisibility()&&el.getBoundingClientRect().width>0).map(el=>{
                    const r=el.getBoundingClientRect(),parent=scope.getBoundingClientRect();
                    if(r.left<parent.left-.5 || r.right>parent.right+.5 || r.bottom>parent.bottom+.5)
                        throw Error('Control overflow '+scope.dataset.node+' '+el.outerHTML.slice(0,140)+' '+JSON.stringify([r,parent]));
                    return [Math.round(r.width),Math.round(r.height)];
                });
            }
            const faces=[...node('adsr').querySelectorAll('.faceInput')];
            for(const face of faces){
                const rect=face.getBoundingClientRect();
                if(document.elementFromPoint(rect.left+3,rect.top+3)!==face)throw Error('Knob edge is not interactive');
            }
            return {adsr:dimensions(node('adsr'),'.faceInput'),utility:dimensions(node('utility'),'button[data-param]'),
                    gain:dimensions(node('utility'),'.faceInput'),lfo:dimensions(node('lfo'),'select'),
                    shaper:dimensions(node('hardClip'),'.shaperToggle'),bands:dimensions(node('bandSplit'),'.bandToolbar button'),
                    trigger:dimensions(node('adsr'),'summary')};
        }""")
        assert len(sizes["adsr"])==4 and min(min(d) for d in sizes["adsr"])>=50, sizes
        assert min(min(d) for d in sizes["gain"])>=56 and len(sizes["utility"])==5, sizes
        for key in ("utility","lfo","shaper","bands"):
            assert sizes[key] and min(h for _,h in sizes[key])>=32, sizes
        assert not sizes["trigger"] and sizes["shaper"][0][0]>=50, sizes
        if preview:=os.environ.get("RIGLOOM_BUILTIN_CONTROLS_PREVIEW"):
            clip=page.evaluate("""()=>{const rect=k=>document.querySelector('[data-node="size-'+k+'"]').getBoundingClientRect();
                const x=rect('adsr').left-12,y=rect('adsr').top-9;
                return {x,y,width:rect('utility').right+12-x,height:Math.max(rect('lfo').bottom,rect('hardClip').bottom)+9-y};
            }""")
            page.screenshot(path=preview,clip=clip)
        page.evaluate("""async()=>{
            for(const kind of Object.keys(modKinds)){
                const size=mapRenderer.measureMod({...modDefaults(kind),id:'measure-'+kind});
                if(size.width<=0||size.height<=0)throw Error('Could not measure '+kind);
            }
            const world=$('chain').querySelector('.graphWorld');
            const width=world.querySelector('[data-node="size-utility"]').offsetWidth;
            const start=nodePlacement({x:camera.x+24,y:camera.y+152});
            const columns=Math.max(1,Math.floor(($('chain').clientWidth/camera.scale-16)/(width+16)));
            await commit(p=>{for(const m of p.mods)delete p.positions[m.id];
                p.mods=[];for(let i=0;i<columns;i++){
                const id='size-blocker-'+i;p.mods.push({...modDefaults('gain'),id});
                p.positions[id]=nodePlacement({x:start.x+i*(width+16),y:start.y+264});
            }});
            await addMod('utility');
            const added=world.querySelector('[data-mod-kind="utility"]').getBoundingClientRect();
            for(const n of world.querySelectorAll('[data-mod-kind="gain"]')){
                const r=n.getBoundingClientRect();
                if(added.left<r.right && r.left<added.right && added.top<r.bottom && r.top<added.bottom)
                    throw Error('New Utility overlaps an existing node');
            }
        }""")
        page.evaluate(Path(__file__).with_name("BuiltinParameterPanels.js").read_text(encoding="utf-8"))
        assert not errors, errors
        print("PASS: built-in node hit targets, four-column ADSR, Utility, Shaper, LFO and Band Split.",sizes,flush=True)
    finally:
        page.remove_listener("console",console_error)
        cdp.send("Emulation.clearDeviceMetricsOverride");cdp.detach()
        page.evaluate("""async()=>{if(window.beforeSizes){await commit(p=>{for(const key of Object.keys(p))delete p[key];
            Object.assign(p,beforeSizes);});Object.assign(camera,sizeCamera);mapRenderer.viewport.fit(sizeCamera,true);}}""")


def check_utility_pan(panel):
    dial=panel.locator('.modDial:has(input[data-param="pan"])')
    field=dial.locator('input')
    slider=dial.get_by_role('slider')
    for value,label in [(0,'Center'),(-35,'35 % L'),(36,'36 % R'),(-14.8,'14.8 % L'),(-100,'100 % L'),(100,'100 % R')]:
        field.fill(str(value));field.press('Tab')
        wait_until(lambda:slider.get_attribute('aria-valuetext')==label)
        assert dial.locator('.panReadout').is_visible() and dial.locator('.panReadout').inner_text()==label
        assert dial.evaluate("""(dial,value)=>{
            const path=dial.querySelector('.dialFill'),mark=dial.querySelector('.dialMark');
            const angle=Number(mark.getAttribute('transform').match(/rotate\\(([^ ]+)/)[1]);
            if(Math.abs(angle-value*1.35)>.001)return false;
            if(value===0)return !path.getAttribute('d')&&!!dial.querySelector('.zeroTick');
            const start=path.getPointAtLength(0),end=path.getPointAtLength(path.getTotalLength());
            return Math.abs(start.x-56)<.01&&Math.abs(start.y-19)<.01&&Math.sign(end.x-56)===Math.sign(value);
        }""",value)
    slider.press('ArrowLeft')
    wait_until(lambda:slider.get_attribute('aria-valuetext')=='98 % R')
    slider.evaluate("""s=>s.dispatchEvent(new PointerEvent('pointerdown',{
        bubbles:true,button:0,ctrlKey:true,isPrimary:true,pointerId:7}))""")
    wait_until(lambda:slider.get_attribute('aria-valuetext')=='Center')


def check_modulation_scope_motion(page):
    page.evaluate("""()=>{
        const wave=el('div','','modWave'),model=modDefaults('lfo');
        document.body.append(wave);updateNodeTrace(wave,model);
        const show=createLiveScope(wave,model);
        const trace=[-.9,-.5,.2,.6,-.5,.1,.5,1,-.8,-.1];
        const reading={trace,value:.3,position:-1,signal:true};
        const raf=window.requestAnimationFrame,cancel=window.cancelAnimationFrame,pending=new Map();
        let serial=0;
        window.requestAnimationFrame=fn=>{pending.set(++serial,fn);return serial;};
        window.cancelAnimationFrame=id=>pending.delete(id);
        function frame(time){
            const callbacks=[...pending.values()];pending.clear();callbacks.forEach(fn=>fn(time));
        }
        try{
            show(model,reading,true,0);frame(17);
            const layer=wave.querySelector('.liveScopeLayer'),line=layer.querySelector('.liveLine');
            const first=line.getAttribute('d');frame(34);
            if(!first||!line.getAttribute('d').startsWith(first)||first===line.getAttribute('d'))
                throw Error('Scope did not progressively present the same sample batch');
            model.phase=.45;updateNodeTrace(wave,model);
            if(!wave.contains(layer)||!line.getAttribute('d'))throw Error('Live sweep lost during phase edit');
            for(let i=1;i<=32;i++){
                show(model,reading,true,40*i);frame(40*i+17);frame(40*i+34);
            }
            if(line.getAttribute('d').split('M').length!==3)throw Error('Sweep wrap connected old and new samples');
            if(!layer.querySelector('.livePeaks').getAttribute('d'))throw Error('Sub-frame peaks lost');
            show(null,{},false,Infinity);frame(1600);
            if(pending.size||wave.classList.contains('liveScope')||line.getAttribute('d'))throw Error('Stopped scope kept drawing');
            show(model,reading,true,2000);frame(2017);
            if(line.getAttribute('d')!==first)throw Error('Restart replayed obsolete samples');
        }finally{
            show(null,{},false,Infinity);wave.remove();window.requestAnimationFrame=raf;window.cancelAnimationFrame=cancel;
        }
    }""")


def check_stereo_utility(page):
    page.evaluate("""()=>{window.beforeUtility=structuredClone(state.patch);window.utilityCamera={...camera};}""")
    panel=page.locator('.modPanel[data-kind="utility"]')
    try:
        page.locator('.modTile[data-kind="utility"]').evaluate("tile=>tile.click()")
        wait_until(lambda:panel.count()==1)
        page.evaluate("""async()=>{
            const id=state.patch.mods.find(m=>m.kind==='utility').id;
            await commit(p=>{p.links=[{from:'IN',to:id},{from:id,to:'OUT'}];});
        }""")
        assert panel.locator('.modDial').count()==4
        check_utility_pan(panel)
        assert not panel.locator('[data-param="bassHz"]').is_visible()
        preview=os.environ.get('RIGLOOM_UTILITY_PREVIEW')
        if preview:
            bass=panel.locator('button[data-param="bassMono"]')
            bass.press('Enter');wait_until(lambda:panel.locator('[data-param="bassHz"]').is_visible())
            page.evaluate("document.activeElement.blur()")
            page.locator('.patchNode:has(.modPanel[data-kind="utility"])').screenshot(path=preview)
            bass.press('Enter');wait_until(lambda:not panel.locator('[data-param="bassHz"]').is_visible())
        for key in ('invertL','invertR','swapLR','mono','bassMono'):
            switch=panel.locator(f'button[data-param="{key}"]')
            switch.press('Enter');wait_until(lambda:switch.get_attribute('aria-pressed')=='true')
        for key,value in [('volumeDb',-3.2),('gainDb',7.1),('pan',-14.8),('stereoWidth',145.6),('bassHz',187.5)]:
            field=panel.locator(f'input[data-param="{key}"]')
            field.fill(str(value));field.press('Tab')
            wait_until(lambda:page.evaluate("([k,v])=>state.patch.mods.find(m=>m.kind==='utility')[k]===v",[key,value]))
        node=page.evaluate("async()=>(await request('patch')).mods.find(m=>m.kind==='utility')")
        assert node['gainDb']==7.1 and node['volumeDb']==-3.2 and node['pan']==-14.8 and node['stereoWidth']==145.6
        assert all(node[key] for key in ('invertL','invertR','swapLR','mono','bassMono')) and node['bassHz']==187.5
        field=panel.locator('input[data-param="stereoWidth"]')
        field.evaluate("""input=>input.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true,button:0,ctrlKey:true,isPrimary:true,pointerId:7}))""")
        wait_until(lambda:field.input_value()=='100.0')
        panel.locator('button[data-param="bassMono"]').press('Enter')
        wait_until(lambda:not panel.locator('[data-param="bassHz"]').is_visible())
        panel.locator('button[data-param="bassMono"]').press('Enter')
        wait_until(lambda:panel.locator('[data-param="bassHz"]').is_visible())
        assert panel.locator('[data-param="bassHz"]').input_value()=='187.5'
    finally:
        page.evaluate("""async()=>{selectNodes([]);await commit(p=>{for(const k of Object.keys(p))delete p[k];Object.assign(p,beforeUtility);});
            Object.assign(camera,utilityCamera);mapRenderer.viewport.fit(utilityCamera,true);}""")
    print("PASS: Utility shelf insertion, audio routing, polarity, swap, Mono, Bass Mono crossover, precise edits and reset.",flush=True)


def check_trigger_module(page):
    page.evaluate("""async()=>{
        window.beforeTrigger=structuredClone(state.patch);window.triggerCamera={...camera};
        await commit(p=>{p.mods=[{...modDefaults('lfo'),id:'test-lfo',phaseMode:'timeline'}];p.modRoutes=[];
                        p.positions['test-lfo']={x:396,y:96};});
        document.querySelector('.modTile[data-kind=trigger]').click();await edits;
    }""")
    try:
        source=page.locator('.patchNode[data-mod-kind=trigger]')
        target=page.locator('[data-node="test-lfo"]')
        mode=source.get_by_role('group',name='Mode',exact=True)
        unit=source.get_by_role('group',name='Time Base',exact=True)
        for label in ('Retrig','Envelope'):
            assert 'DAW playback starts' in mode.get_by_role('button',name=label,exact=True).get_attribute('title')
        assert mode.get_by_role('button',name='Free').get_attribute('aria-pressed')=='true'
        assert unit.get_by_role('button',name='BPM').get_attribute('aria-pressed')=='true'
        assert source.locator('select[data-param=beats]').input_value()=='1'
        division=source.locator('select[data-param=beats]')
        assert division.locator('option').all_text_contents()==['1/256','1/128','1/64','1/32','1/16','1/8','1/4','1/2','1/1','1 Bar','2 Bars','4 Bars']
        triplet,dotted=source.locator('.beatModifiers button').all()
        for button in (triplet,dotted):
            button.press('Enter');page.evaluate('edits')
            assert button.get_attribute('aria-pressed')=='true'
        assert triplet.get_attribute('aria-pressed')=='false'
        division.select_option(label='4 Bars');page.evaluate('edits')
        assert dotted.is_disabled() and dotted.get_attribute('aria-pressed')=='false'
        mode.get_by_role('button',name='Envelope').evaluate('b=>b.click()');page.evaluate('edits')
        source.locator('select[data-param=beats]').select_option(str(4/256));page.evaluate('edits')
        assert triplet.is_disabled()
        source.locator('[data-port=gate]').evaluate('p=>p.click()')
        target.locator('[data-port=reset]').evaluate('p=>p.click()')
        wait_until(lambda: page.evaluate("modById('test-lfo').gates.includes(state.patch.mods.find(m=>m.kind==='trigger').id)"))
        assert not target.locator('[data-param=unit]').is_visible()
        unit.get_by_role('button',name='Hz').evaluate('b=>b.click()');page.evaluate('edits')
        rate=source.locator('input[data-param=rate]');rate.fill('2.5');rate.press('Tab');page.evaluate('edits')
        assert page.evaluate("""async()=>{const p=await request('patch'),t=p.mods.find(m=>m.kind==='trigger');
            return t.rate===2.5 && t.mode==='envelope' && t.unit==='hz' && t.beats===4/256 && p.mods[0].gates.includes(t.id);}""")
        preview=os.environ.get('RIGLOOM_TRIGGER_PREVIEW')
        if preview and page.evaluate("document.body.style.colorScheme")== 'dark':
            source.scroll_into_view_if_needed()
            rect=source.bounding_box()
            page.screenshot(path=preview,clip=dict(x=rect['x']-8,y=rect['y']-6,width=rect['width']+18,height=rect['height']+12))
        page.evaluate("""async()=>{
            const edge=graphEdges().find(e=>e.type==='gate' && e.to==='test-lfo');
            await commit(p=>removeGraphEdge(p,edge));
            selectNodes(['test-lfo'],'test-lfo');await renderParams();
        }""")
        assert target.locator('[data-param=unit]').is_visible()
        assert target.locator('select[data-param=phaseMode]').input_value()=='timeline'
    finally:
        page.evaluate("""async()=>{selectNodes([]);await commit(p=>{
            for(const key of Object.keys(p))delete p[key];Object.assign(p,beforeTrigger);});
            Object.assign(camera,triggerCamera);mapRenderer.viewport.fit(triggerCamera,true);}""")
    print("PASS: independent Trigger shelf, BPM and Hz, gate connection, saved clock and legacy timing after disconnection.",flush=True)


def check_mixer_split_faders(page):
    cdp=page.context.new_cdp_session(page)
    try:
        cdp.send('Emulation.setDeviceMetricsOverride',dict(width=1600,height=900,deviceScaleFactor=1,mobile=False))
        page.evaluate("""async()=>{
            window.beforeFaders=structuredClone(state.patch);window.faderCamera={...camera};
            await commit(p=>{
                for(const [i,kind] of ['modMixer','audioMixer','msSplit','lrSplit'].entries()){
                    const id='fader-'+kind;(p.mods??=[]).push({...modDefaults(kind),id});
                    p.positions[id]={x:1800+288*(i%2),y:1000+152*Math.floor(i/2)};
                }
            });
            selectNodes([]);canvasViews.map.scale=1;mapRenderer.viewport.fit({x:1780,y:980},true);await waitForCanvasPaint();
        }""")
        for kind,key,label,value in [
            ('modMixer','outputDepth','Output (%)',-37.8),('audioMixer','outputGainDb','Output (dB)',-6.2),
            ('msSplit','midGainDb','Mid (dB)',-9.3),('msSplit','sideGainDb','Side (dB)',2.4),
            ('lrSplit','leftGainDb','Left (dB)',-3.5),('lrSplit','rightGainDb','Right (dB)',1.6)
        ]:
            node=page.locator(f'[data-node="fader-{kind}"]')
            entry=node.get_by_role('spinbutton',name=label,exact=True)
            slider=node.get_by_role('slider',name=label,exact=True)
            assert slider.bounding_box()['width']>80 and entry.input_value()==('100.0' if kind=='modMixer' else '0.0')
            entry.fill(str(value));entry.press('Tab')
            wait_until(lambda:abs(float(slider.input_value())-value)<1e-6)
            slider.press('ArrowRight')
            wait_until(lambda:entry.input_value()==f'{value+.1:.1f}')
            slider.evaluate("""s=>s.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true,isPrimary:true,button:0,ctrlKey:true}))""")
            wait_until(lambda:entry.input_value()==('100.0' if kind=='modMixer' else '0.0'))
            entry.fill(str(value));entry.press('Tab')
            page.evaluate('edits')
            stored=page.evaluate("([k,key])=>modById('fader-'+k)[key]",[kind,key])
            assert abs(stored*(100 if kind=='modMixer' else 1)-value)<1e-6
        split=page.locator('[data-node="fader-lrSplit"] .splitOutput')
        assert split.count()==2 and split.locator('.port.output').count()==2
        # Drag the actual thumb across the track, then cancel any graph selection before the snapshot.
        slider=split.first.get_by_role('slider')
        r=slider.bounding_box();y=r['y']+r['height']/2
        cdp.send('Emulation.setTouchEmulationEnabled',{'enabled':True})
        for gesture,fraction in [('touchStart',.55),('touchMove',.30),('touchEnd',0)]:
            cdp.send('Input.dispatchTouchEvent',{'type':gesture,'touchPoints':[] if gesture=='touchEnd' else [{'x':r['x']+r['width']*fraction,'y':y}]})
        page.evaluate('edits')
        assert float(slider.input_value()) < -25
        page.evaluate("""async()=>{await commit(p=>p.links.push({from:'IN',to:'fader-audioMixer'}));selectNodes([]);document.activeElement.blur();}""")
        assert page.locator('[data-node="fader-audioMixer"] .mixerChannel').get_by_role('slider',name='IN (dB)').is_visible()
        page.evaluate("""async()=>{await commit(p=>{
            p.mods.push({...modDefaults('lfo'),id:'qa-output-mod-source'});
            (p.modRoutes??=[]).push({from:'qa-output-mod-source',to:'fader-modMixer',key:'outputDepth',depth:.25});
        });}""")
        range = page.locator('[data-node="fader-modMixer"] .mixerOutput .modBand')
        wait_until(lambda: range.count() and range.evaluate('path=>path.getTotalLength()') > 30)
        preview=os.environ.get('RIGLOOM_NODE_FADER_PREVIEW')
        if preview:
            page.evaluate("""async()=>{await commit(p=>{p.links=p.links.filter(l=>l.to!=='fader-audioMixer');});await waitForCanvasPaint();}""")
            clip=page.locator('.patchNode[data-node^="fader-"]').evaluate_all("""nodes=>{
                const boxes=nodes.map(n=>n.getBoundingClientRect());
                const x=Math.min(...boxes.map(b=>b.left))-12,y=Math.min(...boxes.map(b=>b.top))-10;
                return {x,y,width:Math.max(...boxes.map(b=>b.right))+12-x,height:Math.max(...boxes.map(b=>b.bottom))+10-y};
            }""")
            page.screenshot(path=preview,clip=clip)
        print("PASS: six persistent horizontal output faders, signed depth, precision, thumb drag, Ctrl-reset and input faders.",flush=True)
    finally:
        cdp.send('Emulation.setTouchEmulationEnabled',{'enabled':False})
        cdp.send('Emulation.clearDeviceMetricsOverride');cdp.detach()
        page.evaluate("""async()=>{selectNodes([]);await commit(p=>{for(const k of Object.keys(p))delete p[k];
            Object.assign(p,beforeFaders);});Object.assign(camera,faderCamera);mapRenderer.viewport.fit(faderCamera,true);}""")


def check_band_split(page, work):
    page.evaluate("""async()=>{
        window.beforeBands=structuredClone(state.patch);window.beforeBandView={...camera};
        await commit(p=>{
            p.mods=[{...modDefaults('bandSplit'),id:'qa-bands'}];
            p.positions['qa-bands']={x:600,y:300};
            p.links=[{from:'IN',to:'qa-bands'},{from:'qa-bands',fromPort:2,to:'OUT'}];
            p.analyzers=[{id:'high-meter',kind:'peak',name:'High',source:'qa-bands',sourcePort:2,
                bounds:{x:0,y:0,width:180,height:100}}];
        });
        const node=document.querySelector('[data-node="qa-bands"]'),box=$('chain');
        mapRenderer.viewport.fit({x:node.offsetLeft-(box.clientWidth-node.offsetWidth)/2,
            y:node.offsetTop-(box.clientHeight-node.offsetHeight)/2},true);
    }""")
    node=page.locator('[data-node="qa-bands"]')
    count=node.locator('[data-param="bandCount"]')
    ports=node.locator('.bandPort .port')
    selector=node.locator('.bandEditor select')
    def cuts():
        return page.evaluate("modById('qa-bands').cuts")
    audio=work / "band-monitor"
    cdp=page.context.new_cdp_session(page)
    try:
        assert ports.count()==3 and cuts()==[250,2500]
        compact_width=node.evaluate("n=>n.offsetWidth")
        audio.touch()
        wait_until(lambda: node.locator('.bandLevel').evaluate_all("""fills=>{
            const h=fills.map(e=>Number(e.style.transform.slice(7,-1)));
            return h.length===3 && h[0]>h[1] && h[1]>h[2] && h[2]>0;
        }"""))
        audio.unlink()
        wait_until(lambda: node.locator('.bandLevel').evaluate_all("fills=>fills.every(e=>e.style.transform==='scaleY(0)')"))
        assert node.locator('.modReading').count()==0
        assert node.get_by_role('button',name='Bypass',exact=True).get_attribute('aria-pressed')=='false'
        handle=node.get_by_role('slider',name='Crossover 1',exact=True)
        rect=handle.bounding_box()
        plot=node.locator('.bandPlot').bounding_box()
        x,y=rect['x']+rect['width']/2,rect['y']+rect['height']*.43
        cdp.send('Emulation.setTouchEmulationEnabled',{'enabled':True})
        for kind,dx in [('touchStart',0),('touchMove',.1),('touchEnd',0)]:
            points=[] if kind=='touchEnd' else [{'x':x+dx*plot['width'],'y':y,'id':1}]
            cdp.send('Input.dispatchTouchEvent',{'type':kind,'touchPoints':points})
        wait_until(lambda: 495<cuts()[0]<503)
        selector.select_option('1')
        field=node.get_by_role('spinbutton',name='Crossover 2 (kHz)',exact=True)
        field.fill('3.2007');field.press('Tab')
        wait_until(lambda: cuts()[1]==3200.7 and field.input_value()=='3.2')
        handle.press('End')
        wait_until(lambda: cuts()[0]==3200.6)
        node.get_by_role('button',name='Remove highest band').press('Enter')
        wait_until(lambda: ports.count()==2)
        assert node.get_by_role('button',name='Remove highest band').is_disabled()
        assert page.evaluate("""!state.patch.links.some(l=>l.from==='qa-bands') &&
            !state.patch.analyzers.find(a=>a.id==='high-meter').source""")
        node.get_by_role('button',name='Add band').press('Enter')
        wait_until(lambda: ports.count()==3)
        count.select_option('16')
        wait_until(lambda: ports.count()==16)
        assert node.evaluate("n=>n.offsetWidth")>compact_width
        assert node.locator('.bandZone').evaluate_all("""zones=>zones.every(zone=>
            zone.offsetWidth>=23 && !zone.querySelector('.bandLegend').hidden)""")
        assert node.locator('.bandHz').evaluate_all("""labels=>labels.every((label,i)=>
            getComputedStyle(label).visibility==='visible' && (!i ||
            labels[i-1].getBoundingClientRect().right<=label.getBoundingClientRect().left))""")
        assert node.get_by_role('button',name='Add band').is_disabled()
        selector.select_option('14')
        assert node.locator('input[data-cut="14"]').is_visible()
        saved=cuts()
        assert all(a<b for a,b in zip(saved,saved[1:]))
        page.evaluate("async()=>{await activateView('panel');await activateView('map');}")
        assert cuts()==saved and ports.count()==16
    finally:
        audio.unlink(missing_ok=True)
        cdp.send('Emulation.setTouchEmulationEnabled',{'enabled':False});cdp.detach()
        page.evaluate("""async()=>{selectNodes([]);await commit(p=>{
            for(const key of Object.keys(p))delete p[key];Object.assign(p,beforeBands);});
            Object.assign(camera,beforeBandView);mapRenderer.viewport.fit(beforeBandView,true);}""")
    print("PASS: measured band levels, crossover drag, precise entry, neighbor limits and 2–16 independent outputs.",flush=True)


def check_shapers(page):
    kinds=['chebyshev','distortion','hardClip','quantizer','wavefolder','transfer','curve']
    page.evaluate("""async()=>{await activateView('map');window.beforeShapers=structuredClone(state.patch);
        window.beforeShaperView={...camera};}""")
    cdp=page.context.new_cdp_session(page)
    def touch(event,xy=None):
        pts=[{'x':xy[0],'y':xy[1],'id':1}] if xy else []
        cdp.send('Input.dispatchTouchEvent',{'type':event,'touchPoints':pts})
    def center(locator):
        return locator.evaluate("e=>{const r=e.getBoundingClientRect();return [r.x+r.width/2,r.y+r.height/2]}")
    def node(kind):
        return page.locator(f'.patchNode:has(.modPanel[data-kind="{kind}"])')
    def frame(kind):
        node(kind).evaluate("""n=>{canvasViews.map.scale=.85;
            mapRenderer.viewport.fit({x:n.offsetLeft-24,y:n.offsetTop-20},true);}""")
    def graph_gestures(kind):
        frame(kind)
        chart=node(kind).locator('svg.curveEditor')
        def points():
            return page.evaluate("k=>state.patch.mods.find(m=>m.kind===k).points",kind)
        def mouse(event,at,count,alt=False):
            cdp.send('Input.dispatchMouseEvent',{'type':event,'button':'left','buttons':0 if event=='mouseReleased' else 1,
                     'clickCount':count,'modifiers':1 if alt else 0,'x':at[0],'y':at[1]})
        def double(at):
            for count in (1,2):
                mouse('mousePressed',at,count)
                mouse('mouseReleased',at,count)
            page.evaluate('edits')
        def drag(at,dy,alt):
            end=(at[0],at[1]+dy)
            mouse('mousePressed',at,1,alt);mouse('mouseMoved',end,1,alt);mouse('mouseReleased',end,1,alt)
            page.evaluate('edits')
        if kind=='segments':
            node(kind).get_by_label('Mode',exact=True).select_option('loop')
            page.evaluate('edits')
        original=points()
        at=chart.evaluate("""s=>{const p=new DOMPoint(6+208*.47,s.viewBox.baseVal.height*.32).matrixTransform(s.getScreenCTM());
            return [p.x,p.y];}""")
        assert not node(kind).get_by_text('Breakpoints',exact=True).count()
        double(at)
        added=points()
        assert len(added)==len(original)+1,(kind,'add',added)
        i=next(i for i,p in enumerate(added) if abs(p['x']-.47)<.015)
        handle=chart.locator('.curvePoint').nth(i)
        drag(center(handle),6,False)
        before=points()
        assert before[i]['y']<added[i]['y'],(kind,'move')
        segment=chart.locator('.curveSegmentHit').nth(i-1)
        line=segment.evaluate("""s=>{const p=s.getPointAtLength(s.getTotalLength()/2).matrixTransform(s.getScreenCTM());
            if(document.elementFromPoint(p.x,p.y)!==s)throw Error('Segment hit target is covered');
            return [p.x,p.y];}""")
        drag(line,-28,True)
        single=points()
        drag(center(handle),15,True)
        both=points()
        for j,p in enumerate(before):
            assert [both[j][k] for k in ('x','y')]==[p[k] for k in ('x','y')],(kind,'Alt moved a point')
            expected=p.get('bend',0)+(.28 if j==i-1 else 0)
            assert abs(single[j].get('bend',0)-expected)<.015,(kind,'single segment',j)
            assert abs(both[j].get('bend',0)-expected+(.15 if j in (i-1,i) else 0))<.015,(kind,'adjacent segments',j)
        double(center(handle))
        assert len(points())==len(original),(kind,'delete')
        double(center(chart.locator('.curvePoint').first))
        assert len(points())==len(original),(kind,'protect endpoint')
        edge=points()
        drag(center(chart.locator('.curvePoint').first),-8,True)
        changed=points()
        assert abs(changed[0]['bend']-edge[0].get('bend',0)-.08)<.015 and edge[1:]==changed[1:],(kind,'endpoint Curve')
        double(at)
        assert len(points())==len(added),(kind,'reinsert')
        if kind=='segments':
            assert page.evaluate("state.patch.mods.find(m=>m.kind==='segments').mode")== 'loop'
    try:
        assert page.locator('.builtins h3',has_text='Shaper').evaluate(
            'h=>[...h.nextElementSibling.children].map(b=>b.dataset.kind)')==kinds
        page.evaluate("""async kinds=>{
            for(let i=0;i<kinds.length;i++)await addMod(kinds[i],{x:1000+320*(i%3),y:800+560*Math.floor(i/3)});
        }""",kinds+['segments','curves'])
        for kind in kinds:
            assert node(kind).locator('.port.input[data-port=target]').count()==1
            assert node(kind).locator('.port.output[data-port=value]').count()==1
            for side,other in [('input','target'),('output','value')]:
                audio=node(kind).locator(f'.port.{side}[data-port=audio]')
                assert audio.count()==1 and audio.bounding_box()['y']+audio.bounding_box()['height']<=node(kind).locator(f'.port.{side}[data-port={other}]').bounding_box()['y']
        endpoints=[page.locator('.patchNode[data-node=IN]'),node('distortion'),node('hardClip'),page.locator('.patchNode[data-node=OUT]')]
        for source,target in zip(endpoints,endpoints[1:]):
            source.locator('.port.output[data-port=audio]').dispatch_event('click')
            target.locator('.port.input[data-port=audio]').dispatch_event('click')
            ids=[source.get_attribute('data-node'),target.get_attribute('data-node')]
            wait_until(lambda:page.evaluate("([from,to])=>state.patch.links.some(l=>l.from===from && l.to===to)",ids))
        frame('hardClip')
        hard=node('hardClip')
        drive=hard.get_by_role('spinbutton',name='Drive (dB)',exact=True)
        trace=hard.locator('.modWave .traceLine')
        assert trace.is_visible() and trace.evaluate('line=>line.getTotalLength()>0')
        before=trace.get_attribute('d')
        drive.fill('17.3');drive.press('Tab')
        wait_until(lambda: trace.get_attribute('d')!=before)
        aa=hard.get_by_role('button',name='Anti-aliasing')
        aa.press('Enter')
        wait_until(lambda: aa.get_attribute('aria-pressed')=='false')
        for kind in ('segments','curves','transfer','curve'):
            graph_gestures(kind)
        curve=node('curve')
        point_fields=curve.locator('.pointSettings')
        point_fields.get_by_label('Point',exact=True).select_option('0')
        endpoint=point_fields.locator('input[data-point=x]')
        endpoint.fill('22.2');endpoint.press('Tab')
        wait_until(lambda:page.evaluate("state.patch.mods.find(m=>m.kind==='curve').points[0].x")==.222)
        bend=point_fields.locator('input[data-point=bend]')
        bend.fill('45.0');bend.press('Tab')
        wait_until(lambda:page.evaluate("state.patch.mods.find(m=>m.kind==='curve').points[0].bend")==.45)
        transfer=node('transfer')
        transfer.evaluate("async n=>{selectNodes([n.dataset.node],n.dataset.node);await renderParams();}")
        transfer.get_by_label('Curve Preset').select_option('Stairs')
        wait_until(lambda: page.evaluate("state.patch.mods.find(m=>m.kind==='transfer').points[0].step"))
        transfer.get_by_label('Draw Tool').select_option('Triangle')
        transfer.get_by_label('Snap',exact=True).select_option('4')
        frame('transfer')
        cdp.send('Emulation.setTouchEmulationEnabled',{'enabled':True})
        chart=transfer.locator('svg.curveEditor')
        xy=chart.evaluate("svg=>{const p=new DOMPoint(6+208*.21,5+(svg.viewBox.baseVal.height-10)*.25).matrixTransform(svg.getScreenCTM());return [p.x,p.y]}")
        touch('touchStart',xy);touch('touchEnd')
        wait_until(lambda:page.evaluate("state.patch.mods.find(m=>m.kind==='transfer').points.some(p=>p.x===.125 && p.y===.75)"))
        # Two sources share a screen position in turn. The second drag must replace the first route.
        for source in ['hardClip','chebyshev']:
            page.evaluate("""async kind=>{
                const mod=k=>state.patch.mods.find(m=>m.kind===k).id;
                await commit(p=>{p.mods.forEach((m,i)=>{p.positions[m.id]={x:2100+i*320,y:1400};});
                    p.positions[mod('curve')]={x:1400,y:900};
                    p.positions[mod(kind)]={x:1040,y:900};});
                canvasViews.map.scale=.60;mapRenderer.viewport.fit({x:1010,y:865},true);
            }""",source)
            start=center(node(source).locator('.port.output[data-port=value]'))
            end=center(curve.locator('.port.input[data-port=target]'))
            for pos,owner in [(start,node(source)),(end,curve)]:
                assert owner.evaluate("(n,p)=>n.contains(document.elementFromPoint(...p)?.closest('.port'))",pos),(pos,source)
            touch('touchStart',start);touch('touchMove',(start[0]+8,start[1]));touch('touchMove',end);touch('touchEnd')
            menu=page.get_by_role('dialog',name='Select a Mapping Target',exact=True)
            menu.locator('button[data-key=input]').press('Enter')
            wait_until(lambda:page.evaluate("""k=>{const id=k=>state.patch.mods.find(m=>m.kind===k).id;
                const routes=(state.patch.modRoutes??[]).filter(r=>r.to===id('curve'));
                return routes.length===1&&routes[0].from===id(k)&&routes[0].key==='input'&&routes[0].depth===1;}""",source))
        page.evaluate("""kinds=>{window.qaShapers=structuredClone(state.patch.mods.filter(m=>kinds.includes(m.kind)));
            window.qaShaperRoute=structuredClone(state.patch.modRoutes.find(r=>r.to===qaShapers.find(m=>m.kind==='curve').id));}""",kinds+['segments','curves'])
        if preview:=os.environ.get('RIGLOOM_SHAPER_PREVIEW'):
            cdp.send('Emulation.setDeviceMetricsOverride',{'width':1820,'height':920,'deviceScaleFactor':1,'mobile':False})
            try:
                page.evaluate("""async kinds=>{
                    await commit(p=>{
                        p.modRoutes=[];p.mods.forEach(m=>{
                            const i=kinds.indexOf(m.kind);if(i<0)return;
                            p.positions[m.id]={x:1008+280*(i%4),y:800+236*Math.floor(i/4)};
                            if(m.kind==='chebyshev')m.order=5;
                            if(m.kind==='distortion')m.driveDb=12;
                            if(m.kind==='wavefolder')m.driveDb=14;
                            if(m.kind==='quantizer')m.stepDb=-10;
                        });});
                    selectNodes([]);canvasViews.map.scale=1;mapRenderer.viewport.fit({x:987,y:780},true);
                    await new Promise(r=>requestAnimationFrame(()=>requestAnimationFrame(r)));
                }""",kinds)
                clip=page.locator('.patchNode:has(.shaperToggle),.patchNode[data-mod-kind="curve"]').evaluate_all("""nodes=>{
                    const boxes=nodes.map(n=>n.getBoundingClientRect());
                    const x=Math.min(...boxes.map(r=>r.left))-12,y=Math.min(...boxes.map(r=>r.top))-10;
                    return {x,y,width:Math.max(...boxes.map(r=>r.right))-x+12,height:Math.max(...boxes.map(r=>r.bottom))-y+10};}""")
                page.screenshot(path=preview,clip=clip)
            finally:
                cdp.send('Emulation.clearDeviceMetricsOverride')
    finally:
        cdp.send('Emulation.setTouchEmulationEnabled',{'enabled':False});cdp.detach()
        page.evaluate("""async()=>{selectNodes([]);await commit(p=>{
            for(const key of Object.keys(p))delete p[key];Object.assign(p,beforeShapers);});
            Object.assign(camera,beforeShaperView);mapRenderer.viewport.fit(beforeShaperView,true);}""")
    print('PASS: all seven Shaper nodes, live transfer plots, precise edits, grid painting and replacing a wired input.',flush=True)


def check_vector_controls(page,work):
    page.evaluate("""async()=>{
        window.vectorBefore=structuredClone(state.patch);
        await commit(p=>{p.controls=[];p.mods=[{...modDefaults('wavetable'),id:'vector-target'}];});
        await activateView('panel');
    }""")
    try:
        for i, mode in enumerate(('xy','4','8')):
            tile=page.locator(f'[data-preset="vector-{mode}"]')
            if mode=='8':
                tile.evaluate("""tile=>{
                    const dataTransfer=new DataTransfer(), canvas=$('surfaceCanvas'), r=canvas.getBoundingClientRect();
                    tile.dispatchEvent(new DragEvent('dragstart',{bubbles:true,dataTransfer}));
                    canvas.dispatchEvent(new DragEvent('drop',{bubbles:true,cancelable:true,dataTransfer,clientX:r.x+24,clientY:r.y+48}));
                    tile.dispatchEvent(new DragEvent('dragend',{bubbles:true,dataTransfer}));
                }""")
            else:
                tile.evaluate("tile=>tile.click()")
            wait_until(lambda: page.evaluate("state.patch.controls.length")==i+1)
        assert page.evaluate("state.patch.controls.every(c=>c.value===0 && c.y===0)")
        cards=page.locator('.vectorWidget')
        assert [cards.nth(i).locator('.vectorAnchor').count() for i in range(3)]==[0,4,8]
        page.evaluate("""async()=>{
            await commit(p=>p.controls.forEach((c,i)=>{c.bounds={x:16+164*i,y:16,width:152,height:184};}));
            panelRenderer.viewport.fit({x:0,y:0},true);
        }""")
        grid=cards.nth(0).locator('.vectorGrid')
        grid.press('ArrowRight');grid.press('ArrowUp')
        position=lambda:page.evaluate("({x:state.patch.controls[0].value,y:state.patch.controls[0].y})")
        wait_until(lambda:position()=={'x':2,'y':2})
        plane=cards.nth(0).locator('.vectorPlane').bounding_box()
        cdp=page.context.new_cdp_session(page)
        try:
            cdp.send('Emulation.setTouchEmulationEnabled',{'enabled':True})
            for event,fx,fy in [('touchStart',.50,.50),('touchMove',.80,.20),('touchEnd',0,0)]:
                pts=[] if event=='touchEnd' else [{'x':plane['x']+fx*plane['width'],'y':plane['y']+fy*plane['height'],'id':1}]
                cdp.send('Input.dispatchTouchEvent',{'type':event,'touchPoints':pts})
            wait_until(lambda:all(56<=v<=64 and v%2==0 for v in position().values()))
        finally:
            cdp.send('Emulation.setTouchEmulationEnabled',{'enabled':False});cdp.detach()
        grid.evaluate("""g=>g.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true,button:0,ctrlKey:true,isPrimary:true,pointerId:7}))""")
        wait_until(lambda:position()=={'x':0,'y':0})
        axis=cards.nth(0).get_by_label('Y',exact=True)
        axis.fill('-33.7');axis.press('Tab')
        wait_until(lambda:position()=={'x':0,'y':-33.7})
        (work / 'automate-vector').touch()
        wait_until(lambda:position()=={'x':75,'y':-33.7})
        assert axis.input_value()=='-33.7'
        page.evaluate("""async()=>{
            await activateView('map');
            const ports=[...document.querySelectorAll('.controllerNode .port.output')];
            if(ports.length!==14)throw Error('Expected 14 mappable vector outputs');
            ports.at(-1).click();document.querySelector('[data-node="vector-target"] .port.input[data-port=mapping]').click();
        }""")
        page.locator('.parameterMenu button[data-key="index"]').press('Enter')
        wait_until(lambda:page.evaluate("state.patch.controls[2].maps[0]?.output===7"))
        assert page.evaluate("""async()=>{
            const c=state.patch.controls[2];
            await request('controlValue',{id:c.id,value:-100,y:0});
            const stored=await request('patch'),edge=graphEdges().find(e=>e.type==='control');
            return stored.mods[0].index===1 && stored.controls[2].y===0 && ioWireName(edge).includes(' · W');
        }""")
        page.evaluate("""async()=>{
            await activateView('panel');
            const xy=state.patch.controls[0],four=state.patch.controls[1],eight=state.patch.controls[2];
            await request('controlValue',{id:xy.id,value:36,y:-33.7});
            await request('controlValue',{id:four.id,value:-62,y:54});
            await request('controlValue',{id:eight.id,value:78,y:12});
            choosePanelItems([]);panelRenderer.viewport.fit({x:0,y:0},true);
        }""")
        wait_until(lambda:cards.nth(2).get_by_label('X',exact=True).input_value()=='78.0')
        page.evaluate("""async()=>{
            const c=state.patch.controls[2];setPanelSelection([c.id],c.id);await renderParams();
            const rows=document.querySelectorAll('.panelMappings .mapRow');
            if(rows.length!==1)throw Error('One vector mapping expected');
            rows[0].querySelector('button').click();await edits;
        }""")
        source=page.get_by_role('combobox',name='Vector Output')
        source.select_option('4')
        wait_until(lambda:page.evaluate('state.patch.controls[2].maps[0].output===4'))
        page.evaluate('choosePanelItems([])')
        if preview:=os.environ.get('RIGLOOM_VECTOR_PREVIEW'):
            clip=cards.evaluate_all("""cards=>{
                const a=cards[0].getBoundingClientRect(),b=cards.at(-1).getBoundingClientRect();
                return {x:a.x-5,y:a.y-5,width:b.right-a.x+10,height:a.height+10};
            }""")
            page.screenshot(path=preview,clip=clip)
    finally:
        page.evaluate("""async()=>{await commit(p=>{for(const k of Object.keys(p))delete p[k];Object.assign(p,vectorBefore);});
            await activateView('map');}""")
    print('PASS: all three vector pads, drag, precise coordinates, reset, independent graph outputs and live feedback.',flush=True)


def check_workspace_toolbar(page):
    assert page.locator('header #new').count()==0
    presets=page.get_by_role('button',name='Presets',exact=True)
    assert presets.evaluate("""async button=>{
        const icon=button.querySelector('i'), image=new Image();
        image.src='icons/library.svg';
        await image.decode();
        return button.textContent.trim()==='Presets' && getComputedStyle(icon).maskImage.includes('library.svg');
    }""")
    session=page.context.new_cdp_session(page)
    try:
        for width in (1480,1101,1024,821,768,430,406):
            session.send("Emulation.setDeviceMetricsOverride",{"width":width,"height":700,"deviceScaleFactor":1,"mobile":False})
            page.evaluate("waitForCanvasPaint()")
            assert page.evaluate("""width=>{
                const rect=s=>document.querySelector(s).getBoundingClientRect();
                const row=['#mapTab','#panelTab','#nodePanels','#dualView','#gridSnap'].map(rect);
                const canvas=rect('#chain'),deck=rect('#canvasDeck'),nav=rect('header nav'),brand=rect('.brand');
                const [presets,save]=['#open','#saveMenuButton'].map(rect);
                const gap=width>=821&&width<=1280?4:7;
                if(presets.height!==32||save.height!==32||presets.top!==save.top||Math.abs(save.left-presets.right-gap)>.01
                    || ['open','saveMenuButton'].some(id=>getComputedStyle($(id)).borderRadius!=='7px'))return false;
                if(innerWidth!==width||row.some((r,i)=>!r.width||r.left<0||r.right>width||
                    Math.abs((r.top+r.bottom-row[0].top-row[0].bottom)/2)>2||(i&&r.left<row[i-1].right)))return false;
                if(canvas.top!==deck.top||canvas.top-rect('header').bottom>17||nav.right>width)return false;
                if(width>820&&(brand.right>row[0].left||row.at(-1).right>nav.left||nav.bottom<=row[0].top))return false;
                if(width<=820&&nav.bottom>row[0].top)return false;
                return width<=1100||(Math.abs(rect('.viewTabs').left-canvas.left)<=1&&Math.abs(row.at(-1).right-canvas.right)<=1);
            }""",width),f'Toolbar alignment at {width}px'
            assert presets.locator('span').is_visible()==(width>495)
            if width==1480 and (preview:=os.environ.get('RIGLOOM_TOOLBAR_PREVIEW')):
                page.screenshot(path=preview,clip={'x':0,'y':0,'width':width,'height':245})
        shelf=page.locator('#libraryToggle')
        shelf.dispatch_event('click')
        assert page.locator('#library').is_visible()
        shelf.dispatch_event('click')
        panel_tab=page.locator('header').get_by_role('button',name='Panel',exact=True)
        assert panel_tab.get_attribute('title').startswith('Panel · ')
        panel_tab.dispatch_event('click')
        assert page.locator('#nodePanels').is_hidden() and page.locator('#panelPane').is_visible()
        page.locator('#dualView').dispatch_event('click')
        assert page.locator('#nodePanels').is_visible() and page.locator('#mapPane').is_visible()
        assert page.locator('#gridSnap').get_attribute('aria-controls')=='surfaceCanvas'
        page.locator('#dualView').dispatch_event('click')
        page.locator('#mapTab').dispatch_event('click')
    finally:
        session.send("Emulation.clearDeviceMetricsOverride")
        session.detach()
    print('PASS: toolbar alignment across seven widths, narrow library drawer and single/dual-view actions.',flush=True)


def check_grid_snap(page):
    snap = page.locator('#gridSnap')
    dual = page.get_by_role('button', name='Split View', exact=True)
    assert dual.evaluate("""async button => {
        const icon = button.querySelector('i'), image = new Image();
        image.src = 'icons/columns-2.svg';
        await image.decode();
        return button.textContent.trim() === '' && getComputedStyle(icon).maskImage.includes('columns-2.svg');
    }""")
    inactive_background = dual.evaluate('b => getComputedStyle(b).backgroundColor')
    blue_background = dual.evaluate("""b => {
        const swatch=document.createElement('span');swatch.style.color='var(--accent)';b.append(swatch);
        const color=getComputedStyle(swatch).color;swatch.remove();return color;
    }""")
    assert inactive_background != blue_background
    assert snap.evaluate("""async button => {
        const previous = button.previousElementSibling;
        const a = previous.getBoundingClientRect(), b = button.getBoundingClientRect();
        const icon = button.querySelector('i'), image = new Image();
        image.src = 'icons/magnet.svg';
        await image.decode();
        return previous.id === 'dualView' && b.left >= a.right && Math.abs(a.top-b.top) < 1
            && button.textContent.trim() === '' && getComputedStyle(icon).maskImage.includes('magnet.svg');
    }""")

    def check(canvas, pressed, map_x, panel_x):
        assert snap.get_attribute('aria-controls') == canvas
        assert snap.get_attribute('aria-pressed') == str(pressed).lower()
        assert page.evaluate('() => [nodePixel(13,0,100),panelPixel(13)]') == [map_x, panel_x]

    check('chain', True, 16, 16)
    active_color = snap.evaluate('b => getComputedStyle(b).color')
    snap.dispatch_event('click')
    check('chain', False, 13, 16)
    assert snap.evaluate('b => getComputedStyle(b).color') != active_color
    page.locator('#panelTab').dispatch_event('click')
    check('surfaceCanvas', True, 13, 16)
    dual.dispatch_event('click')
    assert dual.get_attribute('aria-pressed') == 'true'
    assert page.locator('#mapPane').is_visible() and page.locator('#panelPane').is_visible()
    wait_until(lambda: dual.evaluate('b => getComputedStyle(b).backgroundColor') == blue_background)
    snap.dispatch_event('click')
    check('surfaceCanvas', False, 13, 13)
    page.locator('#chain').evaluate('el => el.focus()')
    check('chain', False, 13, 13)
    snap.dispatch_event('click')
    check('chain', True, 16, 13)
    page.locator('#surfaceCanvas').evaluate('el => el.focus()')
    check('surfaceCanvas', False, 16, 13)
    snap.dispatch_event('click')
    dual.dispatch_event('click')
    assert dual.get_attribute('aria-pressed') == 'false'
    assert page.locator('#mapPane').is_hidden() and page.locator('#panelPane').is_visible()
    wait_until(lambda: dual.evaluate('b => getComputedStyle(b).backgroundColor') != blue_background)
    page.locator('#mapTab').dispatch_event('click')
    check('chain', True, 16, 16)
    print('PASS: split-view icon turns blue with both panes open, and the magnet tracks each canvas independently.', flush=True)


def check_wire_focus(page):
    hit = page.locator('#chain .cableHit[data-from="IN"][data-to="OUT"]')
    canvas_top=page.locator('#chain').bounding_box()['y']
    point = hit.evaluate("""path=>{
        const p=path.getPointAtLength(path.getTotalLength()/2).matrixTransform(path.getScreenCTM());
        return {x:p.x,y:p.y};
    }""")
    cdp = page.context.new_cdp_session(page)
    try:
        cdp.send('Emulation.setTouchEmulationEnabled', {'enabled': True})
        cdp.send('Input.dispatchTouchEvent', {'type': 'touchStart', 'touchPoints': [point]})
        cdp.send('Input.dispatchTouchEvent', {'type': 'touchEnd', 'touchPoints': []})
        page.locator('#chain .cable.selected').wait_for(state='attached')
        assert page.locator('#unlink').is_visible() and page.locator('#chain').bounding_box()['y']==canvas_top
        assert hit.evaluate("""path=>{
            path.focus({preventScroll:true});
            return path.matches(':focus:not(:focus-visible)') && getComputedStyle(path).outlineStyle==='none';
        }"""), 'Pointer focus drew a rectangular outline around the wire'
        page.locator('#chain').press('Tab')
        assert hit.evaluate("""path=>path.matches(':focus-visible') && getComputedStyle(path).outlineStyle==='none'
            && getComputedStyle(path).stroke!=='rgba(0, 0, 0, 0)'"""), 'Keyboard focus should follow the wire'
        page.evaluate('selectNodes([])')
        hit.press('Enter')
        assert hit.evaluate("path=>selectedWire===path.graphLink && path.previousElementSibling.classList.contains('selected')")
    finally:
        cdp.send('Emulation.setTouchEmulationEnabled', {'enabled': False})
        cdp.detach()
        page.evaluate('async()=>{selectNodes([]);await renderParams();}')
    print('PASS: wire selection by pointer and keyboard without a rectangular focus outline.', flush=True)


def check_panel_pan(page):
    # Dispatch input inside the private WebView without moving the system cursor.
    cdp = page.context.new_cdp_session(page)
    def drag(world, start, delta):
        origin = world.bounding_box()
        x,y = start
        dx,dy = delta
        cdp.send('Input.dispatchMouseEvent', {'type':'mouseMoved','buttons':0,'x':x,'y':y})
        cdp.send('Input.dispatchMouseEvent', {'type':'mousePressed','button':'middle','buttons':4,'clickCount':1,'x':x,'y':y})
        try:
            assert world.evaluate("w=>w.closest('.canvasFrame').classList.contains('panning')"), 'Canvas did not capture middle-button drag'
            for fraction in (.1, 1):
                cdp.send('Input.dispatchMouseEvent', {'type':'mouseMoved','button':'middle','buttons':4,'x':x+dx*fraction,'y':y+dy*fraction})
            def moved():
                rect = world.bounding_box()
                return abs(rect['x']-origin['x']-dx)<2 and abs(rect['y']-origin['y']-dy)<2
            try:
                wait_until(moved, 3)
            except TimeoutError:
                raise AssertionError(f'Pan started at {origin} and moved to {world.bounding_box()}, expected delta {delta}')
        finally:
            cdp.send('Input.dispatchMouseEvent', {'type':'mouseReleased','button':'middle','buttons':0,'clickCount':1,'x':x+dx,'y':y+dy})
        assert not page.locator('.canvasFrame.panning').count()

    page.evaluate("""async()=>{
        window.beforePan={patch:structuredClone(state.patch),panel:{...canvasViews.panel},map:{...camera}};
        await activateView('panel');
    }""")
    panel = page.locator('#surfaceCanvas')
    world = panel.locator('.surfaceWorld')
    try:
        box = panel.bounding_box()
        drag(world, (box['x']+box['width']/2,box['y']+box['height']/2), (38,-31))
        page.evaluate("""async()=>{
            await commit(p=>p.controls.push({id:'pan-knob',name:'Pan test',type:'knob',value:37,min:0,max:100,maps:[],
                bounds:{x:48,y:64,width:132,height:144}}));
            $('dualView').click();
            const rect=$('surfaceCanvas').getBoundingClientRect();
            panelRenderer.viewport.zoomAt(rect.left+4,rect.top+4,-100);
            await activateView('map');
        }""")
        knob = panel.locator('[data-control="pan-knob"] .faceInput').bounding_box()
        x,y = knob['x']+knob['width']/2, knob['y']+knob['height']/2
        assert page.evaluate("([x,y])=>!!document.elementFromPoint(x,y)?.closest('[data-control=\"pan-knob\"] .faceInput')",[x,y])
        graph = page.locator('.graphWorld')
        map_origin = graph.bounding_box()
        before = page.evaluate("JSON.stringify([state.patch,[...panelSelection]])")
        drag(world, (x,y), (panel.bounding_box()['x']-x-12,35))
        assert page.evaluate("view==='panel' && canvasViews.panel.scale===1.25")
        assert graph.bounding_box()==map_origin
        assert page.evaluate("JSON.stringify([state.patch,[...panelSelection]])")==before
        panel_origin = world.bounding_box()
        box = page.locator('#chain').bounding_box()
        drag(graph, (box['x']+box['width']/2,box['y']+box['height']/2), (-28,24))
        assert world.bounding_box()==panel_origin
        page.evaluate("""async()=>{
            await activateView('panel');
            const canvas=$('surfaceCanvas'),v=canvasViews.panel;
            v.scale=1;
            panelRenderer.viewport.fit({x:0,y:0},true);
            canvas.dispatchEvent(new WheelEvent('wheel',{deltaX:-352,deltaY:-264,bubbles:true,cancelable:true}));
            if(Math.abs(v.x+352)>1||Math.abs(v.y+264)>1)throw Error('Panel stopped at the origin');
            const preset=surfacePresets.find(p=>p.key==='knob-vertical-uni');
            await addSurfacePreset(preset);
            const id=controlId,rect=()=>panelItem(state.patch,id).bounds;
            if(rect().x>=0||rect().y>=0)throw Error('Panel insertion ignored the visible area');
            const {x,y}=rect();
            setPanelSelection([id,'pan-knob'],id);
            await nudgePanelItems(-1,-1,false);
            const step=snapGrid.panel?gridStep:1;
            const other=panelItem(state.patch,'pan-knob').bounds;
            if(rect().x!==x-step||rect().y!==y-step||other.x-rect().x!==48-x||other.y-rect().y!==64-y)
                throw Error('Panel group movement changed spacing across the origin');
            await addSurfacePreset(preset,{x:-82016,y:94984});
            const far=panelItem(state.patch,controlId).bounds;
            if(far.x!==-82016||far.y!==94984)throw Error('Panel still clamps to its old coordinate range');
        }""")
    finally:
        cdp.detach()
        page.evaluate("""async()=>{
            if(dualView)$('dualView').click();
            await activateView('panel');
            await commit(p=>Object.assign(p,beforePan.patch));
            Object.assign(canvasViews.panel,beforePan.panel);panelRenderer.viewport.fit(canvasViews.panel,true);
            await activateView('map');Object.assign(camera,beforePan.map);mapRenderer.viewport.fit(camera,true);
        }""")
    print('PASS: Panel pan, signed placement and group movement, zoom and independent dual-view canvases.', flush=True)


def check_panel_text(page):
    page.evaluate("""async()=>{
        window.beforeText=structuredClone(state.patch);
        await activateView('panel');
    }""")
    try:
        shelf=page.locator('#controlPresets')
        canvas=page.locator('#surfaceCanvas')
        shelf.get_by_role('button',name='Add Label',exact=True).dispatch_event('click')
        line=canvas.locator('input.panelTextInput')
        line.fill('Drum <A&B>')
        line.press('Enter')
        wait_until(lambda:canvas.locator('.panelLabel .textBody').text_content()=='Drum <A&B>')
        canvas.locator('.panelLabel .widgetTitle').dispatch_event('dblclick')
        line.fill('Drum Bus')
        line.press('Enter')
        shelf.get_by_role('button',name='Add Comment',exact=True).dispatch_event('click')
        body=canvas.locator('textarea.panelTextInput')
        body.fill('第一行')
        body.press('End')
        body.press('Enter')
        body.press('Control+Enter')
        inspector=page.locator('#params textarea')
        wait_until(lambda:inspector.input_value()=='第一行\n')
        comment='第一行\nMix <50% & stereo>'
        inspector.fill(comment)
        wait_until(lambda:canvas.locator('.panelComment .textBody').text_content()==comment)
        page.evaluate("""async()=>{
            const original=state.patch.texts.find(t=>t.kind==='comment');
            await insertPanelItems({duplicate:true});
            const copy=state.patch.texts.find(t=>t.id===controlId);
            if(copy.id===original.id || copy.text!==original.text)throw Error('Comment copy');
            await deletePanelItems([copy.id]);
            const label=state.patch.texts.find(t=>t.kind==='label');
            choosePanelItems([label.id],label.id);
            await nudgePanelItems(0,-20,true);
            if(panelItem(state.patch,label.id).bounds.height!==24)throw Error('Compact label height');
            window.qaPanelTexts=structuredClone(state.patch.texts);
        }""")
    finally:
        page.evaluate("""async()=>{await commit(p=>{for(const k of Object.keys(p))delete p[k];Object.assign(p,beforeText);});
            await activateView('map');}""")
    print('PASS: Label and Comment insertion, inline editing, line breaks, inspector, duplication and compact resizing.',flush=True)


def check_analysis_plots(page,work):
    audio=work/"band-monitor"
    page.evaluate("""async()=>{
        window.beforePlots=structuredClone(state.patch);
        await activateView('panel');
        for(const kind of ['oscilloscope','spectrum','peak','peak-vertical','monoPeak','monoPeak-vertical','loudness-vertical','loudness']){
            const tile=document.querySelector('[data-preset="analyzer-'+kind+'"]');
            if(analyzerTypes[kind]?.plot){
                const svg=tile.querySelector('.analysisPlot svg');
                if(!svg || svg.getBoundingClientRect().width<tile.clientWidth/2 || !svg.querySelector('.plotLeft').getTotalLength())
                    throw Error(kind+' thumbnail has no visible trace');
            }
            tile.click();await edits;
        }
        await commit(p=>{for(const a of p.analyzers)a.source='IN';});
    }""")
    try:
        audio.touch()
        wait_until(lambda:page.evaluate("""()=>{
            const plots=[...document.querySelectorAll('#surfaceCanvas .analysisPlot')];
            if(plots.length!==2)return false;
            const trace=p=>p.querySelector('.plotLeft').getAttribute('d');
            return plots.every(p=>trace(p).length>700) && plots[0].querySelector('.plotRight').getAttribute('d').length>700
                && plots[1].querySelector('.plotFill').getAttribute('d').endsWith('Z')
                && plots[1].querySelectorAll('.plotLabel').length===5;
        }"""))
        wait_until(lambda:page.evaluate("""()=>{
            const meters=[...document.querySelectorAll('#surfaceCanvas .analysisFace')];
            return meters.length===6&&meters.every(face=>[...face.querySelectorAll('.analysisValue')]
                .every(v=>Number.isFinite(parseFloat(v.textContent))));
        }"""))
        page.evaluate("""async()=>{
            const meters=state.patch.analyzers, face=id=>document.querySelector('[data-control="'+id+'"] .analysisFace');
            for(const vertical of meters.filter(a=>a.orientation==='vertical')){
                const horizontal=meters.find(a=>a.kind===vertical.kind && !a.orientation);
                const rows=face(vertical.id).querySelectorAll('.analysisRow');
                for(const [index,row] of [...rows].entries()){
                    const track=row.querySelector('.analysisTrack'),rail=track.getBoundingClientRect(),fill=track.firstChild.getBoundingClientRect();
                    if(rail.height<=rail.width || fill.height<=0 || Math.abs(fill.bottom-rail.bottom)>1)
                        throw Error('Expected a live bottom-anchored bar');
                    if(row.querySelector('.analysisValue').textContent!==face(horizontal.id).querySelectorAll('.analysisValue')[index].textContent)
                        throw Error('Horizontal and vertical readings differ');
                }
            }
            const [first,second]=state.patch.analyzers.filter(a=>a.kind==='loudness');
            const readings=id=>[...document.querySelector('[data-control="'+id+'"]').querySelectorAll('.analysisRow:not([hidden])')]
                .map(row=>row.querySelector('.analysisChannel').textContent).join('');
            async function select(id){choosePanelItems([id],id);await renderParams();}
            await select(first.id);
            const checks=[...document.querySelectorAll('#params .meterRows input')];
            if(checks.length!==3 || !checks.every(c=>c.checked))throw Error('Missing default loudness readings');
            for(const [index,expected] of [[2,'MS'],[0,'S'],[1,''],[2,'I']]){
                checks[index].click();await edits;
                if(readings(first.id)!==expected || readings(second.id)!=='MSI')throw Error('Independent row visibility');
            }
            await select(second.id);await select(first.id);
            if([...document.querySelectorAll('#params .meterRows input')].map(c=>c.checked).join()!=='false,false,true')
                throw Error('Meter inspector lost the configured selection');
            const stored=(await request('patch')).analyzers.find(a=>a.id===first.id);
            if(stored.showM!==false || stored.showS!==false || stored.showI!==true || stored.source!=='IN')
                throw Error('Meter configuration did not reach the host');
        }""")
        page.evaluate("""async()=>{
            await commit(p=>{for(const a of p.analyzers)a.source='';});
            if([...document.querySelectorAll('#surfaceCanvas .plotLeft')].some(p=>p.getAttribute('d')))
                throw Error('Disconnected analyzer retains a live plot');
        }""")
    finally:
        audio.unlink(missing_ok=True)
        page.evaluate("""async()=>{await commit(p=>{for(const k of Object.keys(p))delete p[k];Object.assign(p,beforePlots);});
            await activateView('map');}""")
    print("PASS: Oscilloscope and Spectrum library actions, stereo traces, spectrum and disconnect.",flush=True)
    print("PASS: live Mono Peak, Integrated, all rows hidden, and independent loudness visibility per instance.",flush=True)


def check_panel_percentages(page):
    page.evaluate("""async()=>{
        window.beforePercent=structuredClone(state.patch);await activateView('panel');
        await commit(p=>{p.mods??=[];p.mods.push({...modDefaults('filter'),id:'range-filter',
            cutoffHz:3456.7,resonance:.37,inputGainDb:6});});
        await addSurfacePreset(surfacePresets.find(p=>p.key==='knob-vertical-uni'));
    }""")
    form=page.locator('#params')
    polarity=form.get_by_label('Polarity',exact=True)
    low=form.get_by_label('Minimum (%)',exact=True)
    high=form.get_by_label('Maximum (%)',exact=True)
    current=form.get_by_label('Current Value (%)',exact=True)
    def enter(field,text):
        field.fill(text);field.press('Tab');page.evaluate('edits')
    try:
        assert not page.locator('.presetTile[data-preset$="-bi"]').count()
        assert not low.count() and not high.count() and not current.count()
        page.evaluate("chooseMappedParameter(controlId,'range-filter',250,250)")
        page.locator('.parameterMenu button[data-key="cutoffHz"]').press('Enter')
        page.evaluate('edits')
        assert page.evaluate("request('patch').then(p=>modById('range-filter',p).cutoffHz)")==3456.7
        form.get_by_role('button',name='Add Target',exact=True).press('Enter')
        form.get_by_label('Target Node',exact=True).select_option('range-filter')
        target=form.get_by_label('Target Parameter',exact=True)
        for key in ('inputGainDb','resonance'):
            target.select_option(key);page.evaluate('edits')
            assert page.evaluate("""async()=>{
                const p=await request('patch'),m=modById('range-filter',p);
                return panelItem(p,controlId).maps.length===2&&m.cutoffHz===3456.7&&m.resonance===.37&&m.inputGainDb===6;
            }""")
        enter(form.get_by_label('Start (%)',exact=True),'100')
        enter(form.get_by_label('End (%)',exact=True),'0')
        cutoff=form.locator('.mapRow').first
        minimum=cutoff.get_by_label('Min (%)',exact=True)
        assert not form.locator('.mappingEditor').get_by_label('Min (%)',exact=True).count()
        enter(minimum,'20')
        assert page.evaluate("""async()=>{
            const c=panelItem(state.patch,controlId);
            for(const value of [0,50,100]){
                await request('controlValue',{id:c.id,value});
                const m=modById('range-filter',await request('patch'));
                if(Math.abs(m.cutoffHz-20*1000**(.2+.008*value))>1e-5||
                   Math.abs(m.resonance-(1-value/100))>1e-6)return false;
            }
            await request('controlValue',{id:c.id,value:c.value});
            return true;
        }""")
        polarity.select_option('bipolar');page.evaluate('edits')
        assert float(minimum.input_value())==-60
        cutoff.get_by_text('Edit',exact=True).press('Enter')
        enter(form.get_by_label('End (%)',exact=True),'50')
        assert page.evaluate("""()=>{const [a,b]=panelItem(state.patch,controlId).maps;
            return a.low===.1&&a.high===.5&&b.low===1&&b.high===0;}""")
        page.evaluate("""async()=>{await addSurfacePreset(surfacePresets.find(p=>p.key==='slider-horizontal-uni'));}""")
        assert polarity.input_value()=='unipolar' and low.input_value()=='0.0'
        enter(current,'37.4')
        polarity.select_option('bipolar');page.evaluate('edits')
        assert low.input_value()=='-100.0' and high.input_value()=='100.0'
        assert current.input_value()=='-25.2'
        enter(low,'-31173518.9');enter(high,'68623261.7')
        assert low.input_value()=='-100.0' and high.input_value()=='100.0'
        enter(low,'21.5');enter(high,'53.7');enter(current,'9955')
        assert current.input_value()=='53.7' and page.locator('.widget.selected output').text_content()=='53.7%'
        enter(low,'-82.4');enter(current,'-90')
        assert low.input_value()=='-82.4' and current.input_value()=='-82.4'
        enter(high,'-99');assert high.input_value()=='-82.3'
        polarity.select_option('unipolar');page.evaluate('edits')
        assert float(low.input_value())>=0 and low.get_attribute('min')=='0'
        assert page.evaluate("""()=>{const c=panelItem(state.patch,controlId);
            return !c.bipolar&&Math.abs(c.min-8.8)<1e-10&&Math.abs(c.max-8.85)<1e-10&&c.value===c.min;}""")
        page.evaluate("""async()=>{await addSurfacePreset(surfacePresets.find(p=>p.key==='slider-horizontal-uni'));}""")
        enter(low,'-999');assert low.input_value()=='0.0'
        high.fill('65.3');high.press('Tab');page.evaluate('edits')
        # A large scrub in either direction must stop at a finite bound.
        session=page.context.new_cdp_session(page)
        try:
            session.send('Emulation.setTouchEmulationEnabled',{'enabled':True})
            for field,dy,expected in [(high,-160,'100.0'),(low,210,'0.0')]:
                rect=field.bounding_box();x=rect['x']+rect['width']/2;y=rect['y']+rect['height']/2
                for event,points in [('touchStart',[{'x':x,'y':y}]),('touchMove',[{'x':x,'y':y+dy}]),('touchEnd',[])]:
                    session.send('Input.dispatchTouchEvent',{'type':event,'touchPoints':points})
                wait_until(lambda:field.input_value()==expected)
        finally:
            session.send('Emulation.setTouchEmulationEnabled',{'enabled':False});session.detach()
        print("PASS: bounded bipolar and unipolar percentages, numeric entry, dragging and current value.",flush=True)
    finally:
        page.evaluate("""async()=>{await commit(p=>{for(const k of Object.keys(p))delete p[k];Object.assign(p,beforePercent);});
            await activateView('map');}""")


def check_grouped_controls(page):
    page.evaluate("""async()=>{
        window.beforeGroups=structuredClone(state.patch);
        await commit(p=>{p.controls=[];p.controlGroups=[];p.mods=['channel-target','channel-peer'].map(id=>({...modDefaults('wavetable'),id}));});
        await activateView('panel');
    }""")
    try:
        for kind in ('knob','button','slider'):
            for count in (2,4):
                tile=page.locator(f'[data-preset="{kind}-{count}"]')
                assert tile.locator('.controlFace').count()==count
                tile.evaluate("tile=>tile.click()")
                page.evaluate("edits")
                assert page.evaluate("""n=>{
                    const group=state.patch.controlGroups.at(-1),card=document.querySelector('.channelGroup.selected');
                    return group.members.length===n && card?.querySelectorAll('.faceInput').length===n &&
                           group.members.every(id=>controlOutputs().some(port=>port.controlId===id));
                }""",count)
        assert page.locator('.channelGroup').count()==6
        assert page.locator('#surfaceCanvas .widget').count()==6
        assert page.evaluate("controlOutputs().length")==18
        slider=page.locator('.channelGroup').nth(5).locator('.faceInput').nth(3)
        slider.evaluate("""input=>{input.focus();input.value='64.2';input.dispatchEvent(new Event('input',{bubbles:true}));}""")
        wait_until(lambda:page.evaluate("state.patch.controlGroups[5].members.map(id=>panelItem(state.patch,id).value).join()")=="0,0,0,64.2")
        slider.evaluate("""input=>input.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true,button:0,isPrimary:true,ctrlKey:true,pointerId:7}))""")
        wait_until(lambda:page.evaluate("state.patch.controlGroups[5].members.every(id=>panelItem(state.patch,id).value===0)"))
        button=page.locator('.channelGroup').nth(3)
        button.locator('.faceInput').nth(2).press('Enter')
        wait_until(lambda:page.evaluate("state.patch.controlGroups[3].members.map(id=>panelItem(state.patch,id).value).join()")=="0,0,100,0")
        page.evaluate("""async()=>{
            const group=state.patch.controlGroups[1];
            await editIoItem(group.members[2]);
        }""")
        assert not page.locator('#editValue').count()
        page.evaluate("""async()=>{
            const c=panelItem(state.patch,state.patch.controlGroups[1].members[2]);
            await setLive(c,37.4,()=>panelRenderer.update());
        }""")
        wait_until(lambda:page.evaluate("state.patch.controlGroups[1].members.map(id=>panelItem(state.patch,id).value).join()")=="0,0,37.4,0")
        page.evaluate("""async()=>{
            await activateView('map');
            const id=state.patch.controlGroups[1].members[2];
            const port=[...document.querySelectorAll('.controllerNode .port.output')].find(p=>p.dataset.channel===id);
            port.click();document.querySelector('[data-node="channel-target"] .port.input[data-port=mapping]').click();
        }""")
        page.locator('.parameterMenu button[data-key="index"]').press('Enter')
        wait_until(lambda:page.evaluate("state.patch.controlGroups[1].members.map(id=>panelItem(state.patch,id).maps.length).join()")=="0,0,1,0")
        page.evaluate("""()=>{
            const id=state.patch.controlGroups[1].members[1];
            document.querySelector('.controllerNode [data-channel="'+id+'"]').click();
            document.querySelector('[data-node="channel-peer"] .port.input[data-port=mapping]').click();
        }""")
        page.locator('.parameterMenu button[data-key="index"]').press('Enter')
        assert page.evaluate("""async()=>{
            await edits;
            const ids=state.patch.controlGroups[1].members;
            await request('controlValue',{id:ids[1],value:81.2});
            await request('controlValue',{id:ids[2],value:37.4});
            const p=await request('patch'),v=id=>p.mods.find(m=>m.id===id).index;
            return Math.abs(v('channel-target')-.374)<.0001 && Math.abs(v('channel-peer')-.812)<.0001;
        }""")
        page.evaluate("""async()=>{
            const group=state.patch.controlGroups[1];await editIoItem(group.members[2]);
            const width=group.bounds.width;await nudgePanelItems(1,1,true);
            if(panelItem(state.patch,group.id).bounds.width<=width)throw Error('Group resize must move all channel faces together');
            await insertPanelItems({duplicate:true});
            const copy=state.patch.controlGroups.at(-1);
            if(copy.members.some(id=>group.members.includes(id))||panelItem(state.patch,copy.members[2]).value!==37.4||
               panelItem(state.patch,copy.members[2]).maps.length!==1)throw Error('Channel copy lost its identities or settings');
            await deletePanelItems([copy.id]);
            if(copy.members.some(id=>panelItem(state.patch,id))||controlOutputs().length!==18)throw Error('Dangling channel');
        }""")
    finally:
        page.evaluate("""async()=>{await commit(p=>{for(const k of Object.keys(p))delete p[k];Object.assign(p,beforeGroups);});await activateView('map');}""")
    print("PASS: six grouped control presets, 18 independent outputs, channel operation, routing, duplication and deletion.",flush=True)


def check_panel_labels(page):
    page.evaluate("""async () => {
        const before=structuredClone(state.patch);
        await activateView('panel');
        try {
            for(const preset of surfacePresets.filter(p=>p.type!=='region'))await addSurfacePreset(preset);
            $('library').classList.add('open');
            await document.fonts.ready;
            const shelf=$('controlPresets'),canvas=$('surfaceCanvas');
            for(const root of [shelf,canvas]){
                if(!root.querySelector('.zeroTick') || root.querySelector('.controlFace text'))
                    throw Error('Control scales must use tick marks without fixed numeric labels');
                const rows=[...root.querySelectorAll('.analysisFace:not(.verticalMeter) .analysisRow')];
                if(rows.map(r=>r.querySelector('.analysisChannel').textContent).join('')!=='LRMonoMSI')
                    throw Error('Missing meter channel identifiers');
                for(const row of rows){
                    const label=row.querySelector('.analysisChannel').getBoundingClientRect();
                    const rail=row.querySelector('.analysisTrack').getBoundingClientRect();
                    if(rail.width<=0 || label.right>rail.left || Math.abs((label.top+label.bottom-rail.top-rail.bottom)/2)>1)
                        throw Error('Meter identifier must align with the left side of its rail');
                }
                const columns=[...root.querySelectorAll('.verticalMeter .analysisRow')];
                if(columns.map(c=>c.querySelector('.analysisChannel').textContent).join('')!=='LRMonoMSI')
                    throw Error('Missing vertical meter channels');
                for(const column of columns){
                    const bounds=selector=>column.querySelector(selector).getBoundingClientRect();
                    const rail=bounds('.analysisTrack'),label=bounds('.analysisChannel'),value=bounds('.analysisValue');
                    if(rail.height<=rail.width || label.top<rail.bottom-1 || value.bottom>rail.top+1 ||
                        Math.abs((label.left+label.right-rail.left-rail.right)/2)>1)
                        throw Error('Vertical meter labels must align above and below their rails');
                }
            }
            for(const preset of surfacePresets.filter(p=>p.type==='analyzer')){
                const tile=shelf.querySelector('[data-preset="'+preset.key+'"]');
                const namedPlot=document.body.dataset.skin==='graphite'&&analyzerTypes[preset.kind].plot;
                if(tile.innerText.includes(preset.title)!==!!namedPlot||!tile.title.includes(preset.title)||!tile.getAttribute('aria-label')?.includes(preset.title))
                    throw Error('Meter preview captions and accessible names');
            }
            const analyzerTitles=canvas.querySelectorAll('.analyzerWidget .widgetTitle').length;
            if(analyzerTitles!==9)throw Error('Expected 9 Analyzer titles, found '+analyzerTitles);
            if(![...canvas.querySelectorAll('.widget output')].every(e=>e.textContent.trim()!==''))throw Error('Missing panel readouts');
        } finally {
            await commit(p=>{for(const key of Object.keys(p))delete p[key];Object.assign(p,before);});
            $('library').classList.remove('open');await activateView('map');
        }
    }""")
    print("PASS: control scale marks, meter labels, live readouts and accessible preset names.",flush=True)


def check_routing_menus(page, ids):
    page.evaluate("""async ([original,peer])=>{
        const chain=$('chain'),node=id=>chain.querySelector('[data-node="'+CSS.escape(id)+'"] .nodeTitle');
        function menu(target){
            const r=target.getBoundingClientRect();
            target.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:r.left+2,clientY:r.top+2}));
            return new Map([...graphMenu.querySelectorAll('[role=menuitem]')].map(b=>[b.firstElementChild.textContent,b]));
        }
        function check(ok,message){if(!ok)throw Error(message);}
        function allSelected(){return nodeSelection.size===chain.querySelectorAll('.patchNode').length
            && nodeSelection.size===chain.querySelectorAll('.patchNode.selected').length;}
        const canvas=chain.querySelector('.graphWorld');
        selectNodes([]);menu(canvas).get('Select All').click();check(allSelected(),'Select every routing node');
        selectNodes([]);chain.dispatchEvent(new KeyboardEvent('keydown',{key:'a',ctrlKey:true,bubbles:true,cancelable:true}));
        check(allSelected(),'Ctrl+A on routing canvas');
        check(menu(canvas).has('Delete'),'Multiple editable nodes can be deleted from the canvas menu');
        selectNodes(['IN','OUT',systemId('controller'),systemId('analyzer')]);
        check(!menu(node('IN')).has('Delete'),'Fixed endpoints cannot be removed');
        await activateView('panel');
        const panel=menu($('surfaceCanvas').querySelector('.surfaceWorld'));
        check([...panel.keys()].join(',')==='Copy,Paste,Duplicate,Delete,Select All','Panel context menu');
        closeGraphMenu();await activateView('map');
        await commit(p=>{
            p.controls[0].maps.push({...p.controls[0].maps[0],node:peer});
            p.modRoutes.push({...p.modRoutes[0],to:peer});
            p.midiLinks.push({from:original,to:peer});
        });
        selectNodes([original]);
        const pluginMenu=menu(node(peer));
        check([...pluginMenu.keys()].join(',')==='Add to Panel,Copy,Paste,Duplicate,Delete,Select All','Plug-in context menu');
        check(nodeSelection.has(peer)&&!nodeSelection.has(original),'Context menu targets the clicked plug-in');
        pluginMenu.get('Delete').click();await edits;
        const p=await request('patch'),slots=state.chain;
        check(slots.some(s=>s.id===original)&&!slots.some(s=>s.id===peer),'Only the clicked plug-in is removed');
        check(![...p.links,...p.midiLinks,...p.modRoutes].some(r=>r.from===peer||r.to===peer)
            && !p.controls.some(c=>c.maps.some(m=>m.node===peer)),'Remove dead connections and mappings');
        const modMenu=menu(node('lfo'));modMenu.get('Copy').click();await edits;
        menu(node('lfo')).get('Duplicate').click();await edits;
        const [clone]=nodeSelection;check(clone!=='lfo'&&modById(clone)?.kind==='lfo','Duplicate the module');
        menu(node(clone)).get('Duplicate').click();await edits;
        const [secondClone]=nodeSelection;selectNodes([clone,secondClone,'IN']);
        menu(node(clone)).get('Delete').click();await edits;
        check(!modById(clone)&&!modById(secondClone)&&node('IN'),'Remove the selected modules and retain IN');
        menu(canvas).get('Paste').click();await edits;
        check(!modById(clone)&&modById('lfo')&&modById([...nodeSelection][0])?.kind==='lfo','Paste copied module after deleting duplicate');
    }""", ids)
    print('PASS: routing and panel menus, Select All, plug-in deletion with mappings, module copy, duplicate, delete and paste.', flush=True)


def check_alt_disconnect(page, fx):
    page.evaluate("""async fx=>{
        const before=structuredClone(state.patch),viewBefore={...camera},box=$('chain');
        const hits=()=>[...box.querySelectorAll('.cableHit')];
        const click=(hit,altKey,point)=>hit.dispatchEvent(new MouseEvent('click',{
            bubbles:true,cancelable:true,button:0,altKey,detail:point?1:0,clientX:point?.x,clientY:point?.y}));
        async function checkRemoved(path,clicked=path,point){
            const key=edgeKey(path.graphLink);
            const expected=graphEdges().map(edgeKey).filter(k=>k!==key).sort();
            click(clicked,true,point);await edits;
            if(JSON.stringify(graphEdges().map(edgeKey).sort())!==JSON.stringify(expected))
                throw Error('Alt-click must remove only '+key);
        }
        try {
            await commit(p=>{
                const second=p.modRoutes[1],first=p.controls[0].maps[0];
                p.controls[0].maps.push({...first,key:second.key,label:second.label});
                p.mods.push({...modDefaults('ad'),id:'alt-gate',gates:['follow']});
                for(const id of ['IN','OUT',...p.mods.map(m=>m.id)])p.positions[id]={x:1500,y:900};
                p.controllerPosition={x:16,y:48};p.positions[fx]={x:Math.min(560,box.clientWidth-100),y:40};
            });
            camera.scale=1;mapRenderer.viewport.fit({x:0,y:0},true);
            const [target,upper]=hits().filter(h=>h.graphLink.type==='control');
            let point;
            for(let i=5;i<95;i++){
                const at=target.getPointAtLength(target.getTotalLength()*i/100).matrixTransform(target.getScreenCTM());
                if(document.elementFromPoint(at.x,at.y)===upper){point=at;break;}
            }
            if(!point)throw Error('Expected overlapping hit areas for two parameter mappings');
            const midi=hits().find(h=>h.graphLink.type==='midi');
            click(midi,false);await checkRemoved(target,upper,point);
            if(edgeKey(selectedWire)!==edgeKey(midi.graphLink))throw Error('Alt-click changed the other selected wire');
            for(const type of [undefined,'midi','mod','gate','listen','analysis'])
                await checkRemoved(hits().find(h=>h.graphLink.type===type));
        } finally {
            await commit(p=>{for(const k of Object.keys(p))delete p[k];Object.assign(p,before);});
            Object.assign(camera,viewBefore);mapRenderer.viewport.fit(viewBefore,true);
            selectNodes([fx],fx);await renderParams();
        }
    }""", fx)
    print('PASS: Alt-click disconnects only the picked routing wire, including overlapping control mappings.', flush=True)


def check_plugin_connections(page):
    page.evaluate("""()=>{window.beforeConnections=structuredClone(state.patch);window.peerPlugin=null;}""")
    try:
        ids=page.evaluate("""async()=>{
            const fx=state.chain[0].id,module=state.modules.find(m=>m.Path.endsWith('RigLoom.vst3'));
            const types=await request('inspect',{path:module.Path});
            await add(module.Path,types.find(t=>!t.instrument),{x:1344,y:512});
            const peer=window.peerPlugin=state.chain.at(-1).id;
            const params=(await destinationParameters(fx)).filter(p=>p.automatable!==false);
            await commit(p=>{
                p.mods=[{...modDefaults('lrSplit'),id:'split',name:'Stereo Split'},
                    {...modDefaults('lfo'),id:'lfo',name:'Duck LFO'},
                    {...modDefaults('follower'),id:'follow',name:'Envelope Follower',listen:fx}];
                p.links=[{from:'IN',to:'split'},{from:'split',fromPort:1,to:fx},{from:fx,to:peer},{from:fx,to:'OUT'}];
                p.midiLinks=[{from:'IN',to:fx},{from:fx,to:peer}];
                p.modRoutes=params.slice(0,2).map(t=>({from:'lfo',to:fx,key:t.key,label:t.name,depth:.25}));
                p.controls=[{id:'pad',type:'vector',name:'Position',vectorMode:'xy',min:-100,max:100,value:0,y:0,
                    maps:[{node:fx,key:params[0].key,label:params[0].name,output:1,low:0,high:1}]}];
                p.analyzers=[{id:'meter',kind:'peak',name:'Output Meter',source:fx,bounds:{x:16,y:16,width:160,height:90}}];
            });
            selectNodes([fx],fx);await renderParams();return [fx,peer];
        }""")
        groups=page.locator('#params .pluginConnections')
        def entries(group):
            return groups.nth(group).locator('li[data-signal]').evaluate_all(
                'rows=>rows.map(r=>[r.children[0].textContent,r.children[1].textContent])')
        assert groups.locator('h3').all_text_contents()==['Inputs','Outputs']
        assert page.locator('#inspectorTitle').text_content()=='Plugin Connections'
        assert page.locator('#params input[type=search],#params input[type=range]').count()==0
        assert page.locator('#inspectorEditor').is_visible()
        assert entries(0)==[['Stereo Split · Right','Audio'],['IN','MIDI'],['Duck LFO','Modulation ×2'],
                            ['Controller · Position · Y','Control Mapping']]
        assert entries(1)==[['02 - RigLoom','Audio'],['OUT','Audio'],['02 - RigLoom','MIDI'],
                            ['Envelope Follower','Audio Tap'],['Analyzer · Output Meter','Audio Tap']]
        check_alt_disconnect(page, ids[0])
        if preview:=os.environ.get('RIGLOOM_CONNECTIONS_PREVIEW'):
            clip=groups.evaluate_all("""items=>{const a=items[0].getBoundingClientRect(),b=items[1].getBoundingClientRect();
                return {x:a.left,y:a.top,width:a.width,height:b.bottom-a.top};}""")
            page.screenshot(path=preview,clip=clip)
        page.evaluate("async()=>{await editInspector(p=>{p.modRoutes.pop();});}")
        assert ['Duck LFO','Modulation'] in entries(0)
        page.evaluate("async id=>{selectNodes([id],id);await renderParams();}",ids[1])
        assert entries(0)==[['01 - RigLoom','Audio'],['01 - RigLoom','MIDI']]
        assert groups.nth(1).locator('li').inner_text()=='No connections'
        page.evaluate("""async id=>{await commit(p=>{p.links=p.links.filter(l=>l.to!==id);
            p.midiLinks=p.midiLinks.filter(l=>l.to!==id);});}""",ids[1])
        assert groups.nth(0).locator('li').inner_text()=='No connections'
        page.evaluate("""async ids=>{await commit(p=>p.links.push({from:ids[0],to:ids[1]}));}""",ids)
        assert entries(0)==[['01 - RigLoom','Audio']]
        check_routing_menus(page, ids)
    finally:
        page.evaluate("""async()=>{selectNodes([]);
            const index=state.chain.findIndex(s=>s.id===peerPlugin);
            if(index>=0){state.chain=await request('remove',{index});state.patch=await request('patch');}
            await commit(p=>{for(const k of Object.keys(p))delete p[k];Object.assign(p,beforeConnections);});}""")
    print('PASS: plug-in inputs and outputs, named split and vector ports, MIDI, parallel sends, taps, disconnection and reconnect.',flush=True)


def check_mapping_rows(page):
    fixture=page.evaluate("""async()=>{
        window.beforeMappings=structuredClone(state.patch);
        const fx=state.chain[0].id,params=(await destinationParameters(fx)).filter(p=>p.automatable!==false);
        const first=params.find(p=>p.name==='Snapshot Transition')??params[0];
        const second=params.find(p=>p.name==='Bypass' && p.key!==first.key)??params.find(p=>p.name!==first.name);
        await commit(p=>{
            p.mods=[{...modDefaults('modMixer'),id:'source-a',name:'Source A'},
                {...modDefaults('ad'),id:'source-b',name:'Source B'},{...modDefaults('wavetable'),id:'wave',name:'Wave'}];
            p.modRoutes=[{from:'source-a',to:fx,key:first.key,depth:.25},{from:'source-a',to:'wave',key:'index',depth:.2},
                {from:'source-b',to:fx,key:first.key,label:first.name,depth:-.55}];
        });
        return {fx,heading:'01 - '+state.chain[0].name,first,second};
    }""")
    card=page.locator('#params [data-mapping]')
    rows=card.locator('.modBinding')
    def select(node):
        page.evaluate("async id=>{selectNodes([id],id);await renderParams();}",node)
    def choose(row,key):
        row.get_by_role('button').first.press('Enter')
        menu=page.get_by_role('dialog',name='Select a Mapping Target')
        assert menu.locator('strong').text_content()==fixture['heading']
        menu.get_by_role('searchbox').fill(key)
        menu.locator('button[data-key]').first.wait_for()
        menu.locator('button[data-key]').evaluate_all(
            "(buttons,key)=>{const target=buttons.find(b=>b.dataset.key===key);if(!target||target.disabled)throw Error(key);target.click();}",key)
        page.evaluate("edits")
    first,second=fixture['first'],fixture['second']
    try:
        panels=page.locator('[data-node="source-a"] .modPanel, [data-node="source-b"] .modPanel')
        assert panels.count()==2
        assert not panels.locator('summary').count()
        assert panels.locator('.modRoute, select[aria-label*="Mapping"], input[aria-label*="Depth"]').count()==0
        panel_heights=panels.evaluate_all('nodes=>nodes.map(n=>n.offsetHeight)')
        plugin_header=page.locator('[data-node="'+fixture['fx']+'"] .nodeTitle small')
        assert first['name'] not in plugin_header.inner_text()
        select('source-a')
        assert card.locator('h3').text_content()=='Mappings'
        assert card.locator('h4').all_text_contents()==[fixture['heading'],'Wave']
        wait_until(lambda: rows.first.locator('.mappingParameter').text_content()==first['name'])
        assert 'Source A' not in card.inner_text()
        assert rows.nth(1).locator('.mappingParameter').text_content()=='Position'
        trigger=rows.first.locator('.mappingParameter')
        trigger.press('Enter');page.get_by_role('searchbox',name='Search parameters').press('Escape')
        assert trigger.evaluate('e=>e===document.activeElement')
        choose(rows.first,second['key'])
        wait_until(lambda: rows.first.locator('.mappingParameter').text_content()==second['name'])
        assert rows.first.get_by_role('spinbutton',name='Depth (%)').input_value()=='25.0'
        select(fixture['fx'])
        assert card.locator('h4').all_text_contents()==[fixture['heading']] and rows.count()==2
        assert rows.locator('.mappingParameter').all_text_contents()==[second['name'],first['name']]
        assert 'Source B' not in card.inner_text()
        assert rows.first.evaluate("""row=>{
            const [p,d,x]=[...row.children].map(el=>el.getBoundingClientRect());
            return p.right<=d.left && d.right<=x.left && Math.abs(p.y-x.y)<2 && Math.abs(p.y-d.y)<3 && row.scrollWidth<=row.clientWidth;
        }""")
        choose(rows.nth(1),second['key'])
        wait_until(lambda: rows.locator('.mappingParameter').all_text_contents()==[second['name'],second['name']])
        if preview:=os.environ.get('RIGLOOM_MAPPINGS_PREVIEW'):
            card.screenshot(path=preview)
        depth=rows.nth(1).get_by_role('spinbutton',name='Depth (%)')
        depth.fill('-36.7');depth.press('Tab')
        wait_until(lambda:abs(page.evaluate("state.patch.modRoutes.find(r=>r.from==='source-b').depth")+.367)<1e-7)
        assert rows.first.get_by_role('spinbutton').input_value()=='25.0'
        rows.first.get_by_role('button',name='Remove Modulation').press('Enter')
        wait_until(lambda:rows.count()==1)
        assert rows.first.get_by_role('spinbutton').input_value()=='-36.7'
        rows.first.get_by_role('button',name='Remove Modulation').press('Enter')
        wait_until(card.is_hidden)
        assert page.evaluate("state.patch.modRoutes.map(r=>r.to)")==['wave']
        assert panels.evaluate_all('nodes=>nodes.map(n=>n.offsetHeight)')==panel_heights
        select('source-a')
        rows.first.get_by_role('button',name='Remove Modulation').press('Enter')
        wait_until(card.is_hidden)
        assert page.evaluate("state.patch.modRoutes.length")==0
    finally:
        page.evaluate("""async()=>{selectNodes([]);await commit(p=>{
            for(const key of Object.keys(p))delete p[key];Object.assign(p,beforeMappings);});}""")
    print('PASS: destination grouping, parameter buttons at both ends, independent duplicate parameter rows, depth and deletion.',flush=True)


def check_parameter_reset(page):
    # Feed DOM events to the isolated WebView. The OS cursor stays on the user's desktop.
    page.evaluate("""async () => {
        const before=structuredClone(state.patch),fx=state.chain[0].id;
        async function reset(selector){
            const target=document.querySelector(selector);
            if(!target)throw Error('Missing parameter '+selector);
            const init={bubbles:true,cancelable:true,isPrimary:true,pointerId:7,pointerType:'mouse',button:0};
            if(target.dispatchEvent(new PointerEvent('pointerdown',{...init,buttons:1,ctrlKey:true})))throw Error('Unhandled reset '+selector);
            target.dispatchEvent(new PointerEvent('pointerup',init));
            if(target.dispatchEvent(new PointerEvent('click',{...init,detail:1})))throw Error('Unhandled click '+selector);
            await edits;
        }
        function check(ok,label){if(!ok)throw Error(label);}
        try {
            await commit(p=>{
                p.mods=[{...modDefaults('lfo'),id:'reset-lfo',rate:8,wave:'square'},
                    {...modDefaults('bandSplit'),id:'reset-band',cuts:[120,1800]},
                    {...modDefaults('modMixer'),id:'reset-mix'},{...modDefaults('segments'),id:'reset-curve'}];
                p.modRoutes=[{from:'reset-lfo',to:'reset-mix',key:'mix',depth:.63}];
                p.controls=[{id:'reset-knob',name:'Macro',type:'knob',min:-50,max:50,value:14,maps:[]},
                    {id:'reset-toggle',name:'Toggle',type:'button',min:2,max:8,value:8,maps:[]}];
            });
            const lfo='[data-node="reset-lfo"] ';
            await reset(lfo+'.modDial .faceInput');
            check(modById('reset-lfo').rate===1,'LFO Rate factory default');
            await reset(lfo+'select[data-param="wave"]');
            check(modById('reset-lfo').wave==='sine','Waveform default');
            await reset('[data-node="reset-band"] input[data-cut="0"]');
            check(modById('reset-band').cuts.join(',')==='250,1800','Reset only the selected crossover');
            selectNodes(['reset-curve'],'reset-curve');await renderParams();
            const level='[data-node="reset-curve"] input[data-point="y"]';
            const field=document.querySelector(level);field.value=71;field.dispatchEvent(new Event('input'));await edits;
            check(modById('reset-curve').points[0].y===.71,'Breakpoint edit');
            await reset(level);
            check(modById('reset-curve').points[0].y===0,'Breakpoint reset');
            selectNodes(['reset-lfo'],'reset-lfo');await renderParams();
            await reset('#params [data-mapping] input[type="number"]');
            check(state.patch.modRoutes.length===1 && state.patch.modRoutes[0].depth===1,'Keep modulation route on reset');
            await commit(p=>{
                p.mods.push({...modDefaults('wavetable'),id:'reset-wave'});
                p.modRoutes.push({from:'reset-lfo',to:'reset-wave',key:'index',depth:.8});
            });
            selectNodes(['reset-wave'],'reset-wave');await renderParams();
            await reset('[data-mapping] input[type="number"]');
            check(state.patch.modRoutes[1].depth===.25 && state.patch.modRoutes[0].depth===1,'Reset only the selected mapping');
            await activateView('panel');
            await reset('[data-control="reset-knob"] .faceInput');
            await reset('[data-control="reset-toggle"] .faceInput');
            const controls=(await request('patch')).controls;
            check(controls[0].value===0 && controls[1].value===2,'Panel macro and toggle defaults');
        } finally {
            await activateView('map');selectNodes([]);
            await commit(p=>{for(const key of Object.keys(p))delete p[key];Object.assign(p,before);});
        }
    }""")
    print("PASS: Ctrl-click on a knob, field, selector, crossover, mapping and panel controls.",flush=True)


def check_plugin_zoom(page):
    page.evaluate("""() => {
        window.beforeEditorZoom={...camera};
        camera.scale=1;
        const node=document.querySelector('.expandedFx');
        mapRenderer.viewport.fit({x:node.offsetLeft-30,y:node.offsetTop-30},true);
        scheduleCanvasEditors();
    }""")
    def fits():
        return page.evaluate("""async () => {
            const node=document.querySelector('.expandedFx');
            const report=(await request('canvasEditorStatus'))?.sizes[node.dataset.node];
            if(!report || Math.abs(report.scale-camera.scale)>0.0001 || canvasBusy)return false;
            const view=node.querySelector('.nativeEditorBounds').getBoundingClientRect();
            return Math.abs(view.width*devicePixelRatio-report.widthPx)<2 &&
                   Math.abs(view.height*devicePixelRatio-report.heightPx)<2;
        }""")
    try:
        wait_until(fits)
        page.evaluate("""() => {
            mapRenderer.viewport.fit({x:8000,y:8000},true);scheduleCanvasEditors();
        }""")
        wait_until(lambda:page.evaluate("!canvasBusy && !requestedEditorIds.length"))
        page.evaluate("""async () => {
            camera.scale=.5;mapRenderer.viewport.fit({x:8000,y:8000},true);
            await syncCanvasEditors(true);
        }""")
        assert page.evaluate("""() => {
            const node=document.querySelector('.expandedFx');
            const size=nodeEditorSizes.get(node.dataset.node);
            return size.reportScale===1 && Math.abs(node.querySelector('.nodeEditorSlot').offsetWidth-size.baseWidth)<2;
        }"""),"An offscreen editor changed its node size using a stale zoom measurement"
        page.evaluate("""async () => {
            const node=document.querySelector('.expandedFx');
            for(const zoom of [.65,1.3,.8,1.1,.65]){
                camera.scale=zoom;
                mapRenderer.viewport.fit({x:node.offsetLeft-30,y:node.offsetTop-30},true);scheduleCanvasEditors();
                await new Promise(requestAnimationFrame);
            }
        }""")
        wait_until(fits)
        print("PASS: offscreen zoom, rapid zoom changes and native-to-canvas alignment.",flush=True)
    finally:
        page.evaluate("() => {Object.assign(camera,beforeEditorZoom);mapRenderer.viewport.fit(beforeEditorZoom,true);scheduleCanvasEditors();}")


def check_canvas_split(page, hwnd, touch):
    toggle = page.locator('#dualView')
    split = page.get_by_role('separator', name='Routing canvas width')
    before = page.evaluate('() => ({...camera})')
    toggle.dispatch_event('click')
    deck = page.locator('#canvasDeck').bounding_box()
    grip = split.bounding_box()
    available = deck['width'] - grip['width']
    y = grip['y'] + grip['height']/2

    def point(fraction):
        return (deck['x'] + available*fraction + grip['width']/2, y)

    def check_width(percent):
        wait_until(lambda: split.get_attribute('aria-valuenow') == str(percent))
        left = page.locator('#mapPane').bounding_box()['width']
        right = page.locator('#panelPane').bounding_box()['width']
        assert abs(left - available*percent/100) < 2 and abs(left+right-available) < 1

    def native_clip_matches():
        edge = page.evaluate("""() => {
            if(canvasBusy || canvasMotion)return null;
            const item=canvasEditorLayout().find(item=>item.id===state.chain[0].id);
            return item ? item.clip[2]-item.bounds[0] : null;
        }""")
        if edge is None or not win32gui.IsWindowVisible(hwnd):
            return False
        rect = (ctypes.c_long * 4)()
        kind = ctypes.windll.user32.GetWindowRgnBox(ctypes.c_void_p(hwnd), ctypes.byref(rect))
        return kind > 1 and abs(rect[2]-edge) <= 2

    try:
        check_width(50)
        page.evaluate("""width=>{
            const node=$('chain').querySelector('.expandedFx');
            mapRenderer.viewport.fit({x:node.offsetLeft-width*.3/camera.scale,y:node.offsetTop-15},true);
            scheduleCanvasEditors();
        }""", available)
        wait_until(native_clip_matches)
        touch('touchStart', point(.5))
        touch('touchMove', point(.65))
        check_width(65)
        touch('touchMove', point(.4))
        check_width(40)
        touch('touchEnd')
        wait_until(native_clip_matches)
        touch('touchStart', point(.4))
        touch('touchMove', point(.04))
        check_width(20)
        touch('touchCancel')
        wait_until(lambda: page.evaluate("!canvasMotion && !$('canvasSplit').classList.contains('dragging')")
                   and not win32gui.IsWindowVisible(hwnd))
        split.press('End')
        check_width(80)
        split.press('ArrowLeft')
        check_width(78)
        wait_until(native_clip_matches)
        toggle.dispatch_event('click')
        assert split.is_hidden() and abs(page.locator('#mapPane').bounding_box()['width']-deck['width']) < 1
        toggle.dispatch_event('click')
        check_width(78)
        print('PASS: live pane resizing, limits, capture cancellation, keyboard, split recall and native editor clipping.', flush=True)
    finally:
        if toggle.get_attribute('aria-pressed') == 'true':
            toggle.dispatch_event('click')
        page.evaluate("v=>{Object.assign(camera,v);mapRenderer.viewport.fit(v,true);scheduleCanvasEditors();}", before)


def check_editor_motion_handoff(page):
    page.evaluate("""async()=>{
        const original=request, layouts=[], applied=[];
        const id=state.chain[0].id, frame=editorFrames.get(id);
        const node=$('chain').querySelector('[data-node="'+CSS.escape(id)+'"]');
        let acknowledge;
        const wait=new Promise(resolve=>acknowledge=resolve);
        request=async(cmd,args)=>{
            if(cmd==='canvasEditors'){layouts.push(args);if(!args.items.length)await wait;}
            return original(cmd,args);
        };
        try{
            // The host has a frame that has not yet reached this DOM node.
            editorFrames.delete(id);updateNodeEditor(node,id);
            const first=moveCanvasWithEditors(()=>applied.push(1));
            const next=moveCanvasWithEditors(()=>applied.push(2));
            if(applied.length)throw Error('Canvas moved before native windows were hidden');
            // An editor entering the viewport without a decoded frame must also stay parked.
            if(canvasEditorLayout().length)throw Error('Cold editor placed during motion');
            acknowledge();await Promise.all([first,next]);
            if(applied.join()!=='1,2'||!layouts.length||layouts.some(l=>l.items.length))
                throw Error('Unexpected motion layout or lost input');
            if(!editorFrames.has(id))throw Error('Native preview missing after handoff');
        }finally{
            acknowledge();request=original;editorFrames.set(id,frame);updateNodeEditor(node,id);
            cancelCanvasMotion();scheduleCanvasEditors();
        }
    }""")


def check_editor_first_entry(page):
    page.evaluate("""async()=>{
        const before={...camera}, id=state.chain[0].id;
        const n=$('chain').querySelector('[data-node="'+CSS.escape(id)+'"]');
        const face=n.querySelector('.nativeEditorBounds'), box=$('chain');
        const fit=x=>mapRenderer.viewport.fit({x,y:n.offsetTop-30},true);
        try{
            await moveCanvasWithEditors(()=>fit(n.offsetLeft+10000));
            editorFrames.delete(id);prewarmed.delete(id);updateNodeEditor(n,id);
            await moveCanvasWithEditors(()=>fit(n.offsetLeft+n.offsetWidth+80));
            if(face.textContent||!['none','normal','""'].includes(getComputedStyle(face,'::after').content))
                throw Error('Placeholder text in the cold editor');
            const deadline=performance.now()+3000;
            while(!editorFrames.has(id)&&performance.now()<deadline){
                await new Promise(requestAnimationFrame);
                await moveCanvasWithEditors();
                if(requestedEditorIds.length)throw Error('Live window placed while scrolling');
            }
            if(!editorFrames.has(id)||n.getBoundingClientRect().right>box.getBoundingClientRect().left)
                throw Error('Preview was not decoded before first entry');
            await moveCanvasWithEditors(()=>fit(n.offsetLeft-20));
            if(!face.style.backgroundImage.includes('data:image/jpeg')||face.textContent)
                throw Error('First visible frame did not show the editor');
        }finally{
            cancelCanvasMotion();mapRenderer.viewport.fit(before,true);scheduleCanvasEditors();
        }
    }""")


def check_plugin_drop(page, desktop):
    page.evaluate("""async () => {
        window.beforeDrop = structuredClone(state.patch); window.dropView = {...camera};
        await commit(p => {
            (p.mods??=[]).push({...modDefaults('ad'),id:'drag-ad'});
            p.controls.push({id:'drag-knob',name:'Control',type:'knob',min:0,max:1,value:0,maps:[]});
            p.positions['drag-ad']={x:12,y:190}; p.controllerPosition={x:12,y:20};
            p.positions.IN={x:-280,y:20};p.positions.OUT={x:1200,y:20};
            p.analyzerPosition={x:12,y:700};
            p.positions[state.chain[0].id]={x:350,y:20};
        });
        canvasViews.map.scale=.65; mapRenderer.viewport.fit({x:0,y:0},true);
    }""")
    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_ssize_t)
    def enumerate_root(root, _):
        def visit(hwnd, _):
            if win32gui.GetWindowText(hwnd)=="Snapshot node editor" and win32gui.IsWindowVisible(hwnd):
                hosts.append(hwnd)
            return True
        win32gui.EnumChildWindows(root,visit,None)
        return True
    hosts=[]
    def live_editor():
        hosts.clear()
        ctypes.windll.user32.EnumDesktopWindows(ctypes.c_void_p(int(desktop)),enumerate_root,0)
        return next(iter(hosts),None)
    page.evaluate("waitForCanvasPaint()")
    wait_until(lambda:page.evaluate("!canvasFrame && !canvasBusy && !canvasQueued && !canvasMotion"))
    disclosure=page.locator('.editorDisclosure').first
    wait_until(live_editor)
    disclosure.press('Enter')
    wait_until(lambda:disclosure.get_attribute('aria-expanded')=='false' and not live_editor())
    page.locator('#nodePanels').press('Enter')
    disclosure.press('Enter')
    wait_until(live_editor)
    assert disclosure.get_attribute('aria-expanded')=='true' and page.locator('#nodePanels').get_attribute('aria-pressed')=='false'
    page.locator('#nodePanels').press('Enter')
    hwnd=wait_until(live_editor)
    node=page.locator(".expandedFx").first
    wait_until(lambda:node.evaluate("n=>editorFrames.has(n.dataset.node)"))
    check_editor_motion_handoff(page)
    wait_until(lambda:win32gui.IsWindowVisible(hwnd))
    check_editor_first_entry(page)
    wait_until(lambda:win32gui.IsWindowVisible(hwnd))
    assert node.evaluate("""n=>{
        const id='fixed-size-test',test=document.createElement('div'),scale=camera.scale;
        test.className='patchNode';test.dataset.node=id;
        try{
            camera.scale=.5;
            nodeEditorSizes.set(id,{width:236,height:339,baseWidth:236,baseHeight:339,reportScale:1,routingMode:'fixed'});
            editorFrames.set(id,editorFrames.get(n.dataset.node));updateNodeEditor(test,id);
            const slot=test.querySelector('.nodeEditorSlot'),face=slot.firstElementChild;
            return slot.classList.contains('editorOverview')&&face.style.backgroundImage!==''&&
                test.style.getPropertyValue('--editorWidth')==='236px'&&test.style.getPropertyValue('--editorHeight')==='339px'&&
                !face.firstElementChild.hidden&&face.firstElementChild.getAttribute('aria-label')==='Open Native Plugin Window';
        }finally{camera.scale=scale;nodeEditorSizes.delete(id);editorFrames.delete(id);}
    }"""),'Fixed-size editors must retain a complete preview with a floating editor action'
    assert node.evaluate("""async n=>{
        const before={...camera}, original=request,calls=[];
        try{
            const at={x:n.offsetLeft-30,y:n.offsetTop-30};
            mapRenderer.viewport.fit({x:8000,y:8000},true);
            await syncCanvasEditors(false);
            request=(cmd,args)=>{if(cmd==='canvasEditors')calls.push(args);return original(cmd,args);};
            for(let i=0;i<16;++i){
                await moveCanvasWithEditors(()=>mapRenderer.viewport.fit({x:at.x+i,y:at.y},false));
                const slot=n.querySelector('.nativeEditorBounds');
                if(!slot.style.backgroundImage.includes('data:image/jpeg')||Math.abs(camera.x-at.x-i)>1)return false;
                await new Promise(requestAnimationFrame);
            }
            return calls.every(c=>!c.items.some(i=>i.capturePreview))&&calls.length<=2;
        }finally{
            request=original;cancelCanvasMotion();Object.assign(camera,before);mapRenderer.viewport.fit(before,true);scheduleCanvasEditors();
        }
    }"""),'Offscreen re-entry must use the cached frame immediately and avoid recapturing during motion'
    wait_until(lambda:win32gui.IsWindowVisible(hwnd))
    print('PASS: first-frame offscreen re-entry and no frame capture across 16 consecutive pan frames.',flush=True)
    # Feed wheel events to the graph without moving the system pointer.
    start_rect=win32gui.GetWindowRect(hwnd)
    try:
        node.evaluate("""n=>{
            const box=$('chain'),r=box.getBoundingClientRect();
            const wheel=(ctrlKey,deltaY)=>box.dispatchEvent(new WheelEvent('wheel',{
                bubbles:true,cancelable:true,ctrlKey,deltaY,clientX:r.left+60,clientY:r.top+60}));
            window.motionView={...camera};
            wheel(true,-16);
            window.motionInterval=setInterval(()=>wheel(false,2),35);
        }""")
        def moving_frame():
            return not win32gui.IsWindowVisible(hwnd) and node.evaluate("""n=>{
                mapRenderer.viewport.capture();
                return camera.scale>motionView.scale && camera.y>motionView.y &&
                    n.querySelector('.nativeEditorBounds').style.backgroundImage.includes('data:image/jpeg;base64,');
            }""")
        wait_until(moving_frame)
        page.evaluate("clearInterval(motionInterval)")
        wait_until(lambda:win32gui.IsWindowVisible(hwnd) and win32gui.GetWindowRect(hwnd)!=start_rect and
                   node.evaluate("n=>!canvasBusy && !canvasMotion && editorFrames.has(n.dataset.node)"))
        print("PASS: canvas motion moves the captured editor with its node and restores the live HWND at its new bounds.",flush=True)
    finally:
        page.evaluate("() => {clearInterval(motionInterval);Object.assign(camera,motionView);mapRenderer.viewport.fit(motionView,true);scheduleCanvasEditors();}")
    wait_until(lambda:win32gui.IsWindowVisible(hwnd) and win32gui.GetWindowRect(hwnd)==start_rect)
    left,top,right,bottom=start_rect
    print(f'PASS: embedded editor restored the same origin and {right-left} × {bottom-top} px size.',flush=True)
    session=page.context.new_cdp_session(page)
    session.send("Emulation.setTouchEmulationEnabled",{"enabled":True})
    def touch(event,xy=None):
        session.send("Input.dispatchTouchEvent",{"type":event,"touchPoints":[{"x":xy[0],"y":xy[1],"id":1}] if xy else []})
    hint=node.locator(".pluginDropHint")
    def showing_preview():
        return hint.is_visible() and not win32gui.IsWindowVisible(hwnd) and node.evaluate(
            """n=>n.querySelector('.nativeEditorBounds').style.backgroundImage.startsWith('url("data:image/jpeg;base64,')""")
    try:
        check_canvas_split(page, hwnd, touch)
        for kind in ("control","value"):
            wait_until(lambda:page.evaluate("!canvasFrame && !canvasBusy && !canvasQueued && !canvasMotion"))
            port=page.locator('.port.output[data-port="'+kind+'"]').first
            start=port.evaluate("e=>{const r=e.getBoundingClientRect();return [r.x+r.width/2,r.y+r.height/2]}")
            dest=node.evaluate("e=>{const r=e.querySelector('.nodeEditorSlot').getBoundingClientRect();return [r.x+80,r.y+65]}")
            assert port.evaluate("(e,p)=>e.contains(document.elementFromPoint(...p))",start),start
            assert node.evaluate("(e,p)=>e.contains(document.elementFromPoint(...p))",dest),dest
            touch("touchStart",start);touch("touchMove",(start[0]+8,start[1]));touch("touchMove",dest)
            wait_until(showing_preview)
            assert hint.text_content()=="Drag it here !"
            assert page.evaluate("getComputedStyle(document.querySelector('.pluginDropMask')).backdropFilter")=="blur(2.5px)"
            if kind=="control":
                assert node.evaluate("""n=>{
                    const left=n.style.left,box=$('chain'),slot=n.querySelector('.nodeEditorSlot').getBoundingClientRect();
                    const viewportLeft=box.getBoundingClientRect().left+box.clientLeft;
                    try{
                        // Clip the target while keeping the canvas stationary during the captured cable gesture.
                        n.style.left=(parseFloat(left)+(viewportLeft-slot.left-slot.width/2)/camera.scale)+'px';
                        const item=canvasEditorLayout().find(item=>item.id===n.dataset.node);
                        if(!item)throw Error('Clipped editor layout missing. Canvas moving: '+!!canvasMotion);
                        const {bounds,clip}=item;
                        const r=n.querySelector('.pluginDropHint').getBoundingClientRect();
                        return clip[0]>bounds[0] && Math.abs((r.left+r.right)*devicePixelRatio-clip[0]-clip[2])<3;
                    }finally{n.style.left=left;scheduleCanvasEditors();}
                }""")
            touch("touchMove",start)
            wait_until(lambda:not hint.is_visible() and win32gui.IsWindowVisible(hwnd))
            touch("touchMove",dest)
            wait_until(showing_preview)
            touch("touchEnd")
            wait_until(lambda:page.locator(".parameterMenu button[data-key]:enabled").count()>0)
            assert not hint.is_visible()
            page.locator(".parameterMenu button[data-key]:enabled").first.press("Enter")
            wait_until(lambda:page.evaluate("state.patch.controls.at(-1).maps.length" if kind=="control" else "state.patch.modRoutes?.length"))
        touch("touchStart",start);touch("touchMove",dest)
        wait_until(showing_preview)
        page.keyboard.press("Escape")
        wait_until(lambda:not hint.is_visible() and win32gui.IsWindowVisible(hwnd))
        touch("touchCancel")
        assert live_editor()==hwnd
        assert page.evaluate("""async()=>{
            const node=state.chain[0].id,params=await destinationParameters(node);
            const target=params.find(p=>p.name==='Panel 2');
            if(!target)throw Error('Nested VST3 automation target missing');
            await commit(p=>p.controls.push({id:'fx-vector',name:'FX Vector',type:'vector',vectorMode:'4',
                min:-100,max:100,value:0,y:0,maps:[{node,key:target.key,output:1,low:.1,high:.9}]}),'fx-vector');
            for(const [x,y,expected] of [[0,0,.3],[100,100,.9],[-100,-100,.1]]){
                await request('controlValue',{id:'fx-vector',value:x,y});
                const actual=(await destinationParameters(node)).find(p=>p.key===target.key).value;
                if(Math.abs(actual-expected)>.0001)throw Error('Vector did not reach hosted VST3 parameter: '+actual);
            }
            return true;
        }""")
        print("PASS: Vector-4 morph reaches a hosted VST3 parameter across its configured mapping range.",flush=True)
        print("PASS: live plugin drop overlay, both mapping sources, target exit, release and cancel.",flush=True)
    finally:
        session.send("Emulation.setTouchEmulationEnabled",{"enabled":False});session.detach()
        page.evaluate("""async()=>{clearWireSource();closeGraphMenu();await commit(p=>{for(const k of Object.keys(p))delete p[k];Object.assign(p,beforeDrop);});
            Object.assign(camera,dropView);mapRenderer.viewport.fit(dropView,true);}""")


def check_edit_preset_browser(page, work, desktop):
    shutil.copy2(work / "portable.vspst", work / "presets" / "Picker QA.vspst")
    page.evaluate("""async()=>{await apply(await request('ready'),true);
        await commit(p=>{p.mods.find(m=>m.id==='qa-gain').gainDb=-12;});}""")
    def browse(action):
        page.evaluate("() => { $('open').click(); }")
        marker = work / "preset-action.txt"
        marker.write_text(action, encoding="utf-8")
        wait_until(lambda: not marker.exists())
    def finished():
        wait_until(lambda: page.evaluate("!$('open').disabled"))
    def confirm(button):
        def dialog():
            found = []
            callback_type = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_ssize_t)
            @callback_type
            def visit(hwnd, _):
                if (win32gui.IsWindowVisible(hwnd) and win32gui.GetClassName(hwnd) == "#32770"
                        and win32gui.GetWindowText(hwnd) == "RigLoom" and win32gui.GetDlgItem(hwnd, button)):
                    found.append(hwnd)
                return True
            ctypes.windll.user32.EnumDesktopWindows(ctypes.c_void_p(int(desktop)), visit, 0)
            return next(iter(found), None)
        hwnd = wait_until(dialog)
        win32gui.PostMessage(hwnd, win32con.WM_COMMAND, button, win32gui.GetDlgItem(hwnd, button))
    browse("cancel"); finished()
    preserved = "state.dirty && state.patch.mods.find(m=>m.id==='qa-gain').gainDb===-12"
    assert page.evaluate(preserved)
    browse("Picker QA"); confirm(win32con.IDNO); finished()
    assert page.evaluate(preserved)
    browse("Picker QA"); confirm(win32con.IDYES); finished()
    assert page.evaluate("""state.name==='Picker QA' && !state.dirty &&
        state.patch.mods.find(m=>m.id==='qa-gain').gainDb===-6 && state.chain.length===1""")
    print("PASS: Edit Mode opens the native preset browser, cancels, protects edits and loads back into the canvas.",flush=True)


def check_preset_metadata_workspace(page, work):
    wait_until(lambda: (work / "workspace-ready").exists())
    preset = work / "presets" / "Picker QA.vspst"
    with zipfile.ZipFile(preset, "w") as archive:
        archive.writestr("chain.xml", '<VSPST version="1" name="Legacy"/>')
    marker = work / "preset-action.txt"
    def preset_action(action, control="open", review_warnings=False):
        page.evaluate("id => $(id).click()", control)
        waiting = "open" if control == "open" else "saveMenuButton"
        if review_warnings:
            wait_until(lambda: page.evaluate("$('exportReview').open && !$('ignoreWarnings').hidden"))
            page.evaluate("() => $('ignoreWarnings').click()")
        marker.write_text(action, encoding="utf-8")
        try:
            wait_until(lambda: not marker.exists() and page.evaluate("id => !$(id).disabled", waiting))
        except (TimeoutError, Error) as exc:
            failure = work / "failure.txt"
            if isinstance(exc, Error):
                try:
                    wait_until(failure.exists, timeout=3)
                except TimeoutError:
                    pass
                ui = str(exc)
            else:
                ui = page.evaluate("(id) => ({name:state.name,dirty:state.dirty,waiting:$(id).disabled,notice:$('notice').textContent})", waiting)
            native = failure.read_text(encoding="utf-8-sig") if failure.exists() else ""
            raise RuntimeError(f"Preset action {action!r}, marker={marker.exists()}, state={ui}, host={native}") from exc

    created = work / "presets" / "Routing Draft QA.vspst"
    fresh_routing = "view==='map' && state.name==='Untitled Snapshot' && !state.dirty && !state.patch.mods?.length"
    assert page.evaluate(fresh_routing) and not created.exists()
    page.evaluate("async()=>await activateView('panel')")
    preset_action("new-draft")
    assert page.evaluate(fresh_routing)
    page.evaluate("""async()=>await commit(p=>{
        p.mods=[{...modDefaults('gain'),id:'draft-gain',name:'New routing',gainDb:-7}];
        p.links=[{from:'IN',to:'draft-gain'},{from:'draft-gain',to:'OUT'}];
    })""")
    preset_action("cancel-first-save", "save")
    assert page.evaluate("view==='map' && state.dirty && state.patch.mods[0].gainDb===-7") and not created.exists()
    page.evaluate("""async()=>await commit(p=>{
        p.mods.push({...modDefaults('gain'),id:'loose-gain',name:'Unwired gain'});
    })""")
    preset_action("save-first-preset", "save", review_warnings=True)
    assert page.evaluate("view==='map' && state.name==='Routing Draft QA' && !state.dirty")
    with zipfile.ZipFile(created) as archive:
        chain = archive.read("chain.xml")
        metadata = archive.read("preset.json")
        info = json.loads(metadata)
        assert b"New routing" in chain and info["name"] == "Routing Draft QA" and info["category"] == "QA Routing"
        assert info["rating"] == 4 and info["tags"] == ["Routing", "Draft"] and info["comments"] == "First save.\nKeep the routing."
    page.evaluate("""async()=>await commit(p=>{
        p.mods=p.mods.filter(mod=>mod.id!=='loose-gain');
        p.mods[0].gainDb=-11;
    })""")
    page.evaluate("() => $('save').click()")
    wait_until(lambda: page.evaluate("!$('saveMenuButton').disabled && !state.dirty"))
    with zipfile.ZipFile(created) as archive:
        assert archive.read("chain.xml") != chain and archive.read("preset.json") == metadata
    page.evaluate("async()=>await activateView('panel')")
    preset_action("new-draft")
    assert page.evaluate(fresh_routing)
    print("PASS: New opens Routing, Cancel retains the draft, and first Save writes metadata before subsequent in-place saves.", flush=True)

    preset_action("Picker QA")
    assert page.evaluate("state.name==='Picker QA' && !state.dirty")
    page.evaluate("""async()=>await commit(p=>{
        p.regions=[{id:'qa-region',name:'Unsaved panel',bounds:{x:0,y:0,width:320,height:200}}];
    })""")
    preset_action("cancel")
    assert page.evaluate("state.dirty && state.patch.regions[0].name==='Unsaved panel'")
    preset_action("rename")
    assert page.evaluate("state.name==='Picker Renamed' && state.dirty && state.patch.regions[0].name==='Unsaved panel'")
    with zipfile.ZipFile(preset) as archive:
        assert archive.read("chain.xml") == b'<VSPST version="1" name="Legacy"/>'
        assert json.loads(archive.read("preset.json"))["name"] == "Picker Renamed"
    page.evaluate("() => { $('save').click(); }")
    wait_until(lambda: page.evaluate("!$('save').disabled && !state.dirty"))
    with zipfile.ZipFile(preset) as archive:
        info = json.loads(archive.read("preset.json"))
        assert info["name"] == "Picker Renamed" and info["category"] == "QA Collection" and info["author"] == "RigLoom QA"
        assert b"Unsaved panel" in archive.read("chain.xml")
        original = {entry: archive.read(entry) for entry in archive.namelist()}
    page.evaluate("""async()=>await commit(p=>{p.regions[0].name='My unsaved changes';})""")
    updated = dict(original)
    updated["chain.xml"] = original["chain.xml"].replace(b"Unsaved panel", b"Changes from a second editor")
    replacement = preset.with_suffix(".tmp")
    with zipfile.ZipFile(replacement, "w") as archive:
        for entry, data in updated.items():
            archive.writestr(entry, data)
    replacement.replace(preset)
    current_file = preset.read_bytes()
    page.evaluate("() => { $('save').click(); }")
    wait_until(lambda: page.evaluate("state.dirty && $('notice').classList.contains('error') && $('notice').textContent.includes('Save a copy')"))
    assert page.evaluate("state.patch.regions[0].name==='My unsaved changes'") and preset.read_bytes() == current_file
    print("PASS: Preset rename can coexist with Save, and Save preserves the draft and a newer chain on disk.", flush=True)


def seed_preset_window(work, check=True):
    presets = work / "presets"
    names = (
        "Afterimage Keys", "Air Tape", "Amber Room", "Analog Drift", "Arcade Dust", "Bowed Glass",
        "Brass Ember", "Cascade Delay", "Chroma Plucks", "Cloud Hall", "Copper Pulse", "Dawn Pad",
        "Deep Frame", "Dry Room", "Felt Piano", "Field Texture", "Fog Chamber", "Grain Echo",
        "Halo Strings", "Hushed Choir", "Ivory Motion", "Linen Tape", "Low Horizon",
        "Nearfield Space", "Night Orbit", "Open Plate"
    )
    for i, name in enumerate(names):
        category = ("Keys", "Texture", "Space", "Synth", "Sound Design", "Strings 采样")[i % 6]
        data = dict(name=name, type="effect" if i % 3 else "instrument",
                    category=category, author=("RigLoom QA", "Studio QA")[i % 2])
        if name == "Grain Echo":
            data["author"] += " 颗粒"
        if name == "Afterimage Keys":
            data.update(rating=3, tags=["Analog", "Keys"], comments="Soft attack with a long release.")
        if name == "Halo Strings":
            data.update(rating=4, tags=["Bright", "Strings"])
        with zipfile.ZipFile(presets / f"library-{i+1:02}.vspst", "w") as archive:
            archive.writestr("chain.xml", '<VSPST version="1" name="Library QA"/>')
            archive.writestr("preset.json", json.dumps(data))
    if check:
        (work / "preset-window-check").touch()


def check_scanner_workspace(page, work):
    from GroupedPortsWindows import check_port_geometry
    wait_until(lambda: (work / "workspace-ready").exists())
    index = work / 'local' / 'Snapshot Tool' / 'library-index-v1.json'
    initial_index = index.read_bytes() if index.exists() else None
    scanner = page.evaluate("""async()=>{
        await addMod('scanner',{x:352,y:96});
        const scan=state.patch.mods.find(m=>m.kind==='scanner');
        await commit(p=>{
            p.mods.push({...modDefaults('gain'),id:'qa-low',gainDb:-9},
                        {...modDefaults('gain'),id:'qa-quiet',gainDb:-18},
                        {...modDefaults('lfo'),id:'qa-lfo',rate:.7,bipolar:true});
            p.positions['qa-low']={x:104,y:176};p.positions['qa-quiet']={x:104,y:468};
            p.positions['qa-lfo']={x:240,y:348};p.positions.IN={x:0,y:96};p.positions.OUT={x:676,y:96};
            p.links=[{from:'IN',to:'qa-low'},{from:'IN',to:'qa-quiet'},{from:scan.id,to:'OUT'}];
        });
        camera.scale=.75;mapRenderer.viewport.fit({x:0,y:48},true);return scan.id;
    }""")
    node = page.locator('[data-node="' + scanner + '"]')
    assert node.locator(':scope > .port.input[data-port=audio]').count() == 1
    assert node.locator(':scope > .port.input[data-signal=mod]').count() == 1
    assert node.locator('.scannerLane').count() == 4 and not node.locator('.scannerLane .port').count()
    assert node.locator('.port.output[data-port=audio]').count() == 1
    assert not node.locator('.port.input[data-port=mapping]').is_visible()
    open_audio = """([source,scanner,reverse])=>{
        const port=(id,selector)=>document.querySelector('[data-node="'+id+'"] '+selector);
        const from=port(source,'.port.output[data-port=audio]'),to=port(scanner,'.port.input[data-port=audio]');
        if(!reverse){from.click();to.click();return;}
        const send=(type,el)=>{
            const r=el.getBoundingClientRect();
            to.dispatchEvent(new PointerEvent(type,{pointerId:43,isPrimary:true,bubbles:true,button:0,
                buttons:type==='pointerup'?0:1,clientX:r.left+r.width/2,clientY:r.top+r.height/2}));
        };
        const capture=to.setPointerCapture;
        try{to.setPointerCapture=()=>{};send('pointerdown',to);send('pointermove',from);send('pointerup',from);}
        finally{to.setPointerCapture=capture;}
    }"""
    audio_menu = page.get_by_role('menu', name='Scanner-4 Audio Input', exact=True)

    def link_audio(source, input, reverse=False):
        page.evaluate(open_audio, [source, scanner, reverse])
        if source == 'IN' and input == 1:
            assert audio_menu.get_by_role('menuitem', name='Input 1 Connected', exact=True).is_disabled()
        audio_menu.get_by_role('menuitem', name=f'Input {input+1}', exact=True).press('Enter')
        wait_until(lambda: page.evaluate("([from,to,channel])=>state.patch.links.some(r=>r.from===from&&r.to===to&&(r.toPort??0)===channel)",
                                         [source, scanner, input]))

    for input, source in enumerate(('IN', 'IN', 'qa-low', 'qa-quiet')):
        link_audio(source, input, reverse=input==0)
    assert page.evaluate("id=>state.patch.links.filter(x=>x.to===id).map(x=>x.toPort??0)", scanner) == [0, 1, 2, 3]
    page.evaluate("""async id=>{
        const edges=graphEdges().filter(e=>e.to===id&&e.from==='IN');
        if(edges.length!==2||edgeKey(edges[0])===edgeKey(edges[1]))throw Error('Scanner jacks share a cable identity');
        await commit(p=>removeGraphEdge(p,edges[1]));
    }""", scanner)
    assert page.evaluate("id=>state.patch.links.filter(e=>e.to===id&&e.from==='IN').map(e=>e.toPort??0)", scanner) == [0]
    link_audio('IN', 1)

    fader = node.locator('.scannerFader input')
    set_scan = """async (input,value)=>{input.value=value;input.dispatchEvent(new Event('input',{bubbles:true}));await edits;}"""
    drop_input_one = """async id=>{
        const edge=graphEdges().find(e=>!e.type&&e.to===id&&(e.toPort??0)===0);
        await commit(p=>removeGraphEdge(p,edge));
    }"""
    input_one = node.locator('.scannerLane[data-input="0"]')
    advisory = input_one.locator('.scannerInputHint')
    bypass = node.get_by_role('button', name='Bypass', exact=True)
    assert node.locator('.scannerInputHint:visible').count() == 0
    page.evaluate(drop_input_one, scanner)
    assert advisory.is_visible()
    assert node.get_by_role('group', name='Input 1 Not connected', exact=True).count() == 1
    assert node.locator('.scannerInputHint:visible').count() == 1
    fader.evaluate(set_scan, 33.333)
    assert node.locator('.scannerLane[data-active=true]').get_attribute('data-input') == '1'
    assert node.locator('.scannerInputHint:visible').count() == 0
    fader.evaluate(set_scan, 16.667)
    assert node.locator('.scannerLane[data-active=true]').count() == 2
    assert advisory.is_visible()
    fader.evaluate(set_scan, 33.333)
    bypass.evaluate("button=>button.click()")
    wait_until(lambda: advisory.is_visible())
    assert node.locator('.scannerLane[data-active=true]').get_attribute('data-input') == '0'
    bypass.evaluate("button=>button.click()")
    wait_until(lambda: not advisory.is_visible())
    fader.evaluate(set_scan, 0)
    assert advisory.is_visible()
    link_audio('IN', 0)
    assert not advisory.is_visible()
    page.evaluate(drop_input_one, scanner)
    (work / 'band-monitor').touch()
    wait_until(lambda: node.locator('.scannerTrace[d^=M]').count() == 4)
    assert not node.locator('.scannerFader .modDot').count()
    (work / 'band-monitor').unlink()
    wait_until(lambda: node.locator('.scannerTrace[d=""]').count() == 4)

    page.evaluate("""async id=>{
        mapRenderer.viewport.fit();
        const from=document.querySelector('[data-node=qa-lfo] .port.output[data-port=value]');
        const to=document.querySelector('[data-node="'+id+'"] .port.input[data-port=target]');
        const a=from.getBoundingClientRect(),b=to.getBoundingClientRect();
        const send=(type,r)=>from.dispatchEvent(new PointerEvent(type,{pointerId:42,isPrimary:true,bubbles:true,
            buttons:type==='pointerup'?0:1,button:0,clientX:r.left+r.width/2,clientY:r.top+r.height/2}));
        const capture=from.setPointerCapture;
        try{from.setPointerCapture=()=>{};send('pointerdown',a);send('pointermove',b);send('pointerup',b);}
        finally{from.setPointerCapture=capture;}
        await edits;
    }""", scanner)
    mod_menu = page.get_by_role('dialog', name='Select a Mapping Target', exact=True)
    assert mod_menu.locator('button[data-key="@enabled"]').is_enabled()
    mod_menu.locator('button[data-key=scanCv]').press('Enter')
    wait_until(lambda: page.evaluate("id=>state.patch.modRoutes?.some(r=>r.to===id&&r.from==='qa-lfo'&&r.key==='scanCv')", scanner))

    fader.evaluate(set_scan, 66.666)
    readback = page.evaluate("id=>({scan:modById(id).scan,notice:$('notice').textContent})", scanner)
    assert abs(readback['scan'] - 2/3) < 1e-10, readback
    node.get_by_role('button', name='Invert Scan CV').evaluate("button=>button.click()")
    wait_until(lambda: page.evaluate("id=>modById(id).scanInverted", scanner))
    page.evaluate("async id=>{selectNodes([id],id);await renderParams();}", scanner)
    depth = page.get_by_label('Depth (%)', exact=True)
    depth.fill('50'); depth.press('Enter')
    wait_until(lambda: page.evaluate("id=>state.patch.modRoutes.find(r=>r.to===id).depth===.5", scanner))
    exact = node.locator('input.scannerReadout')
    exact.fill('41.234567'); exact.press('Enter')
    wait_until(lambda: page.evaluate("id=>Math.abs(modById(id).scan-.41234567)<1e-10", scanner))
    exact.blur()
    wait_until(lambda: exact.input_value() == '41.2')
    assert not advisory.is_visible()
    scan_range = node.locator('.scannerFader .modBand')
    wait_until(lambda: scan_range.count() and scan_range.evaluate('path=>path.getTotalLength()') > 30)
    (work / 'band-monitor').touch()
    wait_until(lambda: node.locator('.scannerTrace[d^=M]').count() == 4)
    wait_until(lambda: advisory.is_visible())
    (work / 'band-monitor').unlink()
    wait_until(lambda: node.locator('.scannerTrace[d=""]').count() == 4)
    assert not advisory.is_visible()
    fader.evaluate(set_scan, 0)

    for theme in ('dark', 'graphite'):
        preview_palette(page, theme)
        for scale in (.75, 1):
            page.evaluate("scale=>{camera.scale=scale;mapRenderer.viewport.fit({x:0,y:48},true);mapRenderer.redraw()}", scale)
            check_port_geometry(page)
        assert node.locator('.scannerLane').evaluate_all("lanes=>lanes.every(lane=>lane.clientHeight>=20 && lane.clientWidth>=80)")
        assert node.evaluate("""n=>{
            const body=n.querySelector('.scannerBody'),fader=body.querySelector('.scannerFader').getBoundingClientRect();
            const rail=body.querySelector('.faderSlot').getBoundingClientRect();
            const lanes=body.querySelector('.scannerLanes').getBoundingClientRect(),value=body.querySelector('.scannerValue').getBoundingClientRect();
            return getComputedStyle(body.querySelector('.scannerLanes')).rowGap==='9px'&&fader.height>=lanes.height&&
              fader.left-lanes.right>=10&&value.top>fader.bottom&&Math.abs(value.left+value.right-rail.left-rail.right)<2;
        }""")
        assert not node.get_by_text('Scan CV', exact=True).count()
        if theme == 'graphite':
            assert node.locator('.scannerFader .modDot').evaluate("""dot=>{
                const s=getComputedStyle(dot);return s.fill==='rgb(194, 254, 12)'&&s.filter.includes('drop-shadow');
            }""")
        assert advisory.is_visible()
        if output := os.environ.get('RIGLOOM_SCANNER_PREVIEW_DIR'):
            rect = node.bounding_box()
            page.screenshot(path=str(Path(output) / f'scanner-{theme}.png'), animations='disabled',
                            clip=dict(x=rect['x']-14,y=rect['y']-4,width=rect['width']+28,height=rect['height']+8))

    bypass.evaluate("button=>button.click()")
    wait_until(lambda: bypass.get_attribute('aria-pressed') == 'true')
    (work / 'band-monitor').touch()
    page.evaluate("async id=>{await addSurfacePreset(sharinganPreset,undefined,[id]);await activateView('panel');}", scanner)
    mirror = page.locator('.sharingan .modPanel[data-kind=scanner]')
    mirror.locator('.scannerFader input').evaluate("input=>{input.value=57.3;input.dispatchEvent(new Event('input',{bubbles:true}));}")
    wait_until(lambda: page.evaluate("id=>Math.abs(modById(id).scan-.573)<1e-8", scanner))
    wait_until(lambda: mirror.locator('.scannerTrace[d^=M]').count() == 4)
    assert mirror.locator('.scannerLane[data-input="0"] .scannerInputHint').is_visible()
    assert mirror.locator('.scannerInputHint:visible').count() == 1

    page.evaluate("()=>$('save').click()")
    wait_until(lambda: (work/'portable.vspst').is_file() and page.evaluate("!$('save').disabled && !state.dirty"))
    portable = work/'portable.vspst'
    with zipfile.ZipFile(portable) as archive:
        chain = ET.fromstring(archive.read('chain.xml'))
        saved = json.loads(chain.find('Patch').text)
        assert chain.attrib['version'] == '29' and saved['mirrors'][0]['source'] == scanner
        assert sorted(edge.get('toPort',0) for edge in saved['links'] if edge['to']==scanner) == [1,2,3]
        preset = json.loads(archive.read('preset.json'))['name'] if 'preset.json' in archive.namelist() else portable.stem
    shutil.copy2(portable, work/'presets'/portable.name)
    start_preset_draft(page, work)
    (work/'preset-action.txt').write_text(preset, encoding='utf-8')
    page.evaluate("()=>$('open').click()")
    wait_until(lambda: page.evaluate('id=>!!modById(id)', scanner))
    assert all(page.evaluate('key=>state.patch[key]', key)==saved[key] for key in ('links','modRoutes'))
    page.evaluate("activateView('map')")
    check_port_geometry(page)
    (work / 'band-monitor').unlink()

    page.evaluate("""()=>{$('library').classList.add('open');$('search').value='Scanner';$('search').oninput();}""")
    assert page.get_by_role('button', name='Add Scanner-4', exact=True).count() == 1
    tile = page.get_by_role('button', name='Add Scanner-8', exact=True)
    assert tile.locator('svg use').get_attribute('href').endswith('#scanner')
    tile.evaluate('b=>b.click()')
    scanner8 = wait_until(lambda: page.evaluate("state.patch.mods.find(m=>m.kind==='scanner8')?.id"))
    eight = page.locator(f'.patchNode[data-node="{scanner8}"]')
    assert eight.locator('.scannerLane').count() == 8
    page.evaluate("""id=>commit(p=>{
        p.positions[id]={x:675,y:260};p.links.push({from:id,to:'OUT'});
    })""", scanner8)
    page.evaluate(open_audio, ['qa-low', scanner8, False])
    menu = page.get_by_role('menu', name='Scanner-8 Audio Input', exact=True)
    assert menu.get_by_role('menuitem').count() == 8
    menu.get_by_role('menuitem', name='Input 8', exact=True).press('Enter')
    wait_until(lambda: page.evaluate("id=>state.patch.links.some(e=>e.to===id&&e.toPort===7)", scanner8))
    eight.locator('.scannerFader input').evaluate(set_scan, 100)
    assert eight.locator('.scannerLane[data-active=true]').get_attribute('data-input') == '7'
    assert not eight.locator('.scannerInputHint:visible').count()
    (work / 'band-monitor').touch()
    wait_until(lambda: eight.locator('.scannerTrace[d^=M]').count() == 8)
    assert not eight.locator('.scannerFader .modDot').count()
    (work / 'band-monitor').unlink()
    await_scan_cv = """async ([id,connect])=>commit(p=>{
        p.modRoutes=p.modRoutes.filter(r=>r.to!==id||r.key!=='scanCv');
        if(connect)p.modRoutes.push({from:'qa-lfo',to:id,key:'scanCv',depth:0});
    })"""
    page.evaluate(await_scan_cv, [scanner8, True])
    wait_until(lambda: eight.locator('.scannerFader .modDot').count() == 1)
    page.evaluate(await_scan_cv, [scanner8, False])
    wait_until(lambda: not eight.locator('.scannerFader .modDot').count())
    for theme in ('dark', 'graphite'):
        preview_palette(page, theme)
        page.evaluate("()=>{camera.scale=1;mapRenderer.viewport.fit({x:635,y:236},true);mapRenderer.redraw()}")
        check_port_geometry(page)
        assert not eight.locator('.scannerFader .modDot').count()
        if output := os.environ.get('RIGLOOM_SCANNER_PREVIEW_DIR'):
            eight.screenshot(path=str(Path(output) / f'scanner8-{theme}.png'))
    page.evaluate("async id=>{await addSurfacePreset(sharinganPreset,undefined,[id]);await activateView('panel')}", scanner8)
    eight_mirror = page.locator('.sharinganBody[data-mod-kind=scanner8]')
    assert eight_mirror.locator('.scannerLane').count() == 8
    assert eight_mirror.evaluate('e=>e.scrollHeight<=e.clientHeight')

    page.evaluate("()=>$('save').click()")
    marker = work / 'preset-action.txt'
    scanner8_file = work / 'presets' / portable.name
    def saved_scanner8():
        review = page.locator('#exportReview[open]')
        assert not review.count(), review.inner_text()
        return scanner8_file.is_file() and page.evaluate("!$('saveMenuButton').disabled && !state.dirty")

    wait_until(saved_scanner8)
    with zipfile.ZipFile(scanner8_file) as archive:
        chain = ET.fromstring(archive.read('chain.xml'))
        saved = json.loads(chain.find('Patch').text)
        assert chain.attrib['version'] == '54'
        assert saved['mirrors'][-1]['source'] == scanner8
        preset = json.loads(archive.read('preset.json'))['name'] if 'preset.json' in archive.namelist() else scanner8_file.stem
    start_preset_draft(page, work)
    (work/'preset-action.txt').write_text(preset, encoding='utf-8')
    page.evaluate("()=>$('open').click()")
    wait_until(lambda: page.evaluate('id=>!!modById(id)', scanner8))
    assert all(page.evaluate('key=>state.patch[key]', key)==saved[key] for key in ('links','modRoutes','mirrors','mods'))
    assert (index.read_bytes() if index.exists() else None) == initial_index
    assert not index.with_name('library-scan.lock').exists()
    print('PASS: Scanner-4 and Scanner-8 routing, layout, CV feedback, Sharingan, and v29/v54 recall.', flush=True)


def check_osc_workspace(page, work):
    wait_until(lambda: (work / "workspace-ready").exists())
    index = work / 'local' / 'Snapshot Tool' / 'library-index-v1.json'
    initial_index = index.read_bytes() if index.exists() else None
    page.evaluate("""() => {
        const search=$('search');search.value='PWM';search.dispatchEvent(new Event('input'));
        document.querySelector('.modTile[data-kind=osc]').click();
    }""")
    osc = wait_until(lambda: page.evaluate("state.patch.mods?.find(m=>m.kind==='osc')?.id"))
    node = page.locator(f'[data-node="{osc}"]')
    assert page.evaluate("""id=>state.patch.midiLinks.some(e=>e.from==='IN' && e.to===id)
        && state.patch.links.some(e=>e.from===id && e.to==='OUT')""", osc)
    assert node.locator('.port.input[data-port=audio]').count() == 0
    for port in ('.output[data-port=audio]', '.input[data-port=midi]', '.input[data-port=target]', '.input[data-port=mapping]'):
        assert node.locator('.port'+port).count() == 1
    assert node.locator('.modDial [role=slider]').count() == 7
    octave = node.get_by_role('slider', name='Octave (oct)', exact=True)
    octave.press('ArrowUp')
    wait_until(lambda: page.evaluate("id=>modById(id).pitchOctave===1", osc))
    octave.press('ArrowDown')
    wait_until(lambda: page.evaluate("id=>modById(id).pitchOctave===0", osc))
    fine_slider = node.get_by_role('slider', name='Fine (ct)', exact=True)
    assert [fine_slider.get_attribute('aria-value'+key) for key in ('min','now','max')] == ['-600','0.0','600']
    fine_slider.press('ArrowUp')
    wait_until(lambda: page.evaluate("id=>modById(id).pitchCents===1", osc))
    fine_slider.press('Shift+ArrowDown')
    wait_until(lambda: page.evaluate("id=>modById(id).pitchCents===.9", osc))
    fine_slider.evaluate("""async button=>{
        const y=100,travel=15*canvasViews.map.scale,capture=button.setPointerCapture;
        const send=(type,at)=>button.dispatchEvent(new PointerEvent(type,{pointerId:47,isPrimary:true,bubbles:true,
            buttons:type==='pointerup'?0:1,button:0,shiftKey:true,clientX:50,clientY:at}));
        try{button.setPointerCapture=()=>{};send('pointerdown',y);send('pointermove',y-travel);send('pointerup',y-travel);}
        finally{button.setPointerCapture=capture;}
        await edits;
    }""")
    wait_until(lambda: abs(page.evaluate("id=>modById(id).pitchCents", osc)-1.9) < 1e-9)
    fine = node.locator('input[data-param=pitchCents]')
    fine.fill('-17.34567')
    fine.press('Enter')
    fine.blur()
    wait_until(lambda: page.evaluate("id=>modById(id).pitchCents===-17.34567", osc))
    assert fine.input_value() == '-17.3' and fine_slider.get_attribute('aria-valuetext') == '-17.3 ct'
    wave = node.locator('select[data-param=oscWave]')
    assert wave.locator('option').all_text_contents() == ['Tri-Saw', 'Saw', 'Pulse', 'Triangle']
    path = node.locator('.modWave .traceLine')
    wait_until(lambda: path.get_attribute('d'))
    tri_saw = path.get_attribute('d')
    wave.select_option('pulse')
    wait_until(lambda: path.get_attribute('d') != tri_saw)
    factory_pulse = path.get_attribute('d')
    width_knob = node.get_by_role('slider', name='Pulse Width (%)', exact=True)
    assert [width_knob.get_attribute('aria-value'+key) for key in ('min','now','max')] == ['5','42','95']
    width_knob.press('Home')
    wait_until(lambda: page.evaluate("id=>modById(id).pulseWidth===.05", osc) and path.get_attribute('d') != factory_pulse)
    width_knob.press('End')
    wait_until(lambda: page.evaluate("id=>modById(id).pulseWidth===.95", osc))
    width_input = node.locator('input[data-param=pulseWidth]')
    width_input.fill('23.45678')
    width_input.press('Enter')
    width_input.blur()
    wait_until(lambda: abs(page.evaluate("id=>modById(id).pulseWidth", osc)-.2345678) < 1e-10)
    assert width_input.input_value() == '23.5'
    assert not page.locator('#params [data-param]').count()
    width_input.fill('50')
    width_input.press('Enter')
    width_input.blur()
    wait_until(lambda: page.evaluate("id=>modById(id).pulseWidth===.5", osc))
    detune = node.locator('input[data-param=detune]')
    detune.fill('6.43218')
    detune.press('Enter')
    detune.blur()
    wait_until(lambda: page.evaluate("id=>modById(id).detune===6.43218", osc))
    assert detune.input_value() == '6.4'
    assert node.locator('[aria-label="Detune (ct)"][role=slider]').get_attribute('aria-valuenow') == '6.4'
    warmth = node.locator('input[data-param=warmth]')
    warmth.fill('71.287')
    warmth.press('Enter')
    warmth.blur()
    wait_until(lambda: abs(page.evaluate("id=>modById(id).warmth", osc)-.71287) < 1e-10)
    fine.fill('-99.87654')
    fine.press('Enter')
    fine.blur()
    wait_until(lambda: page.evaluate("id=>modById(id).pitchCents===-99.87654", osc))
    assert fine.input_value() == '-99.9'
    for theme in ('dark', 'graphite'):
        preview_palette(page, theme)
        page.evaluate('mapRenderer.viewport.fit()')
        assert node.evaluate("""n=>[...n.querySelectorAll('.modDial, .modOptions .field, .oscPitch')].every(el=>{
            const r=el.getBoundingClientRect(),b=n.getBoundingClientRect();return r.width>0 && r.left>=b.left && r.right<=b.right+1;
        })""")
        if output := os.environ.get('RIGLOOM_OSC_PREVIEW_DIR'):
            node.screenshot(path=str(Path(output)/f'osc-{theme}.png'), animations='disabled')
    page.evaluate("async()=>{await addMod('lfo',{x:20,y:270});mapRenderer.viewport.fit()}")
    connect_lfo = """async id=>{
        const lfo=state.patch.mods.find(m=>m.kind==='lfo');
        const jack=(node,selector)=>document.querySelector('[data-node="'+node+'"] .port'+selector);
        const from=jack(lfo.id,'.output[data-port=value]'),to=jack(id,'.input[data-port=target]');
        const a=from.getBoundingClientRect(),b=to.getBoundingClientRect(),capture=from.setPointerCapture;
        const send=(type,r)=>from.dispatchEvent(new PointerEvent(type,{pointerId:42,isPrimary:true,bubbles:true,
            buttons:type==='pointerup'?0:1,button:0,clientX:r.left+r.width/2,clientY:r.top+r.height/2}));
        try{from.setPointerCapture=()=>{};send('pointerdown',a);send('pointermove',b);send('pointerup',b);}
        finally{from.setPointerCapture=capture;}
        await edits;
    }"""
    page.evaluate(connect_lfo, osc)
    menu = page.get_by_role('dialog', name='Select a Mapping Target')
    assert menu.locator('[data-key=pitchOctave] span').text_content() == 'Octave'
    assert not menu.locator('[data-key=tune], [data-key=fineTune]').count()
    assert menu.locator('[data-key=pitchCents] span').text_content() == 'Fine'
    assert menu.locator('[data-key=pulseWidth] span').text_content() == 'Pulse Width'
    menu.locator('[data-key=warmth]').evaluate('b=>b.click()')
    wait_until(lambda: page.evaluate("state.patch.modRoutes?.some(r=>r.key==='warmth')"))
    page.evaluate("async id=>{selectNodes([id],id);await renderParams()}", osc)
    depth = page.get_by_label('Depth (%)', exact=True)
    depth.fill('24')
    depth.press('Enter')
    depth.blur()
    wait_until(lambda: page.evaluate("state.patch.modRoutes[0].depth===.24"))
    warmth_dial = node.locator('.modDial:has(input[data-param=warmth])')
    wait_until(lambda: warmth_dial.locator('.modBand[d^=M]').count() == 1 and warmth_dial.locator('.modDot').count() == 1)
    page.evaluate(connect_lfo, osc)
    menu.locator('[data-key=pitchCents]').evaluate('b=>b.click()')
    wait_until(lambda: page.evaluate("state.patch.modRoutes.some(r=>r.key==='pitchCents' && r.label==='Fine')"))
    wait_until(lambda: node.locator('.modDial:has(input[data-param=pitchCents]) .modDot').count() == 1)
    page.evaluate(connect_lfo, osc)
    menu.locator('[data-key=pulseWidth]').evaluate('b=>b.click()')
    wait_until(lambda: page.evaluate("state.patch.modRoutes.some(r=>r.key==='pulseWidth' && r.label==='Pulse Width')"))
    wait_until(lambda: node.locator('.modDial:has(input[data-param=pulseWidth]) .modDot').count() == 1)
    page.evaluate("async id=>{await addSurfacePreset(sharinganPreset,undefined,[id]);await activateView('panel')}", osc)
    mirror = page.locator('.sharingan .modPanel[data-kind=osc]')
    wait_until(lambda: mirror.locator('.modDial:has(input[data-param=warmth]) .modDot').count() == 1)
    wait_until(lambda: mirror.locator('.modDial:has(input[data-param=pitchCents]) .modDot').count() == 1)
    wait_until(lambda: mirror.locator('.modDial:has(input[data-param=pulseWidth]) .modDot').count() == 1)
    mirror_width = mirror.locator('input[data-param=pulseWidth]')
    mirror_width.fill('31.654321')
    mirror_width.press('Enter')
    mirror_width.blur()
    wait_until(lambda: abs(page.evaluate("id=>modById(id).pulseWidth", osc)-.31654321) < 1e-10)
    assert mirror_width.input_value() == '31.7'
    mirror_tune = mirror.locator('input[data-param=pitchCents]')
    assert mirror_tune.input_value() == '-99.9'
    mirror_tune.fill('-6.54321')
    mirror_tune.press('Enter')
    mirror_tune.blur()
    wait_until(lambda: page.evaluate("id=>modById(id).pitchCents===-6.54321", osc))
    assert mirror_tune.input_value() == '-6.5'
    mirror.locator('select[data-param=oscWave]').select_option('saw')
    wait_until(lambda: page.evaluate("id=>modById(id).oscWave==='saw'", osc))
    page.evaluate("()=>$('save').click()")
    wait_until(lambda: page.evaluate("!$('save').disabled && !state.dirty"))
    with zipfile.ZipFile(work/'portable.vspst') as archive:
        chain = ET.fromstring(archive.read('chain.xml'))
        saved = json.loads(chain.find('Patch').text)
        voice = next(m for m in saved['mods'] if m['id'] == osc)
        assert chain.attrib['version'] == '52' and saved['mirrors'][0]['source'] == osc
        assert abs(voice['pulseWidth']-.31654321) < 1e-10
        assert voice['pitchCents'] == -6.54321 and voice['pitchOctave'] == 0
        assert voice['oscWave'] == 'saw' and voice['detune'] == 6.43218 and abs(voice['warmth']-.71287) < 1e-10
        preset_name = json.loads(archive.read('preset.json'))['name'] if 'preset.json' in archive.namelist() else 'portable'
    shutil.copy2(work/'portable.vspst', work/'presets'/'portable.vspst')
    start_preset_draft(page, work)
    assert page.evaluate("!state.patch.mods?.length")
    page.evaluate("()=>$('open').click()")
    marker = work/'preset-action.txt'
    marker.write_text(preset_name, encoding='utf-8')
    wait_until(lambda: not marker.exists() and page.evaluate("!$('open').disabled"))
    assert page.evaluate("id=>modById(id)", osc) == voice
    assert page.evaluate("state.patch.modRoutes") == saved['modRoutes']
    previous = page.evaluate("structuredClone(state.patch)")
    panels = Path(__file__).with_name('BuiltinParameterPanels.js').read_text(encoding='utf-8')
    try:
        page.evaluate("""async()=>{
            await commit(p=>{ for(const key of ['mods','modRoutes','midiLinks','controls','mirrors'])p[key]=[];
                p.links=[{from:'IN',to:'OUT'}];p.positions={}; });
            await activateView('map');
        }""")
        for theme in ('dark', 'graphite'):
            preview_palette(page, theme)
            page.evaluate(panels)
    finally:
        page.evaluate("async previous=>commit(p=>{for(const key of Object.keys(p))delete p[key];Object.assign(p,previous);})", previous)
    assert (index.read_bytes() if index.exists() else None) == initial_index
    assert not index.with_name('library-scan.lock').exists()
    print('PASS: OSC shelf, MIDI/audio, live Pulse Width, Octave and Fine drag and keys, precise node/sidebar/Sharingan inputs, both themes, PWM mappings and .vspst reopen.', flush=True)


def check_alt_warper_workspace(page, work):
    wait_until(lambda: (work / "workspace-ready").exists())
    warper = page.evaluate("""async()=>{
        await addMod('altWarper',{x:320,y:96});
        const warp=state.patch.mods.find(m=>m.kind==='altWarper');
        await commit(p=>{
            p.mods.push({...modDefaults('lfo'),id:'qa-warp-lfo',rate:.7,bipolar:true});
            p.controls=[{id:'qa-warp-control',type:'knob',name:'Warp Macro',min:0,max:1,value:.52,maps:[]}];
            p.positions['qa-warp-lfo']={x:24,y:285};
            p.positions.IN={x:24,y:96};p.positions.OUT={x:650,y:96};
            p.links=[{from:'IN',to:warp.id},{from:warp.id,to:'OUT'}];
        });
        mapRenderer.viewport.fit();return warp.id;
    }""")
    node = page.locator(f'[data-node="{warper}"]')
    mode = node.locator('select[data-param=warpMode]')
    assert mode.locator('option').all_text_contents() == [
        'Bend +', 'Bend -', 'Bend +/-', 'PWM', 'Asym +', 'Asym -', 'Asym +/-', 'Flip', 'Mirror',
        'Remap 1', 'Remap 2', 'Remap 3', 'Remap 4', 'Quantize', 'Odd/Even'
    ]
    for ports in ('.input[data-port=audio]', '.output[data-port=audio]', '.input[data-port=target]', '.input[data-port=mapping]'):
        assert node.locator('.port' + ports).count() == 1
    field = node.locator('input[data-param=windowMs]')
    field.fill('12.3489')
    field.press('Enter')
    field.blur()
    wait_until(lambda: page.evaluate("id=>modById(id).windowMs===12.3489", warper))
    assert field.input_value() == '12.3'
    amount = node.locator('input[data-param=warpAmount]')
    amount.fill('38.666')
    amount.press('Enter')
    amount.blur()
    readout = node.locator('.warperLive')
    wait_until(lambda: readout.text_content() == '38.7%')

    page.evaluate("""async id=>{
        const port=(node,selector)=>document.querySelector('[data-node="'+node+'"] '+selector);
        port(systemId('controller'),'.port.output[data-channel=qa-warp-control]').click();
        port(id,'.port.input[data-port=mapping]').click();
    }""", warper)
    menu = page.get_by_role('dialog', name='Select a Mapping Target')
    menu.locator('[data-key=warpAmount]').evaluate("button=>button.click()")
    wait_until(lambda: page.evaluate("state.patch.controls[0].maps[0]?.key==='warpAmount'"))

    page.evaluate("""async id=>{
        mapRenderer.viewport.fit();
        const from=document.querySelector('[data-node=qa-warp-lfo] .port.output[data-port=value]');
        const to=document.querySelector('[data-node="'+id+'"] .port.input[data-port=target]');
        const a=from.getBoundingClientRect(),b=to.getBoundingClientRect();
        const send=(type,r)=>from.dispatchEvent(new PointerEvent(type,{pointerId:42,isPrimary:true,bubbles:true,
            buttons:type==='pointerup'?0:1,button:0,clientX:r.left+r.width/2,clientY:r.top+r.height/2}));
        const capture=from.setPointerCapture;
        try{from.setPointerCapture=()=>{};send('pointerdown',a);send('pointermove',b);send('pointerup',b);}
        finally{from.setPointerCapture=capture;}
        await edits;
    }""", warper)
    menu.locator('[data-key=warpAmount]').evaluate("button=>button.click()")
    wait_until(lambda: page.evaluate("id=>state.patch.modRoutes?.some(r=>r.to===id&&r.key==='warpAmount')", warper))
    page.evaluate("async id=>{selectNodes([id],id);await renderParams();}", warper)
    depth = page.get_by_label('Depth (%)', exact=True)
    depth.fill('40')
    depth.press('Enter')
    depth.blur()
    wait_until(lambda: page.evaluate("state.patch.modRoutes[0].depth===.4"))
    (work / 'band-monitor').touch()
    wait_until(lambda: node.locator('.warperPreview .traceLine[d^=M]').count() == 1)
    first_amount = readout.text_content()
    wait_until(lambda: readout.text_content() != first_amount)

    def capture(label):
        if output := os.environ.get('RIGLOOM_WARPER_PREVIEW_DIR'):
            rect = node.bounding_box()
            page.screenshot(path=str(Path(output) / f'alt-warper-{label}.png'), animations='disabled',
                            clip=dict(x=rect['x']-14,y=rect['y']-4,width=rect['width']+28,height=rect['height']+8))

    capture('dark')
    mode.select_option('remap3')
    wait_until(lambda: page.evaluate("id=>modById(id).warpMode==='remap3'", warper))
    curve = node.locator('.warperCurve svg')
    assert curve.is_visible() and not node.locator('.warperPreview').is_visible()
    curve.evaluate("""svg=>{
        const p=new DOMPoint(111,40).matrixTransform(svg.getScreenCTM());
        svg.dispatchEvent(new MouseEvent('dblclick',{bubbles:true,clientX:p.x,clientY:p.y,button:0}));
    }""")
    wait_until(lambda: curve.locator('.curvePoint').count() == 5)
    value = node.locator('.warperPoints input[data-point=y]')
    value.fill('62.3456')
    value.press('Enter')
    value.blur()
    wait_until(lambda: page.evaluate("id=>modById(id).points.some(p=>Math.abs(p.y-.623456)<1e-10)", warper))
    capture('remap')
    preview_palette(page, 'graphite')
    capture('graphite')

    page.evaluate("async id=>{await addSurfacePreset(sharinganPreset,undefined,[id]);await activateView('panel');}", warper)
    mirror = page.locator('.sharingan .modPanel[data-kind=altWarper]')
    mirror.locator('select[data-param=warpMode]').select_option('remap4')
    wait_until(lambda: page.evaluate("id=>modById(id).warpMode==='remap4'", warper))
    page.evaluate("()=>$('save').click()")
    wait_until(lambda: (work/'portable.vspst').is_file() and page.evaluate("!$('save').disabled && !state.dirty"))
    with zipfile.ZipFile(work/'portable.vspst') as archive:
        chain = ET.fromstring(archive.read('chain.xml'))
        saved = json.loads(chain.find('Patch').text)
        node_state = next(m for m in saved['mods'] if m['id'] == warper)
        assert chain.attrib['version'] == '30' and saved['mirrors'][0]['source'] == warper
        assert node_state['warpMode'] == 'remap4' and node_state['windowMs'] == 12.3489
        assert any(abs(p['y']-.623456) < 1e-10 for p in node_state['points'])
        assert saved['modRoutes'][0]['depth'] == .4 and saved['controls'][0]['maps'][0]['key'] == 'warpAmount'
        preset_name = json.loads(archive.read("preset.json"))["name"] if "preset.json" in archive.namelist() else "portable"
    shutil.copy2(work / "portable.vspst", work / "presets" / "portable.vspst")
    start_preset_draft(page, work)
    assert page.evaluate("!state.patch.mods?.length")
    page.evaluate("()=>$('open').click()")
    marker = work / 'preset-action.txt'
    marker.write_text(preset_name, encoding="utf-8")
    wait_until(lambda: not marker.exists() and page.evaluate("!$('open').disabled"))
    restored = page.evaluate("()=>({mods:state.patch.mods,modRoutes:state.patch.modRoutes,mirrors:state.patch.mirrors})")
    assert next(m for m in restored["mods"] if m["id"] == warper) == node_state
    assert restored["modRoutes"] == saved["modRoutes"] and restored["mirrors"] == saved["mirrors"]
    print('PASS: Alt Warper node, all modes, Controller and LFO mappings, precision, editable Remap, themes, Sharingan and .vspst reopen.', flush=True)


def check_batch_sharingan(page):
    sources = page.evaluate("state.patch.mods.map(m=>m.id)")
    page.evaluate("()=>selectAllGraphNodes()")
    page.locator(".patchNode.modNode .nodeTitle").first.dispatch_event("contextmenu", {"button": 2})
    page.get_by_role("menuitem", name="Add to Panel", exact=True).evaluate("b=>b.click()")
    page.evaluate("()=>edits")
    cards = page.evaluate("state.patch.mirrors")
    assert sorted(card["source"] for card in cards) == sorted(sources)
    assert len({card["id"] for card in cards}) == len(sources)
    for i, card in enumerate(cards):
        a = card["bounds"]
        for other in cards[:i]:
            b = other["bounds"]
            assert (a["x"] + a["width"] <= b["x"] or b["x"] + b["width"] <= a["x"] or
                    a["y"] + a["height"] <= b["y"] or b["y"] + b["height"] <= a["y"])
    for redo in (False, True, False):
        page.locator("#chain").dispatch_event("keydown", {"key": "z", "ctrlKey": True, "shiftKey": redo})
        page.evaluate("()=>edits")
        assert page.evaluate("state.patch.mirrors??[]") == (cards if redo else [])


def check_builtin_wire_insert(page):
    page.evaluate("""async ()=>{
        await activateView('map');
        await commit(p=>{
            p.mods=[{...modDefaults('lrSplit'),id:'insert-split'},{...modDefaults('audioMixer'),id:'insert-mix'}];
            p.positions={IN:{x:16,y:100},'insert-split':{x:232,y:100},'insert-mix':{x:786,y:100},OUT:{x:1120,y:100}};
            p.links=[{from:'IN',to:'insert-split'},{from:'insert-split',fromPort:1,to:'insert-mix',gainDb:-6},
                {from:'insert-mix',to:'OUT'}];
        });
        camera.scale=.7;mapRenderer.viewport.fit({x:0,y:0},true);
    }""")

    def drop(kind):
        return page.evaluate("""kind=>{
            $('library').classList.add('open');$('search').value=kind==='gain'?'VCA':'LFO';$('search').oninput();
            const tile=document.querySelector('.modTile[data-kind="'+kind+'"]'), frame=$('chain').querySelector('.canvasFrame');
            const hit=[...frame.querySelectorAll('.cableHit')].find(h=>h.graphLink.from==='insert-split');
            const at=hit.getPointAtLength(hit.getTotalLength()*.5).matrixTransform(hit.getScreenCTM());
            const dataTransfer=new DataTransfer(),options={dataTransfer,bubbles:true,cancelable:true,clientX:at.x,clientY:at.y};
            tile.dispatchEvent(new DragEvent('dragstart',options));
            hit.dispatchEvent(new DragEvent('dragover',options));
            const highlighted=hit.previousElementSibling.classList.contains('insertTarget');
            hit.dispatchEvent(new DragEvent('drop',options));
            tile.dispatchEvent(new DragEvent('dragend',options));
            return highlighted;
        }""",kind)

    def links():
        return {tuple(edge) for edge in page.evaluate("state.patch.links.map(e=>[e.from,e.fromPort??0,e.to,e.toPort??0,e.gainDb??null])")}

    original=links()
    assert not drop('lfo')
    page.wait_for_function("()=>state.patch.mods.some(m=>m.kind==='lfo')")
    assert links()==original
    # An ineligible drop adds a loose node. Clear it from the cable before the valid drop.
    page.evaluate("""()=>commit(p=>{const lfo=p.mods.find(m=>m.kind==='lfo');
        p.positions[lfo.id]={x:480,y:430};})""")
    assert drop('gain')
    page.wait_for_function("()=>state.patch.mods.some(m=>m.kind==='gain')")
    gain=page.evaluate("state.patch.mods.find(m=>m.kind==='gain').id")
    assert links()==original-{('insert-split',1,'insert-mix',0,-6)}|{
        ('insert-split',1,gain,0,None),(gain,0,'insert-mix',0,-6)}

    point=page.evaluate("""()=>{
        camera.scale=.7;mapRenderer.viewport.fit({x:0,y:0},true);
        const cable=[...$('chain').querySelectorAll('.cableHit')].find(h=>h.graphLink.from==='IN');
        const p=cable.getPointAtLength(cable.getTotalLength()*.5).matrixTransform(cable.getScreenCTM());
        return {x:p.x,y:p.y};
    }""")
    title=page.locator(f'[data-node="{gain}"] .nodeTitle').bounding_box()
    assert title
    cdp=page.context.new_cdp_session(page)
    try:
        for action,at in [('touchStart',dict(x=title['x']+20,y=title['y']+10)),('touchMove',point),('touchEnd',None)]:
            cdp.send('Input.dispatchTouchEvent',dict(type=action,touchPoints=[] if at is None else [at]))
            page.evaluate("waitForCanvasPaint()")
    finally:
        cdp.detach()
    page.wait_for_function("id=>state.patch.links.some(e=>e.from==='IN'&&e.to===id)",arg=gain)
    moved=original-{('IN',0,'insert-split',0,None)}|{('IN',0,gain,0,None),(gain,0,'insert-split',0,None)}
    assert links()==moved

    page.locator('#chain').focus()
    page.keyboard.press('Delete')
    page.wait_for_function("id=>!modById(id)",arg=gain)
    assert links()==original
    page.keyboard.press('Control+z')
    page.wait_for_function("id=>!!modById(id)",arg=gain)
    assert links()==moved
    page.keyboard.press('Control+Shift+z')
    page.wait_for_function("id=>!modById(id)",arg=gain)
    assert links()==original
    print('PASS: built-in audio insertion, numbered ports, moving a serial insert, deletion and undo/redo.',flush=True)




def check_routing_group_bypass(page, work):
    plugin = page.evaluate("""async()=>{
        const {Path:path}=state.modules.find(module=>module.Path.endsWith('RigLoom.vst3'));
        const types=await request('inspect',{path});
        await add(path,types.find(type=>!type.instrument),{x:200,y:64});
        const plugin=state.chain.at(-1).id;
        await commit(p=>{
            p.mods=[
                {...modDefaults('gain'),id:'bypass-active'},
                {...modDefaults('gain'),id:'bypass-preselected',bypass:true},
                {...modDefaults('gain'),id:'bypass-outside'}
            ];
            p.links=[
                {from:'IN',to:plugin},{from:plugin,to:'bypass-active'},
                {from:'bypass-active',to:'bypass-preselected'},{from:'bypass-preselected',to:'bypass-outside'},
                {from:'bypass-outside',to:'OUT'}
            ];
        });
        selectNodes([plugin,'bypass-active','bypass-preselected','IN','OUT',systemId('controller'),systemId('analyzer')]);
        return plugin;
    }""")
    nodes = [plugin, "bypass-active", "bypass-preselected", "bypass-outside"]
    selection = page.evaluate("[...nodeSelection]")
    links = page.evaluate("state.patch.links")

    def read_bypass():
        return [page.locator(f'[data-node="{node}"] > .bypass').get_attribute("aria-pressed") == "true" for node in nodes]

    def click_bypass(node):
        page.locator(f'[data-node="{node}"] > .bypass').evaluate("button => button.click()")
        page.evaluate("()=>edits")

    def history(redo=False):
        page.locator("#chain").dispatch_event("keydown", {"key": "z", "ctrlKey": True, "shiftKey": redo})
        page.evaluate("()=>edits")

    assert read_bypass() == [False, False, True, False]
    click_bypass("bypass-preselected")
    assert read_bypass() == [True, True, True, False] and page.evaluate("[...nodeSelection]") == selection
    history()
    assert read_bypass() == [False, False, True, False]
    history(redo=True)
    assert read_bypass() == [True, True, True, False]
    click_bypass(plugin)
    assert read_bypass() == [False, False, False, False]
    click_bypass("bypass-outside")
    assert read_bypass() == [False, False, False, True]
    history()
    click_bypass("bypass-active")
    assert read_bypass() == [True, True, True, False] and page.evaluate("state.patch.links") == links

    page.evaluate("() => $('save').click()")
    wait_until(lambda: page.evaluate("!$('saveMenuButton').disabled && !state.dirty"))
    shutil.copy2(work / "portable.vspst", work / "presets" / "Batch Bypass QA.vspst")
    page.evaluate("() => $('open').click()")
    marker = work / "preset-action.txt"
    marker.write_text("Batch Bypass QA", encoding="utf-8")
    wait_until(lambda: not marker.exists() and page.evaluate("!$('open').disabled && state.name==='Batch Bypass QA'"))
    assert read_bypass() == [True, True, True, False] and page.evaluate("state.patch.links") == links
    print("PASS: Routing batch bypass, mixed selection, one-step undo and redo, and preset recall.", flush=True)


def check_edit_history(page,work):
    def toolbar(action='status'):
        marker=work/'history-action'
        pending=work/'pending-history-action'
        pending.write_text(action);pending.replace(marker)
        wait_until(lambda:not marker.exists())
        return json.loads((work/'history-status').read_text(encoding='utf-8-sig'))
    def count(n):
        page.wait_for_function("n=>(state.patch.mods??[]).length===n",arg=n)
    assert toolbar()=={'Undo':False,'Redo':False}
    page.evaluate("()=>addMod('invert')")
    count(1)
    assert toolbar('Undo')=={'Undo':True,'Redo':False}
    count(0)
    assert toolbar('Redo')=={'Undo':False,'Redo':True}
    count(1)
    page.evaluate("""async()=>{await commit(p=>{p.regions=[{id:'history-region',name:'Region',
        bounds:{x:24,y:48,width:200,height:160}}];});}""")
    page.keyboard.press('Control+z')
    page.wait_for_function("()=>!state.patch.regions?.length")
    page.keyboard.press('Control+Shift+z')
    page.wait_for_function("()=>state.patch.regions?.[0]?.id==='history-region'")
    page.evaluate("async()=>{await deleteGraphNodes([state.patch.mods[0].id]);}")
    count(0)
    page.keyboard.press('Control+z');count(1)
    page.evaluate("()=>addMod('ad')");count(2)
    assert toolbar()=={'Undo':True,'Redo':False}
    check_batch_sharingan(page)
    field=page.locator('[data-mod-kind="ad"] input[data-param="attack"]')
    for value in ['25.4','38.2','55.5']:
        field.fill(value)
        page.wait_for_function("v=>state.patch.mods.find(m=>m.kind==='ad').attack===v",arg=float(value))
    field.blur();page.keyboard.press('Control+z')
    page.wait_for_function("()=>document.querySelector('[data-mod-kind=ad] input[data-param=attack]').value==='10.0'")
    page.keyboard.press('Control+Shift+z')
    page.wait_for_function("()=>document.querySelector('[data-mod-kind=ad] input[data-param=attack]').value==='55.5'")
    dial=field.locator('xpath=ancestor::*[contains(@class,"modDial")][1]').get_by_role('slider')
    dial.scroll_into_view_if_needed()
    bounds=dial.bounding_box();x=bounds['x']+bounds['width']/2;y=bounds['y']+bounds['height']/2
    cdp=page.context.new_cdp_session(page)
    try:
        for kind,dy in [('touchStart',0),('touchMove',-7),('touchMove',-14),('touchMove',-21),('touchEnd',0)]:
            cdp.send('Input.dispatchTouchEvent',dict(type=kind,touchPoints=[] if kind=='touchEnd' else [dict(x=x,y=y+dy)]))
            page.evaluate("()=>edits")
    finally:cdp.detach()
    assert field.input_value()!='55.5'
    page.keyboard.press('Control+z')
    page.wait_for_function("()=>document.querySelector('[data-mod-kind=ad] input[data-param=attack]').value==='55.5'")
    for _ in range(8):
        if not toolbar()['Undo']:break
        page.keyboard.press('Control+z')
        page.evaluate("()=>edits")
    assert toolbar()=={'Undo':False,'Redo':True}
    assert not page.evaluate("state.dirty")
    check_routing_group_bypass(page,work)
    start_preset_draft(page, work)
    wait_until(lambda:toolbar()=={'Undo':False,'Redo':False})
    print("PASS: native history icons, shortcuts, Routing deletion, Panel edits, grouped input, branching and New.",flush=True)
    check_builtin_wire_insert(page)
    check_routing_parameter_refresh(page,work)


def check_routing_parameter_refresh(page,work):
    page.evaluate("""async()=>{
        await commit(p=>{
            p.mods=[{...modDefaults('bandSplit'),id:'refresh-bands'},
                {...modDefaults('scanner'),id:'refresh-scan'},
                {...modDefaults('lfo'),id:'refresh-lfo'}];
            p.positions={IN:{x:20,y:60},'refresh-bands':{x:170,y:60},
                'refresh-scan':{x:480,y:60},'refresh-lfo':{x:170,y:275},OUT:{x:780,y:60}};
            p.links=[{from:'IN',to:'refresh-bands'},{from:'refresh-bands',to:'refresh-scan'},
                {from:'refresh-bands',fromPort:1,to:'refresh-scan',toPort:1},{from:'refresh-scan',to:'OUT'}];
            p.modRoutes=[];
        });
    }""")
    field=page.locator('[data-node=refresh-scan] .scannerReadout')
    meter=page.locator('[data-node=refresh-bands] .bandLevel').first
    wire=page.locator('.cableHit[data-from=refresh-bands][data-to=refresh-scan]').first
    audio=work/'band-monitor'
    try:
        audio.touch()
        wait_until(lambda:meter.evaluate("e=>Number(e.style.transform.slice(7,-1))>0"))
        for theme,value in [('dark',20),('graphite',55)]:
            preview_palette(page,theme)
            before=wire.get_attribute('d')
            changes=page.evaluate("""async ([phase,value])=>{
                const handle=document.querySelector('[data-node=refresh-bands] [role=slider]');
                let changes=0;
                const observer=new MutationObserver(records=>changes+=records.length);
                observer.observe(handle,{attributes:true,attributeFilter:['aria-valuenow']});
                try{
                    for(const [selector,next] of [['[data-node=refresh-lfo] [data-param=phase]',phase],
                        ['[data-node=refresh-scan] .scannerReadout',value]]){
                        const input=document.querySelector(selector);
                        input.value=String(next);input.dispatchEvent(new Event('input',{bubbles:true}));
                        await edits;
                    }
                    return changes+observer.takeRecords().length;
                }finally{observer.disconnect();}
            }""",[value*2,value])
            assert changes==0
            assert abs(page.evaluate("modById('refresh-lfo').phase")-value/180)<1e-6
            assert page.evaluate("modById('refresh-scan').scan")==value/100
            assert float(field.input_value())==value and wire.get_attribute('d')==before
        page.evaluate("()=>replayHistory('undo')")
        assert page.evaluate("modById('refresh-scan').scan")==.2
        page.evaluate("()=>replayHistory('redo')")
        assert page.evaluate("modById('refresh-scan').scan")==.55
        print('PASS: Routing parameter edits avoid unrelated redraws during playback in both themes and preserve wires and history.',flush=True)
    finally:
        audio.unlink(missing_ok=True)


def check_sharingan(page, plugin):
    cards = page.locator(".mirrorStage .sharingan")
    if plugin:
        assert cards.count() == 2
        wait_until(lambda: page.evaluate("nodeEditorSizes.get('fx')?.hasFrame && editorFrames.has('fx')"))
        wait_until(lambda: page.evaluate("!!mirrorPluginItems(1)[0]?.bounds"))
        assert page.evaluate("mirrorPluginItems(1).length") == 1
        x = page.evaluate("mirrorPluginItems(1)[0].bounds[0]")
        cards.nth(1).locator(".mirrorPlugin").evaluate("slot => slot.click()")
        wait_until(lambda: page.evaluate("mirrorPluginItems(1)[0].bounds[0]") > x + 100)
        assert cards.first.locator(".mirrorPluginFace").evaluate("f=>f.style.backgroundImage.startsWith('url(')")
    else:
        cards.locator(".liveScopeLayer").wait_for(state="attached")
        rate = cards.locator("[data-param=rate]")
        rate.fill("2.73")
        rate.press("Tab")
        page.evaluate("()=>edits")
        assert page.evaluate("async()=>(await request('patch')).mods[0].rate") == 2.73
    assert page.locator(".mirrorStage .sharingan > .bypass").count() == 0
    assert cards.locator(".widgetTitle").evaluate_all(
        "titles=>titles.length>0&&titles.every(t=>getComputedStyle(t).paddingRight===getComputedStyle(t).paddingLeft)")


def host_space_counts(work):
    def read_counts():
        try:
            return json.loads((work / "transport-counts.json").read_text(encoding="utf-8-sig"))
        except PermissionError:
            return None
    return wait_until(read_counts, timeout=2)


def expect_host_space(page, work, control, hold=False):
    before = host_space_counts(work)
    control.focus()
    page.keyboard.down("Space")
    try:
        if hold:
            page.keyboard.down("Space")
        expected = {key: count + 1 for key, count in before.items()}
        wait_until(lambda: host_space_counts(work) == expected, timeout=5)
    finally:
        page.keyboard.up("Space")
    assert host_space_counts(work) == expected


def check_knob_transport_focus(page, work, node):
    knob = node.locator('.faceInput[aria-label="Cutoff"]')
    number = node.locator('input[data-param="cutoffHz"]')
    outline = "input=>getComputedStyle(input.closest('.controlFace')).outlineStyle"
    cdp = page.context.new_cdp_session(page)
    try:
        for theme in ('dark', 'graphite'):
            preview_palette(page, theme)
            bounds = knob.bounding_box()
            assert bounds
            page.evaluate("document.activeElement.blur()")
            point = dict(x=bounds['x'] + bounds['width']/2, y=bounds['y'] + bounds['height']/2)
            cdp.send('Input.dispatchMouseEvent', dict(type='mousePressed', button='left', clickCount=1, **point))
            cdp.send('Input.dispatchMouseEvent', dict(type='mouseReleased', button='left', clickCount=1, **point))
            expect(knob).to_be_focused()
            before = knob.evaluate(outline)
            value = knob.get_attribute('aria-valuenow')
            expect_host_space(page, work, knob, hold=True)
            assert (before, knob.evaluate(outline)) == ('none', 'none'), f'{theme}: pointer selection showed a knob outline'
            assert knob.get_attribute('aria-valuenow') == value

            number.focus()
            page.keyboard.press('Shift+Tab')
            expect(knob).to_be_focused()
            assert knob.evaluate(outline) == 'solid'
            knob.press('ArrowUp')
            wait_until(lambda: knob.get_attribute('aria-valuenow') != value)
            expect_host_space(page, work, knob)
            assert knob.evaluate(outline) == 'solid'
    finally:
        cdp.detach()


def check_transport_keys(page, work):
    wait_until(lambda: (work / "workspace-ready").is_file())
    assert host_space_counts(work) == {"down": 4, "up": 4}
    node_id = page.evaluate("""async()=>{
        await addMod('filter',{x:240,y:100});
        return state.patch.mods.find(m=>m.kind==='filter').id;
    }""")
    node = page.locator(f'[data-node="{node_id}"]')
    bypass = node.locator("button.bypass")
    bypass.evaluate("b=>{b.focus();b.click();}")
    wait_until(lambda: bypass.get_attribute("aria-pressed") == "true")
    expect_host_space(page, work, bypass, hold=True)
    assert bypass.get_attribute("aria-pressed") == "true"
    bypass.press("Enter")
    wait_until(lambda: bypass.get_attribute("aria-pressed") == "false")
    check_knob_transport_focus(page, work, node)

    dropdown = node.locator("select").first
    dropdown.select_option(index=1)
    page.evaluate("()=>edits")
    value = dropdown.input_value()
    expect_host_space(page, work, dropdown)
    assert dropdown.input_value() == value
    number = node.locator('input[type="number"]').first
    value = number.input_value()
    expect_host_space(page, work, number)
    assert number.input_value() == value
    cable = page.locator('#chain .cableHit').first
    expect_host_space(page, work, cable)
    assert page.evaluate("selectedWire === null")
    cable.press("Enter")
    assert page.evaluate("selectedWire !== null")

    page.evaluate("()=>$('libraryToggle').click()")
    search = page.locator("#search")
    search.fill("Rig")
    before = host_space_counts(work)
    search.press("Space")
    assert search.input_value() == "Rig " and host_space_counts(work) == before
    page.evaluate("()=>$('libraryToggle').click()")
    page.evaluate("()=>$('exportReview').showModal()")
    page.locator("#reviewConnections").press("Space")
    assert not page.evaluate("$('exportReview').open") and host_space_counts(work) == before

    page.evaluate("()=>activateView('panel')")
    trigger = page.locator('[data-control="transport-trigger"] .faceInput')
    expect_host_space(page, work, trigger)
    assert page.evaluate("state.patch.controls.find(c=>c.id==='transport-trigger').value") == 0
    page.keyboard.down("Enter")
    try:
        wait_until(lambda: page.evaluate("state.patch.controls.find(c=>c.id==='transport-trigger').value === 100"))
    finally:
        page.keyboard.up("Enter")
    wait_until(lambda: page.evaluate("state.patch.controls.find(c=>c.id==='transport-trigger').value === 0"))
    print("PASS: Routing and Panel Space reach the test DAW once, while text, dialogs and Enter retain their actions.", flush=True)


def check_panel_components(page, work):
    wait_until(lambda: (work / "workspace-ready").is_file())
    (work/'band-monitor').touch()
    page.evaluate("""async () => {
        await commit(p=>{
            (p.mods??=[]).push({...modDefaults('filter'),id:'qa-filter',cutoffHz:1725.18},
                        {...modDefaults('lfo'),id:'qa-lfo',rate:2,bipolar:true});
            p.positions['qa-filter']={x:370,y:110};p.positions['qa-lfo']={x:112,y:265};
            p.links=[{from:'IN',to:'qa-filter'},{from:'qa-filter',to:'OUT'}];
            p.modRoutes=[{from:'qa-lfo',to:'qa-filter',key:'cutoffHz',depth:.12}];
            p.controls.push({id:'level',name:'Blend',type:'knob',min:0,max:100,value:20,maps:[],
                bounds:{x:6,y:6,width:112,height:112}});
        });
        await activateView('panel');
    }""")
    for kind in ('snapshotBar','modeSelector','modulationScope','parameterReadout','analyzer-correlation','snapshotMorph'):
        tile = page.locator(f'[data-preset="{kind}"]')
        assert tile.is_visible(), kind
        tile.evaluate("button=>button.click()")
        page.evaluate("()=>edits")
    identifiers = page.evaluate("""()=>Object.fromEntries([...state.patch.panelWidgets,...state.patch.analyzers].map(w=>[w.kind,w.id]))""")
    assert len(identifiers) == 6, identifiers
    for kind, key in identifiers.items():
        assert page.locator(f'[data-control="{key}"]').count() == 1, kind
    page.evaluate("""async ids=>{
        await request('controlValue',{id:'level',value:20});
        const a=await request('panelSnapshotAction',{action:'create'});
        await request('controlValue',{id:'level',value:80});
        const b=await request('panelSnapshotAction',{action:'create'});
        await commit(p=>{
            panelItem(p,ids.snapshotBar).snapshots=[a,b];
            Object.assign(panelItem(p,ids.snapshotMorph),{a,b});
            Object.assign(panelItem(p,ids.parameterReadout),{node:'qa-filter',key:'cutoffHz',showBase:true});
            panelItem(p,ids.correlation).source='IN';
        });
        await activateView('map');
    }""", identifiers)
    # The CDP touch events stay inside the isolated WebView.
    page.evaluate("()=>mapRenderer.viewport.fit()")
    source = page.locator('[data-node="qa-lfo"] .port.output[data-port="value"]').bounding_box()
    dest = page.locator(f'.analyzerNode .port.input[data-channel="{identifiers["modulationScope"]}"]').bounding_box()
    assert source and dest, "Missing Modulation Scope ports"
    cdp = page.context.new_cdp_session(page)
    try:
        cdp.send("Emulation.setTouchEmulationEnabled", {"enabled": True})
        for event, rect in (("touchStart",source),("touchMove",dest),("touchEnd",None)):
            points = [] if rect is None else [dict(x=rect["x"]+rect["width"]/2,y=rect["y"]+rect["height"]/2,id=1)]
            cdp.send("Input.dispatchTouchEvent",dict(type=event,touchPoints=points))
    finally:
        cdp.send("Emulation.setTouchEmulationEnabled",{"enabled":False})
        cdp.detach()
    wait_until(lambda:page.evaluate("id=>panelItem(state.patch,id).source", identifiers["modulationScope"]) == "qa-lfo")
    page.evaluate("""async id=>{
        await activateView('panel');
        choosePanelItems([id],id);await renderParams();
    }""", identifiers["modeSelector"])
    page.get_by_label("Target Node", exact=True).select_option("qa-filter")
    wait_until(lambda:page.get_by_label("Target Parameter", exact=True).locator('option[value="mode"]').count()==1)
    page.get_by_label("Target Parameter", exact=True).select_option("mode")
    mode = page.locator(f'[data-control="{identifiers["modeSelector"]}"]')
    hp = mode.get_by_role("button", name="HP", exact=True)
    wait_until(lambda:hp.count()==1)
    hp.evaluate("button=>button.click()")
    wait_until(lambda:hp.get_attribute('aria-pressed')=='true')
    reading = page.locator(f'[data-control="{identifiers["parameterReadout"]}"]')
    wait_until(lambda:reading.locator('small').inner_text()=='Base 1.7 kHz')
    assert reading.locator('output').evaluate("v=>v.clientHeight>=22"), "Parameter readout needs room for both lines"
    assert mode.locator('.panelButtonStrip').evaluate("strip=>strip.scrollHeight===strip.clientHeight"), "Default Filter choices fit without scrolling"
    scope = page.locator(f'[data-control="{identifiers["modulationScope"]}"] .modulationScopeTrace')
    wait_until(lambda:(scope.get_attribute('d') or '').startswith('M'))
    meter = page.locator(f'[data-control="{identifiers["correlation"]}"] .correlationFace output')
    wait_until(lambda:meter.inner_text() in ('1','1.0'))
    bar = page.locator(f'[data-control="{identifiers["snapshotBar"]}"]')
    a = bar.get_by_role("button",name="Snapshot 1",exact=True)
    a.evaluate("button=>button.click()")
    wait_until(lambda:a.get_attribute('aria-pressed')=='true')
    morph = page.locator(f'[data-control="{identifiers["snapshotMorph"]}"] input')
    morph.evaluate("""input=>{
        input.value=.5;
        input.dispatchEvent(new Event('input',{bubbles:true}));
        input.dispatchEvent(new Event('change',{bubbles:true}));
    }""")
    wait_until(lambda:page.evaluate("async()=>Math.abs((await request('patch')).controls[0].value-50)<1e-6"))
    def move_morph(value, end):
        morph.evaluate("""(input,[value,end])=>{
            input.value=value;
            input.dispatchEvent(new Event('input',{bubbles:true}));
            if(end)input.dispatchEvent(new Event('change',{bubbles:true}));
        }""", [value,end])
    move_morph(.25,False)
    wait_until(lambda:page.evaluate("async()=>Math.abs((await request('patch')).controls[0].value-35)<1e-6"))
    page.evaluate("()=>request('controlValue',{id:'level',value:37})")
    move_morph(.75,True)
    wait_until(lambda:page.evaluate("async()=> (await request('patch')).panelWidgets.find(w=>w.kind==='snapshotMorph').value===.75"))
    taken_over = page.evaluate("async()=> (await request('patch')).controls[0].value")
    assert abs(taken_over-37)<1e-4, taken_over
    move_morph(.5,True)
    wait_until(lambda:page.evaluate("async()=>Math.abs((await request('patch')).controls[0].value-50)<1e-6"))
    preference = work/'local'/'RigLoom'/'appearance.txt'
    preference.parent.mkdir(exist_ok=True,parents=True)
    dual = page.locator('#dualView')
    cards = [page.locator(selector) for selector in (
        '#chain [data-node="IN"]', '#chain [data-node="qa-filter"]', '#surfaceCanvas [data-control="level"]')]

    def selection_style(card):
        return card.evaluate("""async card=>{
            const title=card.querySelector('.nodeTitle,.widgetTitle');
            const transitions=[...card.getAnimations(),...title.getAnimations()];
            await Promise.all(transitions.map(animation=>animation.finished));
            const frame=getComputedStyle(card);
            return [frame.borderColor,frame.boxShadow,getComputedStyle(title).backgroundColor];
        }""")

    for palette in ('graphite', 'dark'):
        preference.write_text(palette,encoding='utf-8')
        wait_until(lambda:page.evaluate("document.body.dataset.skin")==palette)
        assert page.evaluate("""() => [...document.querySelectorAll('.panelComponent')].every(card=>{
            const r=card.getBoundingClientRect(),title=card.querySelector('.widgetTitle');
            return r.width>70&&r.height>60&&title.getBoundingClientRect().height>10;
        })""")
        off = mode.locator('.panelChoice[aria-pressed="false"]').first
        expected = 'rgb(32, 33, 36)' if palette=='graphite' else 'rgb(64, 65, 67)'
        wait_until(lambda:off.evaluate("button=>getComputedStyle(button).backgroundColor")==expected)
        if output := os.environ.get('RIGLOOM_PANEL_EDITOR_PREVIEW'):
            page.screenshot(path=str(Path(output)/f'editor-{palette}.png'),animations='disabled')
        dual.evaluate('button=>button.click()')
        page.evaluate("()=>{selectNodes([]);setPanelSelection([])}")
        before = [selection_style(card) for card in cards]
        page.evaluate("()=>{selectNodes(['IN','qa-filter'],'qa-filter');setPanelSelection(['level'])}")
        for card, unselected in zip(cards, before):
            selected = selection_style(card)
            assert selected[:2] == unselected[:2] and selected[2] != unselected[2], (palette, unselected, selected)
        dual.press('Tab')
        assert page.locator('#gridSnap').evaluate("""button=>{
            const style=getComputedStyle(button),swatch=document.createElement('span');
            swatch.style.color=style.getPropertyValue('--muted').trim();
            return button.matches(':focus-visible') && style.outlineStyle==='solid' && style.outlineColor===swatch.style.color;
        }"""), palette
        dual.evaluate('button=>button.click()')
        page.evaluate("id=>setPanelSelection([id])", identifiers["modeSelector"])
    print('PASS: Routing and Panel selections use a face highlight and a separate neutral keyboard focus in both themes.', flush=True)
    page.evaluate("()=>$('save').click()")
    wait_until(lambda:(work/'portable.vspst').is_file() and page.evaluate("!state.dirty"))
    with zipfile.ZipFile(work/'portable.vspst') as archive:
        chain=ET.fromstring(archive.read('chain.xml'))
        saved=json.loads(chain.find('Patch').text)
        assert chain.attrib['version']=='33' and len(saved['panelWidgets'])==5, saved
        assert saved['mods'][0]['mode']=='hp' and saved['analyzers'][0]['kind']=='correlation'
        assert next(w for w in saved['panelWidgets'] if w['kind']=='snapshotMorph')['value']==.5
    print('PASS: all six Panel components in the embedded editor, live bindings, Snapshot recall, morph and v33 save.',flush=True)


def check_image_scanner_workspace(page, work):
    import base64
    import struct
    import zlib

    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

    source = work / 'Scan Stripes.png'
    rows = bytearray()
    for y in range(32):
        rows.append(0)
        for x in range(64):
            rows.extend((4*x, 8*y, 255-4*x, 255))
    png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack(">IIBBBBB", 64, 32, 8, 6, 0, 0, 0))
    png += chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b'')
    source.write_bytes(png)
    index = work / 'local' / 'Snapshot Tool' / 'library-index-v1.json'
    initial_index = index.read_bytes() if index.exists() else None

    wait_until(lambda: (work / 'workspace-ready').exists())
    scanner = page.evaluate("""async()=>{
        await activateView('map');
        $('search').value='Image Scanner';$('search').oninput();
        const tile=document.querySelector('.modTile[data-kind=imageScanner]');
        if(!tile||!tile.querySelector('use[href$="#imageScanner"]'))throw Error('Missing Image Scanner shelf tile');
        await addMod('imageScanner',{x:38,y:100});
        mapRenderer.viewport.fit();
        return state.patch.mods.find(m=>m.kind==='imageScanner').id;
    }""")
    node = page.locator(f'[data-node="{scanner}"]')
    assert node.get_by_role('button', name='Load Image').is_visible()
    assert not node.locator('.port.input[data-port=audio],.port[data-port=midi]').count()
    photo = node.locator('.imageScanPreview image')
    image_field = node.locator('input[type=file]')
    image_field.set_input_files(source)
    wait_until(lambda: (photo.get_attribute('href') or '').startswith('data:image/png;base64,'))
    assert node.get_by_role('button', name='Replace Image').get_attribute('title') == 'Replace Image · 64 × 32 px'
    image_field.set_input_files(dict(name='Bad.png', mimeType='image/png', buffer=b'invalid image'))
    wait_until(lambda: page.locator('#notice').inner_text().find('readable PNG or JPEG') >= 0)
    assert page.evaluate("id=>modById(id).image.name", scanner) == source.name

    options = node.locator('select[data-param=imageStep]')
    assert options.locator('option').all_text_contents() == ['4 px','8 px','16 px','32 px','64 px']
    options.select_option('4')
    node.locator('select[data-param=imageBlend]').select_option('divide')
    rate = node.locator('input[data-param=imageRateX]')
    rate.fill('110.012345')
    rate.press('Enter')
    rate.blur()
    wait_until(lambda: page.evaluate("id=>modById(id).imageRateX===110.012345", scanner))
    assert rate.input_value() == '110'
    node.locator('select[data-param=imageLoop]').select_option('pingPong')
    node.locator('select[data-param=imageBipolar]').select_option('false')
    node.locator('.imageScanPreview').press('ArrowRight')
    wait_until(lambda: page.evaluate("id=>modById(id).imageStartX>0", scanner))

    page.evaluate("""async scanner=>{
        await addMod('filter',{x:390,y:100});
        await addMod('trigger',{x:-280,y:100});
        await addMod('lfo',{x:390,y:20});
        await commit(p=>{
            p.links=[];
            const filter=p.mods.find(m=>m.kind==='filter').id,trigger=p.mods.find(m=>m.kind==='trigger').id;
            const lfo=p.mods.find(m=>m.kind==='lfo').id;
            p.positions[trigger]={x:24,y:20};p.positions[scanner]={x:24,y:308};
            p.positions[filter]={x:315,y:308};p.positions.OUT={x:625,y:308};
            p.positions[lfo]={x:326,y:20};
        });
        camera.scale=.8;mapRenderer.viewport.fit({x:0,y:0},true);
    }""", scanner)
    drag = """async([from,output,to,input,body=false])=>{
        const find=(id,side,type)=>document.querySelector('[data-node="'+id+'"] .port.'+side+'[data-port="'+type+'"]');
        const a=find(from,'output',output),b=find(to,'input',input);
        const start=a.getBoundingClientRect(),end=(body?b.closest('.patchNode').querySelector('.nodeTitle'):b).getBoundingClientRect();
        const capture=a.setPointerCapture;
        const send=(type,r)=>a.dispatchEvent(new PointerEvent(type,{pointerId:51,isPrimary:true,bubbles:true,
            buttons:type==='pointerup'?0:1,button:0,clientX:r.left+r.width/2,clientY:r.top+r.height/2}));
        try{
            a.setPointerCapture=()=>{};send('pointerdown',start);send('pointermove',end);
            const hit=document.elementFromPoint(end.x+end.width/2,end.y+end.height/2);
            if(!b.classList.contains('wireHover'))throw Error(JSON.stringify({
                from,output,to,input, hit:hit?.className, hitNode:hit?.closest('.patchNode')?.dataset.node,
                end:[end.x,end.y,end.width,end.height], viewport:[innerWidth,innerHeight],
                candidate:b.classList.contains('wireCandidate')
            }));
            send('pointerup',end);
        }
        finally{a.setPointerCapture=capture;}
        await edits;
    }"""
    effect = page.evaluate("state.patch.mods.find(m=>m.kind==='filter').id")
    trigger = page.evaluate("state.patch.mods.find(m=>m.kind==='trigger').id")
    page.evaluate(drag, [trigger, 'gate', scanner, 'reset'])
    page.evaluate(drag, [scanner, 'audio', effect, 'audio'])
    page.evaluate(drag, [effect, 'audio', 'OUT', 'audio'])
    page.evaluate(drag, [scanner, 'value', effect, 'target'])
    menu = page.get_by_role('dialog', name='Select a Mapping Target')
    menu.locator('[data-key=cutoffHz]').evaluate('b=>b.click()')
    wait_until(lambda: page.evaluate("state.patch.modRoutes?.some(r=>r.key==='cutoffHz')"))
    assert page.evaluate("([id,trigger])=>triggerSource(modById(id))===trigger", [scanner, trigger])
    lfo = page.evaluate("state.patch.mods.find(m=>m.kind==='lfo').id")
    page.evaluate(drag, [lfo, 'value', scanner, 'target', True])
    for key in ('imageRateX','imageRateY','imageColorMix'):
        assert menu.locator(f'[data-key={key}]').is_visible()
    menu.locator('[data-key=imageColorMix]').evaluate('b=>b.click()')
    wait_until(lambda: page.evaluate("id=>state.patch.modRoutes.some(r=>r.to===id&&r.key==='imageColorMix')", scanner))
    for selected in (scanner, effect):
        page.evaluate("async id=>{selectNodes([id],id);await renderParams()}", selected)
        assert page.get_by_label('Depth (%)', exact=True).count() == (2 if selected==scanner else 1)
    page.evaluate("async id=>{selectNodes([id],id);await renderParams()}", scanner)
    for theme in ('dark', 'graphite'):
        preview_palette(page, theme)
        page.evaluate('mapRenderer.viewport.fit()')
        assert node.evaluate("""n=>[...n.querySelectorAll('.imageScanPreview,.modOptions .field,.modDial')].every(control=>{
            const r=control.getBoundingClientRect(),b=n.getBoundingClientRect();
            return r.width>0&&r.left>=b.left&&r.right<=b.right+1;
        })""")
        assert node.locator('.imageScanPreview').evaluate(
            "b=>b.querySelector('svg').clientHeight>=b.clientHeight-2")
        if output := os.environ.get('RIGLOOM_IMAGE_PREVIEW_DIR'):
            node.screenshot(path=str(Path(output)/f'image-scanner-{theme}.png'), animations='disabled')

    page.evaluate("async id=>{await addSurfacePreset(sharinganPreset,undefined,[id]);await activateView('panel')}", scanner)
    mirror = page.locator('.sharingan .modPanel[data-kind=imageScanner]')
    wait_until(lambda: (mirror.locator('image').get_attribute('href') or '').startswith('data:image/png;base64,'))
    ratio = mirror.locator('input[data-param=imageColorMix]')
    ratio.fill('27.4123')
    ratio.press('Enter')
    ratio.blur()
    wait_until(lambda: abs(page.evaluate("id=>modById(id).imageColorMix", scanner)-.274123) < 1e-10)
    assert ratio.input_value() == '27.4'

    page.evaluate("()=>$('save').click()")
    wait_until(lambda: page.evaluate("!$('save').disabled && !state.dirty"))
    with zipfile.ZipFile(work/'portable.vspst') as archive:
        chain = ET.fromstring(archive.read('chain.xml'))
        patch = json.loads(chain.find('Patch').text)
        stored = next(module for module in patch['mods'] if module['id']==scanner)
        assert chain.attrib['version'] == '40'
        assert base64.b64decode(chain.find('Images/Image').text) == png
        assert stored['imageRateX'] == 110.012345 and abs(stored['imageColorMix']-.274123) < 1e-10
        assert stored['imageBipolar'] is False and stored['imageLoop'] == 'pingPong' and stored['imageBlend'] == 'divide'
        assert {'from':scanner,'to':effect} in patch['links'] and patch['modRoutes'][0]['from'] == scanner
        preset_name = json.loads(archive.read('preset.json'))['name'] if 'preset.json' in archive.namelist() else 'portable'
    source.rename(work/'moved-original.png')
    shutil.copy2(work/'portable.vspst', work/'presets'/'portable.vspst')
    start_preset_draft(page, work)
    assert page.evaluate("!state.patch.mods?.length")
    (work/'preset-action.txt').write_text(preset_name, encoding='utf-8')
    page.evaluate("()=>$('open').click()")
    wait_until(lambda: page.evaluate("id=>!!modById(id)", scanner))
    assert page.evaluate("id=>modById(id)", scanner) == stored
    page.evaluate("async()=>{await activateView('map');mapRenderer.viewport.fit()}")
    wait_until(lambda: (photo.get_attribute('href') or '').startswith('data:image/png;base64,'))
    assert (index.read_bytes() if index.exists() else None) == initial_index
    assert not index.with_name('library-scan.lock').exists()
    print('PASS: Image Scanner import, invalid replacement, XY controls, Trigger, audio and modulation wiring, both themes, Sharingan and v40 recall.', flush=True)


def main(host, bundle, check_picker, check_theme, history_only=False, mirror_mode=None, fixture=None, picker_only=False, scanner_only=False, warper_only=False, osc_only=False, panel_only=False, image_only=False, transport_only=False, graphite_only=False):
    with tempfile.TemporaryDirectory(prefix="rigloom-edit-") as tmp:
        work = Path(tmp)
        if fixture:
            (work/'fixture.json').write_text(json.dumps(fixture), encoding='utf-8')
        if graphite_only and os.environ.get('RIGLOOM_GRAPHITE_PREVIEWS'):
            (work/'graphite-preview').touch()
        if graphite_only:
            (work/'check-window-size').touch()
        if history_only or picker_only or scanner_only or warper_only or osc_only or panel_only or image_only or transport_only or graphite_only:(work/'history-only').touch()
        if transport_only:(work/'transport-test').touch()
        if check_picker or history_only or picker_only or scanner_only or warper_only or osc_only or image_only or transport_only or graphite_only:
            (work / "presets").mkdir()
            pref = work / "local" / "RigLoom" / "preset-directory.txt"
            pref.parent.mkdir(parents=True)
            pref.write_text(str(work / "presets"), encoding="utf-8")
        if picker_only or (work/'graphite-preview').exists():
            seed_preset_window(work, check=picker_only)
        if check_theme or graphite_only:
            (work / "check-theme").touch()
            library = work / "local" / "Snapshot Tool" / "library-index-v1.json"
            library.parent.mkdir(parents=True, exist_ok=True)
            old_language = work / "roaming" / "Snapshot Tool" / "category-language.txt"
            old_language.parent.mkdir(parents=True, exist_ok=True)
            old_language.write_text("zh", encoding="utf-8")
            modules = [{"Path":str(work / (vendor or "Unknown") / ("QA Format "+name)),
                        "Category":"Modulation" if name == "Delay.vst3" else "调制", "Vendor":vendor}
                       for vendor,name in [("QA A","Chorus.vst3"),("QA A","Chorus.dll"),("QA B","Chorus.dll"),
                           ("QA A","Compressor.dll"),("QA A","Delay.vst3"),("QA A","Delay 2.dll"),
                           ("QA A","Legacy.vst3"),(None,"Legacy.dll")]]
            modules.append({"Path":str(work / "Custom.vst3"), "Category":"音响空间", "Vendor":"未桥 音讯", "Declaration":"厂商标签"})
            library.write_text(json.dumps(modules), encoding="utf-8")
        exe = Path(shutil.copy2(host, work))
        # Resolve the distributed resources exactly as a hosted instance would.
        shutil.copytree(bundle, work / "RigLoom.vst3")
        private_desktop = "RigLoomEdit_" + uuid.uuid4().hex
        desktop = win32service.CreateDesktop(private_desktop, 0, win32con.GENERIC_ALL, None)
        if fixture and "routingPlugins" in fixture:
            (work/'private-desktop').write_text(private_desktop,encoding='utf-8')
        job = win32job.CreateJobObject(None, private_desktop + "_job")
        try:
            info = win32job.QueryInformationJobObject(job, win32job.JobObjectExtendedLimitInformation)
            info["BasicLimitInformation"]["LimitFlags"] |= win32job.JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
            win32job.SetInformationJobObject(job, win32job.JobObjectExtendedLimitInformation, info)
            startup = win32process.STARTUPINFO()
            startup.lpDesktop = private_desktop
            profile = work / "webview"
            env = dict(os.environ, APPDATA=str(work / "roaming"), LOCALAPPDATA=str(work / "local"), WEBVIEW2_USER_DATA_FOLDER=str(profile),
                       WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS="--remote-debugging-port=0 --no-first-run")
            flags = win32con.CREATE_NO_WINDOW | win32con.CREATE_SUSPENDED
            def launch(mode):
                process, thread, _, _ = win32process.CreateProcess(str(exe), subprocess.list2cmdline(
                    [str(exe), mode, str(work)]), None, None, False, flags, env, str(work), startup)
                win32job.AssignProcessToJobObject(job, process)
                win32process.ResumeThread(thread)
                return process
            proc = launch("--third-party-routing" if fixture and "routingPlugins" in fixture else mirror_mode or "--edit-mode")
            with sync_playwright() as pw:
                def workspace():
                    failure = work / "failure.txt"
                    if failure.exists():
                        raise RuntimeError(failure.read_text(encoding="utf-8-sig"))
                    try:
                        port = (profile / "EBWebView" / "DevToolsActivePort").read_text().splitlines()[0]
                        browser = pw.chromium.connect_over_cdp("http://127.0.0.1:" + port, timeout=1800)
                        for context in browser.contexts:
                            for page in context.pages:
                                if page.url.startswith("https://studio.local/") and page.evaluate(
                                        "typeof state !== 'undefined' && !!state.patch && !state.libraryScan.busy"):
                                    return page
                    except (OSError, IndexError, Error):
                        pass
                page = wait_until(workspace)
                if graphite_only:
                    check_settings_theme(page, work, desktop, startup, job, env, graphite_only=True)
                    (work/'verified').touch()
                    assert win32event.WaitForSingleObject(proc, 10000) == 0 and win32process.GetExitCodeProcess(proc) == 0
                    for marker in ('verified','passed','workspace-ready','check-theme','portable.vspst'):
                        (work/marker).unlink(missing_ok=True)
                    profile = work / 'webview-restart'
                    env['WEBVIEW2_USER_DATA_FOLDER'] = str(profile)
                    proc = launch('--edit-mode')
                    page = wait_until(workspace)
                    assert page.evaluate("document.body.dataset.skin") == "graphite"
                    (work/'verified').touch()
                    assert win32event.WaitForSingleObject(proc, 10000) == 0 and win32process.GetExitCodeProcess(proc) == 0
                    print('PASS: Graphite survives a full host restart.', flush=True)
                    if output := os.environ.get('RIGLOOM_GRAPHITE_PREVIEWS'):
                        from PIL import Image

                        (work/'portable.vspst').unlink(missing_ok=True)
                        (work/'graphite-native-preview').touch()
                        native = launch('--edit-mode')
                        assert win32event.WaitForSingleObject(native, 15000) == 0, 'Native Graphite preview timed out'
                        if win32process.GetExitCodeProcess(native) != 0:
                            raise RuntimeError((work/'failure.txt').read_text(encoding='utf-8-sig'))
                        previews = {'Graphite-daw.png': [(194, 254, 12)],
                                    'Graphite-vector-daw.png': [(194, 254, 12)],
                                    'Graphite-presets.png': [(194, 254, 12), (216, 216, 220)]}
                        for name, expected in previews.items():
                            image = work/name
                            with Image.open(image) as rendered:
                                colours = {rgb for _, rgb in rendered.convert('RGB').getcolors(rendered.width * rendered.height)}
                            assert all(rgb in colours for rgb in expected), (name, expected)
                            shutil.copy2(image, Path(output)/name)
                        print('PASS: Native DAW and Preset Library previews contain the shared Graphite palette.', flush=True)
                    return
                if mirror_mode:
                    assert page.url.endswith('?sharingan')
                    check_sharingan(page, fixture is not None)
                    if transport_only:
                        dial=page.locator(".mirrorStage .sharingan .modDial .faceInput").first
                        before=dial.get_attribute("aria-valuenow")
                        expect_host_space(page, work, dial)
                        assert dial.get_attribute("aria-valuenow") == before
                    (work/'verified').touch()
                    wait_until(lambda: (work/'passed').exists())
                    print('PASS: Sharingan ' + ('third-party editor' if fixture else 'LFO, live waveform and project recall'))
                    return
                if history_only or picker_only or scanner_only or warper_only or osc_only or panel_only or image_only or transport_only:
                    wait_until(lambda:page.evaluate("innerWidth>500"))
                    if transport_only: check_transport_keys(page, work)
                    elif image_only: check_image_scanner_workspace(page, work)
                    elif panel_only: check_panel_components(page, work)
                    elif scanner_only: check_scanner_workspace(page, work)
                    elif osc_only: check_osc_workspace(page, work)
                    elif warper_only: check_alt_warper_workspace(page, work)
                    elif picker_only: check_preset_metadata_workspace(page, work)
                    else: check_edit_history(page, work)
                    (work/'verified').touch()
                    wait_until(lambda:(work/'passed').exists())
                    if picker_only:
                        assert win32event.WaitForSingleObject(proc, 10000) == 0 and win32process.GetExitCodeProcess(proc) == 0
                        shutil.copyfile(work / "saved-preset-layout.json", work / "local" / "RigLoom" / "preset-layout.json")
                        restarted = launch("--preset-layout-restart")
                        assert win32event.WaitForSingleObject(restarted, 10000) == 0
                        failure = work / "preset-restart-failure.txt"
                        assert win32process.GetExitCodeProcess(restarted) == 0 and (work / "preset-restart-passed").is_file(), (
                            failure.read_text(encoding="utf-8-sig") if failure.exists() else "Presets restart verification did not finish"
                        )
                        print("PASS: Presets restores selection, scroll, filters and layout across editor and host restarts, including inserted or missing presets.", flush=True)
                    return
                gpu_session=page.context.browser.new_browser_cdp_session()
                try:
                    gpu=gpu_session.send('SystemInfo.getInfo')['gpu']
                    print('WebView GPU compositing:',gpu['featureStatus'].get('gpu_compositing'),
                          '·',gpu['devices'][0]['deviceString'],flush=True)
                finally:
                    gpu_session.detach()
                if check_theme: check_settings_theme(page, work, desktop, startup, job, env)
                wait_until(lambda: page.evaluate("innerWidth > 500 && innerHeight > 250"))
                assert page.evaluate("""async () => {
                    const grouping=$('libraryGrouping'), search=$('search');
                    const oldMode=grouping.value, oldSearch=search.value;
                    try {
                        grouping.value='vendor';await grouping.onchange({target:grouping});
                        search.value='RigLoom';search.dispatchEvent(new Event('input'));
                        const rows=[...$('modules').querySelectorAll('.module')].filter(
                            button=>button.querySelector('span').textContent==='RigLoom');
                        return rows.length===1 && rows[0].closest('.libraryGroup').dataset.section==='vendor:meidios'
                            && rows[0].closest('.libraryGroup').querySelector('.groupHeading span').textContent==='Meidios';
                    } finally {
                        grouping.value=oldMode;await grouping.onchange({target:grouping});
                        search.value=oldSearch;search.dispatchEvent(new Event('input'));
                    }
                }"""), "Expected RigLoom under Meidios when grouped by vendor"
                check_workspace_toolbar(page)
                check_grid_snap(page)
                check_wire_focus(page)
                check_panel_pan(page)
                check_panel_text(page)
                check_analysis_plots(page,work)
                check_builtin_control_sizes(page)
                check_envelope_readouts(page)
                check_stereo_utility(page)
                check_modulation_scope_motion(page)
                check_trigger_module(page)
                check_mixer_split_faders(page)
                check_band_split(page,work)
                check_shapers(page)
                check_vector_controls(page,work)
                check_panel_percentages(page)
                check_grouped_controls(page)
                check_panel_labels(page)
                check_depth_drag(page)
                assert page.evaluate("""() => !document.querySelector('#preview,#midiDialog,#previewBpm')
                    && Math.abs(document.querySelector('#canvasDeck').getBoundingClientRect().bottom
                          - document.querySelector('.workspace').getBoundingClientRect().bottom) < 20""")
                page.evaluate("""() => { (async () => {
                    const module = state.modules.find(m => m.Path.endsWith('RigLoom.vst3'));
                    window.qaStage="inspect"; const types = await request('inspect',{path:module.Path});
                    window.qaStage="add"; await add(module.Path,types.find(t => !t.instrument),{x:200,y:64});
                    window.qaStage="sync"; await syncCanvasEditors(false); window.qaStage="done";
                })().catch(e => {window.qaStage=String(e);}); }""")
                try:
                    wait_until(lambda: page.evaluate("window.qaStage") == "done", 30)
                except TimeoutError as exc:
                    raise RuntimeError("Nested editor: " + str(page.evaluate("window.qaStage"))) from exc
                wait_until(lambda: page.evaluate("""async () => {
                    const status = await request('canvasEditorStatus');
                    return status?.sizes[state.chain[0].id]?.widthPx > 0;
                }"""))
                check_plugin_connections(page)
                check_mapping_rows(page)
                check_parameter_reset(page)
                check_plugin_zoom(page)
                check_plugin_drop(page,desktop)
                page.evaluate("""async () => {
                    const patch = structuredClone(state.patch);
                    patch.mods = [{id:'qa-gain', kind:'gain', name:'QA gain', gainDb:-6},...window.qaShapers];
                    patch.modRoutes = [window.qaShaperRoute];
                    const shaper=patch.mods.find(m=>m.kind==='chebyshev').id;
                    patch.links = [{from:'IN',to:state.chain[0].id},{from:state.chain[0].id,to:'qa-gain'},
                        {from:'qa-gain',to:shaper},{from:shaper,to:'OUT'}];
                    patch.regions = [{id:'qa-region', name:'QA panel',
                                      bounds:{x:16,y:16,width:480,height:304}}];
                    patch.texts=window.qaPanelTexts.map((item,i)=>({...item,bounds:{...item.bounds,x:32,y:60+i*40}}));
                    const result = await request('editPatch',{patch});
                    if (result.mods[0].gainDb !== -6) throw Error('Edit was not accepted');
                }""")
                page.evaluate("""async()=>{const saved=await request('save');
                    if(saved?.exportCheck)await request('save',{acceptedWarnings:saved.exportCheck.issues});}""")
                with zipfile.ZipFile(work / "portable.vspst") as archive:
                    root=ET.fromstring(archive.read("chain.xml"))
                    bank=json.loads(root.attrib["rigLoomSnapshots"])
                    model=json.loads(root.findtext('Patch'))
                    texts=model['texts']
                    shapers={m['kind']:m for m in model['mods'] if m['kind']!='gain'}
                    assert root.attrib['version']=='9' and {'from':shapers['chebyshev']['id'],'to':'OUT'} in model['links']
                    assert len(shapers)==9 and shapers['hardClip']['driveDb']==17.3 and not shapers['hardClip']['aa']
                    for kind in ('curve','segments','curves'):
                        assert any(abs(p['x']-.47)<.015 for p in shapers[kind]['points'])
                    assert shapers['curve']['points'][0]['x']==.222 and shapers['curve']['points'][0]['bend']==.45
                    assert any(p['x']==.125 and p['y']==.75 for p in shapers['transfer']['points'])
                    assert model['modRoutes'][0]['from']==shapers['chebyshev']['id'] and model['modRoutes'][0]['to']==shapers['curve']['id']
                    assert [(t['kind'],t['text']) for t in texts]==[('label','Drum Bus'),('comment','第一行\nMix <50% & stereo>')]
                assert bank['transitionMs']==175 and bank['rows'][0]['values'][0]['x']==.38
                if check_picker: check_edit_preset_browser(page, work, desktop)
                (work / "edited").touch()
                wait_until(lambda: (work / "application-visible").exists() or (work / "failure.txt").exists())
                if (work / "failure.txt").exists(): raise AssertionError((work / "failure.txt").read_text())
                # Check the Windows surfaces themselves, including children detached by a closing plug-in.
                visible = []
                def collect(hwnd, _):
                    if win32gui.IsWindowVisible(hwnd):
                        visible.append(win32gui.GetWindowText(hwnd))
                    return True
                callback_type = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_ssize_t)
                @callback_type
                def inspect_tree(hwnd, _):
                    collect(hwnd, None)
                    win32gui.EnumChildWindows(hwnd, collect, None)
                    return True
                ctypes.windll.user32.EnumDesktopWindows(ctypes.c_void_p(int(desktop)), inspect_tree, 0)
                assert "Snapshot node editor" not in visible and "RigLoom workspace" not in visible, visible
                (work / "application-checked").touch()
                wait_until(lambda: (work / "reopened").exists() or (work / "failure.txt").exists())
                if (work / "failure.txt").exists(): raise AssertionError((work / "failure.txt").read_text())
                page = wait_until(workspace)
                assert page.evaluate("state.patch.mods[0].gainDb === -6 && state.patch.regions[0].name === 'QA panel'")
                for kind in ('transfer','curve','segments','curves'):
                    assert page.evaluate("k=>state.patch.mods.find(m=>m.kind===k).points",kind)==shapers[kind]['points']
                if check_theme:
                    assert page.evaluate("document.body.dataset.skin") == "graphite"
                    assert page.evaluate("state.modules.some(m=>m.Vendor==='QA A' && m.Path.endsWith('Chorus.dll'))")
                (work / "verified").touch()
                try:
                    wait_until(lambda: (work / "passed").exists() or win32event.WaitForSingleObject(proc, 0) == 0)
                    assert (work / "passed").exists()
                except (TimeoutError, AssertionError) as exc:
                    raise RuntimeError(f"Host teardown: exit=0x{win32process.GetExitCodeProcess(proc):08x}, "
                                       f"files={list(p.name for p in work.iterdir())}") from exc
            assert win32event.WaitForSingleObject(proc, 10000) == 0
            assert win32process.GetExitCodeProcess(proc) == 0
            print("PASS: VST3 window sizing, application/edit reopen, rapid mode changes, embedded panels, live audio and project restore.")
        finally:
            job.Close()
            desktop.CloseDesktop()
            # Allow WebView subprocesses to release profile locks after the job closes.
            time.sleep(0.6)


if __name__ == "__main__":
    args = sys.argv[3:]
    mirror_mode = next((s for s in args if s in ("--sharingan-host", "--sharingan-plugin")), None)
    fixture = None
    if mirror_mode == "--sharingan-plugin":
        path, name, uid = args[args.index(mirror_mode) + 1:]
        fixture = dict(path=str(Path(path).resolve(strict=True)), name=name, uid=int(uid, 0))
    main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), "--check-picker" in args, "--check-theme" in args,
         "--history-only" in args, mirror_mode, fixture, "--picker-only" in args, "--scanner-only" in args, "--alt-warper-only" in args, "--osc-only" in args, "--panel-components" in args,
         "--image-scanner-only" in args, "--transport-only" in args, "--graphite-only" in args)
