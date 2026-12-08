"""Check shelf activation and plugin grouping in the private editor."""
import json
import sys
from pathlib import Path

sys.dont_write_bytecode = True



def click(button, **modifiers):
    button.dispatch_event("click", {"detail": 1, **modifiers})


def double_click(button):
    click(button)
    button.dispatch_event("click", {"detail": 2})
    button.dispatch_event("dblclick", {"detail": 2})


def drop(tile, target):
    assert tile.evaluate("""(source, selector) => {
        const target = document.querySelector(selector);
        const bounds = target.getBoundingClientRect();
        const dataTransfer = new DataTransfer();
        const event = {dataTransfer, bubbles: true, cancelable: true,
            clientX: bounds.left + Math.min(96, bounds.width / 2),
            clientY: bounds.top + Math.min(96, bounds.height / 2)};
        source.dispatchEvent(new DragEvent('dragstart', event));
        const accepted = !target.dispatchEvent(new DragEvent('dragover', event));
        const handled = !target.dispatchEvent(new DragEvent('drop', event));
        source.dispatchEvent(new DragEvent('dragend', event));
        return accepted && handled;
    }""", target), f"Drop was not accepted by {target}"


def verify(page, work):
    from EditModeWindows import wait_until
    wait_until(lambda: (work / "workspace-ready").exists())
    index=work/'local'/'Snapshot Tool'/'library-index-v1.json'
    original=index.read_bytes()
    verify_search_shortcut(page)
    verify_library_resize(page, output)
    verify_shelf(page, work, output)
    assert index.read_bytes()==original and not index.with_name('library-scan.lock').exists()


def verify_search_shortcut(page):
    from EditModeWindows import preview_palette, wait_until
    viewport = page.context.new_cdp_session(page)
    dialog = page.locator('#componentFinder')
    search = page.locator('#componentFinderSearch')
    tiles = dialog.locator('.componentFinderTile')
    routing = page.locator("#chain")
    base = page.evaluate('structuredClone(state.patch)')
    page.evaluate("""()=>{
        window.finderTransitions=[];
        componentFinder.addEventListener('transitionend',e=>{
            if(e.target===componentFinder&&e.propertyName==='opacity')finderTransitions.push(componentFinder.open);
        });
    }""")
    viewport.send("Emulation.setDeviceMetricsOverride", dict(width=1360, height=830, deviceScaleFactor=1, mobile=False))
    for palette in ("graphite", "dark"):
        preview_palette(page, palette)
        routing.press("Control+f")
        dialog.wait_for(state='visible')
        wait_until(lambda:search.evaluate('field=>document.activeElement===field'))
        assert dialog.get_by_role('button',name='All',exact=True).get_attribute('aria-pressed')=='true'
        assert tiles.count() == page.evaluate("matchingBuiltinModules('').length")
        page.wait_for_function('()=>finderTransitions.at(-1)===true')
        if output:
            dialog.screenshot(path=output/f'component-finder-{palette}.png',animations='disabled')
        page.keyboard.press('Escape')
        dialog.wait_for(state='hidden')
        page.wait_for_function('()=>finderTransitions.at(-1)===false')
    routing.press('Control+f')
    dialog.get_by_role('button',name='Oscillators',exact=True).evaluate('button=>button.click()')
    assert tiles.evaluate_all("items=>items.length>1&&items.every(t=>modKinds[t.dataset.kind].group==='Oscillators')")
    search.fill('VCA')
    assert tiles.count()==0 and dialog.get_by_role('status').inner_text()=='No matching built-in modules'
    dialog.get_by_role('button',name='All',exact=True).evaluate('button=>button.click()')
    gain = dialog.locator('.componentFinderTile[data-kind=gain]')
    assert gain.count()==1
    routing.press("Control+f")
    assert search.evaluate("field=>field.selectionStart===0&&field.selectionEnd===field.value.length")
    assert gain.evaluate("""async tile=>{
        tile.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true,button:0,pointerType:'mouse'}));
        const grabbed=componentFinder.hasAttribute('data-grab');
        getComputedStyle(componentFinder).opacity;
        await Promise.all(componentFinder.getAnimations().map(animation=>animation.finished.catch(()=>{})));
        const invisible=getComputedStyle(componentFinder).opacity==='0';
        tile.dispatchEvent(new PointerEvent('pointerup',{bubbles:true,button:0,pointerType:'mouse'}));
        return grabbed&&invisible&&!componentFinder.hasAttribute('data-grab')&&componentFinder.open;
    }""")
    click(gain)
    assert page.evaluate('state.patch.mods?.length ?? 0')==0
    double_click(gain)
    page.wait_for_function("()=>state.patch.mods?.length===1&&state.patch.mods[0].kind==='gain'")
    dialog.wait_for(state='hidden')

    viewport.send("Emulation.setDeviceMetricsOverride", dict(width=1000, height=830, deviceScaleFactor=1, mobile=False))
    routing.press("Control+f")
    search.wait_for(state='visible')
    assert page.locator('#search').is_hidden()
    search.fill('Scanner-8')
    scanner=dialog.locator('.componentFinderTile[data-kind=scanner8]')
    assert scanner.evaluate("""tile=>{
        const dataTransfer=new DataTransfer();
        tile.dispatchEvent(new DragEvent('dragstart',{dataTransfer,bubbles:true}));
        const rect=componentFinder.getBoundingClientRect();
        const under=document.elementFromPoint(rect.left+rect.width/2,rect.top+rect.height/2);
        const dragging=componentFinder.hasAttribute('data-dragging')&&$('chain').contains(under);
        tile.dispatchEvent(new DragEvent('dragend',{dataTransfer,bubbles:true}));
        return dragging&&dataTransfer.getData(modDragType)==='scanner8'&&!componentFinder.open;
    }""")
    assert page.evaluate('state.patch.mods.length')==1
    routing.press('Control+f')
    scanner.wait_for(state='visible')
    drop(scanner,'#chain .graphFrame')
    page.wait_for_function("()=>state.patch.mods.some(node=>node.kind==='scanner8')&& !componentFinder.open")
    dialog.wait_for(state='hidden')
    routing.press('Control+f')
    search.wait_for(state='visible')
    search.fill('Phase Dispersion')
    search.press('Enter')
    page.wait_for_function("()=>state.patch.mods.some(node=>node.kind==='phaseDispersion')")
    dialog.wait_for(state='hidden')
    page.evaluate('patch=>commit(p=>{Object.assign(p,patch);p.mods=patch.mods??[];})',base)
    assert page.evaluate('(state.patch.mods?.length??0)===0')

    page.locator("#panelTab").press("Enter")
    panel = page.locator("#surfaceCanvas")
    panel.press("Control+f")
    assert search.is_hidden() and panel.evaluate("node=>document.activeElement===node")
    page.locator("#dualView").press("Enter")
    assert routing.is_visible()
    panel.press("Control+f")
    assert search.is_hidden() and panel.evaluate("node=>document.activeElement===node")
    routing.press("Control+f")
    search.wait_for(state='visible')
    assert search.evaluate("field=>document.activeElement===field")
    page.keyboard.press("Escape")
    dialog.wait_for(state='hidden')
    page.locator("#dualView").press("Enter")

    page.evaluate("()=>$('classes').showModal()")
    modal_focus = page.evaluate("document.activeElement.id")
    page.keyboard.press("Control+f")
    assert page.evaluate("document.activeElement.id") == modal_focus and search.is_hidden()
    page.keyboard.press("Escape")
    page.emulate_media(reduced_motion='reduce')
    viewport.send('Emulation.setDeviceMetricsOverride',dict(width=540,height=420,deviceScaleFactor=1,mobile=False))
    routing.press('Control+f')
    dialog.wait_for(state='visible')
    search.fill('')
    assert dialog.evaluate("""d=>{
        const box=d.getBoundingClientRect();
        return box.left>=0&&box.top>=0&&box.right<=innerWidth&&box.bottom<=innerHeight&&
            getComputedStyle(d).transitionDuration==='0s'&&getComputedStyle(d).transform==='none';
    }""")
    if output:
        dialog.screenshot(path=output/'component-finder-narrow.png',animations='disabled')
    page.keyboard.press('Escape')
    page.emulate_media(reduced_motion='no-preference')
    viewport.send("Emulation.clearDeviceMetricsOverride")
    viewport.detach()
    print('PASS: Ctrl+F finder, categories, aliases, double-click, drag and cancel, Panel and modal exclusion, and reduced motion.',flush=True)


def verify_library_resize(page, output=None):
    from EditModeWindows import preview_palette
    viewport=page.context.new_cdp_session(page)
    sidebar=page.locator('#library')
    resize=sidebar.get_by_role('separator',name='Library width')
    search=sidebar.locator('#search')

    def size(width,height=830):
        viewport.send('Emulation.setDeviceMetricsOverride',dict(width=width,height=height,deviceScaleFactor=1,mobile=False))
        page.evaluate('waitForCanvasPaint()')

    def columns(expected):
        # Layout changes before ResizeObserver publishes the accessible width.
        page.wait_for_function("""expected=>{
            const shelf=$('library'),handle=$('libraryResize');
            const cards=[...shelf.querySelectorAll('.modShelfGrid:has([data-kind=osc]) .modTile')];
            const top=cards[0]?.offsetTop;
            return cards.filter(card=>card.offsetTop===top).length===expected &&
                Number(handle.ariaValueNow)===Math.round(shelf.getBoundingClientRect().width);
        }""", arg=expected)

    def drag_to(width):
        resize.evaluate("""(bar,width)=>{
            const capture=bar.setPointerCapture, rect=bar.getBoundingClientRect();
            const start=rect.left+rect.width/2, y=rect.top+30;
            const last=start+width-$('library').getBoundingClientRect().width;
            const details={pointerId:41,isPrimary:true,pointerType:'mouse',button:0,bubbles:true,clientY:y};
            bar.setPointerCapture=()=>{};
            try{
                for(const [type,clientX] of [['pointerdown',start],['pointermove',last],['pointerup',last]])
                    bar.dispatchEvent(new PointerEvent(type,{...details,clientX}));
            }finally{bar.setPointerCapture=capture;}
        }""",width)
        page.wait_for_function("w=>Math.abs($('library').getBoundingClientRect().width-w)<1",arg=width)

    try:
        size(1360)
        search.fill('Oscillators')
        columns(2)
        for theme in ('graphite','dark'):
            preview_palette(page,theme)
            resize.press('Home')
            columns(1)
            drag_to(344)
            columns(3)
            resize.press('End')
            columns(4)
            assert page.evaluate("localStorage.getItem('studio.libraryWidth')")=='480'
            assert page.evaluate("Math.abs(document.querySelector('.viewTabs').getBoundingClientRect().left-$('chain').getBoundingClientRect().left)<1")
            if output:
                sidebar.screenshot(path=output/f'resized-library-{theme}.png',animations='disabled')
            resize.dispatch_event('dblclick',{'button':0})
            columns(2)
            assert page.evaluate("localStorage.getItem('studio.libraryWidth')") is None
        drag_to(344)
        size(1000)
        toggle=page.locator('#libraryToggle')
        assert sidebar.is_hidden()
        toggle.press('Enter')
        columns(3)
        drag_to(156)
        columns(1)
        toggle.press('Enter')
        assert sidebar.is_hidden()
        toggle.press('Enter')
        columns(1)
        size(1360)
        columns(1)
        resize.dispatch_event('dblclick',{'button':0})
        columns(2)
    finally:
        search.fill('')
        viewport.send('Emulation.clearDeviceMetricsOverride')
        viewport.detach()
    print('PASS: library drag, keyboard, reset, saved width, drawer and one to four columns in both themes.',flush=True)


def verify_shelf(page, work=None, output=None):
    page.set_default_timeout(8000)
    viewport = page.context.new_cdp_session(page)
    viewport.send("Emulation.setDeviceMetricsOverride", dict(width=1360, height=830, deviceScaleFactor=1, mobile=False))
    # Record the plugin loading boundary so classification and activation never inspect a VST.
    page.evaluate("""() => {
        window.libraryLoads = [];
        inspect = (path, name, point) => { libraryLoads.push({path, point}); };
    }""")
    page.locator("#search").fill("QA Format")
    assert page.locator("#multiMode").count() == 0
    keys = page.locator(".groupItems:not([hidden]) .moduleRow").evaluate_all(
        "rows => rows.slice(0, 4).map(row => row.dataset.plugin)"
    )
    assert len(keys) == 4
    a, b, c, d = keys

    def button(key):
        return page.locator(f".moduleRow[data-plugin={json.dumps(key, ensure_ascii=False)}] .module")

    def selection():
        return set(page.locator(".moduleRow.picked").evaluate_all("rows => rows.map(row => row.dataset.plugin)"))

    def loads():
        return page.evaluate("libraryLoads")

    bulk = page.locator("#bulkTools")
    shelf_top = page.locator("#modules").bounding_box()["y"]
    click(button(a))
    assert selection() == {a} and bulk.is_hidden() and loads() == []
    click(button(c), ctrlKey=True)
    assert selection() == {a, c} and bulk.is_visible() and loads() == []
    assert button(c).get_attribute("aria-pressed") == "true"
    assert page.locator("#modules").bounding_box()["y"] == shelf_top
    click(button(c), ctrlKey=True)
    assert selection() == {a} and bulk.is_hidden()
    click(button(a))
    click(button(c), shiftKey=True)
    assert selection() == {a, b, c} and bulk.is_visible() and loads() == []
    click(button(d), ctrlKey=True, shiftKey=True)
    assert selection() == set(keys)
    click(button(d), ctrlKey=True)
    assert selection() == {a, b, c}

    if output:
        from EditModeWindows import wait_until
        preference = work / "local" / "RigLoom" / "appearance.txt"
        for palette in ("graphite", "dark"):
            preference.write_text(palette, encoding="utf-8")
            wait_until(lambda: page.evaluate("document.body.dataset.skin") == palette)
            clip = page.locator("#pluginShelf").bounding_box()
            clip["height"] = min(clip["height"], 390)
            page.screenshot(path=str(output / f"library-selection-{palette}.png"), clip=clip, animations="disabled")

    page.get_by_role("button", name="Assign to Group").press("Enter")
    dialog = page.get_by_role("dialog", name="Organize 3 plugins", exact=True)
    assert dialog.is_visible()
    dialog.locator("#groupChoice").select_option("new")
    dialog.locator("#groupName").fill("QA Class")
    dialog.get_by_role("button", name="Save", exact=True).press("Enter")
    dialog.wait_for(state="hidden")
    group = page.locator(".libraryGroup").filter(has=page.get_by_role("button", name="Edit Group QA Class"))
    group_id = group.get_attribute("data-section")
    assert page.evaluate("(id) => Object.values(readLibraryPrefs().assigned).filter(value => value === id).length", group_id) == 3
    assert not selection() and bulk.is_hidden()

    click(button(c))
    click(button(d), ctrlKey=True)
    drop(button(d), f".libraryGroup[data-section={json.dumps(group_id)}]")
    page.wait_for_function("(key) => !!readLibraryPrefs().assigned[key]", arg=d)
    assert page.evaluate("(key) => readLibraryPrefs().assigned[key]", d) == group_id
    assert loads() == []

    click(button(a))
    click(button(b), ctrlKey=True)
    drop(button(b), "#chain .graphFrame")
    page.wait_for_function("() => libraryLoads.length === 1")
    assert loads()[0]["path"].lower() == b and "x" in loads()[0]["point"]
    double_click(button(d))
    assert len(loads()) == 2 and loads()[-1]["path"].lower() == d
    button(d).press("Enter")
    assert len(loads()) == 3 and loads()[-1]["path"].lower() == d
    button(d).dispatch_event("dblclick", {"detail": 2, "ctrlKey": True})
    assert len(loads()) == 3

    page.locator("#search").fill("VCA")
    module = page.locator('.modTile[data-kind="gain"]')
    click(module)
    assert page.evaluate("state.patch.mods?.length ?? 0") == 0
    double_click(module)
    page.wait_for_function("() => state.patch.mods?.length === 1")
    drop(module, "#chain .graphFrame")
    page.wait_for_function("() => state.patch.mods?.length === 2")
    assert page.evaluate("state.patch.mods.every(node => node.kind === 'gain')")

    page.locator("#panelTab").press("Enter")
    tile = page.locator('.presetTile[data-preset="region"]')
    tile.wait_for(state="visible")
    click(tile)
    assert page.evaluate("state.patch.regions?.length ?? 0") == 0
    double_click(tile)
    page.wait_for_function("() => state.patch.regions?.length === 1")
    drop(tile, "#surfaceCanvas")
    page.wait_for_function("() => state.patch.regions?.length === 2")
    viewport.send("Emulation.clearDeviceMetricsOverride")
    viewport.detach()
    print("PASS: shelf clicks, double-click and Enter activation, modifier selection, batch groups, and Routing/Panel drops.", flush=True)


if __name__ == "__main__":
    import EditModeWindows as harness
    output = Path(sys.argv[3]) if len(sys.argv) > 3 else None
    harness.check_alt_warper_workspace = verify
    harness.main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), False, True, warper_only=True)
