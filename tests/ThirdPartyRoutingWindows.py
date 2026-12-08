"""Exercise cached third-party editors in Routing on a private Windows desktop.

Run with the host executable, VST3 bundle, and a JSON routingPlugins fixture.
Each fixture entry has path, name, uid, format, id, and position. No discovery runs.
"""
import ctypes
import json
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import win32con
import win32gui
import win32service

import EditModeWindows as harness


def verify(page, work):
    # Window enumeration follows the calling thread's desktop. The browser and
    # this inspection worker can stay on their own desktops throughout the test.
    desktop = win32service.OpenDesktop((work/'private-desktop').read_text(),0,False,win32con.GENERIC_ALL)
    try:
        with ThreadPoolExecutor(max_workers=1,initializer=desktop.SetThreadDesktop) as worker:
            check_routing(page,work,lambda fn,*args:worker.submit(fn,*args).result())
    finally:
        desktop.CloseDesktop()


def check_routing(page, work, native):
    harness.wait_until(lambda: (work/'workspace-hwnd').exists())
    root = int((work/'workspace-hwnd').read_text(encoding='utf-8-sig'))
    plugins = json.loads((work/'fixture.json').read_text(encoding='utf-8'))['routingPlugins']
    embedded = {p['id'] for p in plugins if p['format']=='VST3'}
    fixed = {p['id'] for p in plugins if p['format']=='VST'}
    errors = []
    page.on('pageerror', lambda error: errors.append(str(error)))
    index = work/'local'/'Snapshot Tool'/'library-index-v1.json'
    original = index.read_bytes()

    def collect_editors():
        found = []
        def collect(hwnd, _):
            if win32gui.IsWindowVisible(hwnd) and win32gui.GetClassName(hwnd)=='Static':
                label=ctypes.create_unicode_buffer(64)
                result=ctypes.c_size_t()
                ctypes.windll.user32.SendMessageTimeoutW(ctypes.c_void_p(hwnd),win32con.WM_GETTEXT,len(label),
                    ctypes.byref(label),2,200,ctypes.byref(result))
                if label.value=='Snapshot node editor':found.append(hwnd)
            return True
        win32gui.EnumChildWindows(root, collect, None)
        return found

    def editors():
        return native(collect_editors)

    def report():
        return page.evaluate("""()=>state.chain.map(({id})=>{
            const face=document.querySelector('[data-node="'+id+'"] .nativeEditorBounds');
            const r=face.getBoundingClientRect(),size=nodeEditorSizes.get(id);
            return {id,mode:size?.routingMode,frame:!!face.editorFrame,base:[size?.baseWidth,size?.baseHeight],
                open:!face.firstElementChild.hidden,rect:[r.left,r.top,r.right,r.bottom].map(v=>Math.round(v*devicePixelRatio))};
        })""")

    def fit(x=0, y=0, zoom=1):
        page.evaluate("""([x,y,zoom])=>moveCanvasWithEditors(()=>{
            camera.scale=zoom;mapRenderer.viewport.fit({x,y},true);scheduleCanvasEditors();
        })""", [x,y,zoom])

    def aligned():
        rows = report()
        windows = editors()
        if len(windows)!=len(embedded) or {r['id'] for r in rows if r['mode']=='live'}!=embedded:
            return False
        matched = {}
        for hwnd in windows:
            left,top,right,bottom = native(win32gui.GetWindowRect,hwnd)
            x,y = native(lambda:win32gui.ClientToScreen(win32gui.GetParent(hwnd),(0,0)))
            for row in rows:
                if row['id'] in embedded and all(abs(a-b)<=2 for a,b in zip(row['rect'], (left-x,top-y,right-x,bottom-y))):
                    matched[row['id']] = hwnd
        return matched if matched.keys()==embedded else False

    def assert_previews():
        rows = report()
        assert all(row['frame'] for row in rows), rows
        assert all(row['mode']=='fixed' and row['open'] for row in rows if row['id'] in fixed), rows
        assert page.locator('.nativeEditorBounds').evaluate_all("nodes=>nodes.every(n=>getComputedStyle(n).backgroundSize==='contain')")

    def wait_for_alignment():
        try:
            return harness.wait_until(aligned, timeout=8)
        except TimeoutError as exc:
            debug = page.evaluate("""async()=>({camera,editorViewportRevision,canvasMotion:!!canvasMotion,
                status:await request('canvasEditorStatus'),layout:canvasEditorLayout().map(x=>[x.id,x.bounds,x.clip])})""")
            windows=[]
            native(win32gui.EnumChildWindows,root,lambda h,_: windows.append((win32gui.GetClassName(h),win32gui.IsWindowVisible(h))) or True,None)
            raise AssertionError((report(), [native(win32gui.GetWindowRect,h) for h in editors()], debug, windows, errors)) from exc

    def vendor_child(hwnd):
        children = []
        def collect(child, _):
            if win32gui.IsWindowVisible(child) and win32gui.GetClassName(child).startswith('Kilohearts Window'):
                children.append(child)
            return True
        win32gui.EnumChildWindows(hwnd, collect, None)
        assert len(children)==1, children
        return children[0]

    def activate_at(hwnd, fraction_x, fraction_y):
        child = vendor_child(hwnd)
        left,top,right,bottom = win32gui.GetWindowRect(hwnd)
        point=(left+round((right-left)*fraction_x),top+round((bottom-top)*fraction_y))
        hit=hwnd
        while hit!=child:
            below=win32gui.ChildWindowFromPointEx(hit,win32gui.ScreenToClient(hit,point),7)
            assert below and below!=hit, (point,win32gui.GetClassName(hit))
            hit=below
        x,y = win32gui.ScreenToClient(child,point)
        _,_,width,height = win32gui.GetClientRect(child)
        assert x==round(width*fraction_x) and y==round(height*fraction_y), (x,y,width,height)
        packed = (y<<16)|x
        win32gui.PostMessage(child,win32con.WM_LBUTTONDOWN,win32con.MK_LBUTTON,packed)
        win32gui.PostMessage(child,win32con.WM_LBUTTONUP,0,packed)

    for theme in ('dark','graphite'):
        harness.preview_palette(page,theme)
        fit()
        wait_for_alignment()
        harness.wait_until(lambda: all(row['frame'] for row in report()))
        assert_previews()
        page.evaluate("""async()=>{
            for(const scale of [.75,1.18,.65,1,.72,.82]){
                await moveCanvasWithEditors(()=>{camera.scale=scale;mapRenderer.viewport.fit({x:0,y:0},true);});
                await new Promise(requestAnimationFrame);
            }
        }""")
        assert not editors(), 'Native editor remained exposed during the zoom gesture'
        wait_for_alignment()
        fit(6000,5000,.82)
        harness.wait_until(lambda:not editors())
        fit(0,0,.82)
        wait_for_alignment()
        assert_previews()

        initial = page.evaluate('editorViewportRevision')
        for width,height in [(1260,740),(1370,790),(1310,765),(1450,860)]:
            native(win32gui.SetWindowPos,root,0,0,0,width,height,win32con.SWP_NOMOVE|win32con.SWP_NOZORDER|win32con.SWP_NOACTIVATE)
            page.wait_for_function('revision=>editorViewportRevision>revision',arg=initial)
            initial = page.evaluate('editorViewportRevision')
            assert not editors(), 'Viewport resized while an old native editor was exposed'
        windows = wait_for_alignment()
        chorus = next(p['id'] for p in plugins if p['format']=='VST3' and p['name']=='kHs Chorus')
        taps = """async id=>(await request('parameters',{node:id})).find(p=>p.name==='Taps')?.value"""
        before = page.evaluate(taps,chorus)
        assert before is not None
        native(activate_at,windows[chorus],.17,.73 if before==0 else .65)
        page.wait_for_function("async ([id,before])=>(await request('parameters',{node:id})).find(p=>p.name==='Taps').value!==before",arg=[chorus,before])

    for plugin in plugins:
        if plugin['id'] not in fixed:
            continue
        id = plugin['id']
        ratio = page.evaluate('devicePixelRatio')
        expected = [round(v*ratio) for v in next(r['base'] for r in report() if r['id']==id)]
        page.locator(f'[data-node="{id}"] .openNativeEditor').evaluate('element=>element.click()')
        page.wait_for_function('id=>floatingEditors.has(id)',arg=id)
        def floating():
            hwnd = win32gui.GetWindow(root,win32con.GW_ENABLEDPOPUP)
            return hwnd if hwnd!=root and win32gui.GetWindowText(hwnd)==plugin['name'] else None
        hwnd = harness.wait_until(lambda:native(floating))
        def original_size():
            rect = win32gui.GetClientRect(vendor_child(hwnd))
            return all(abs(a-b)<=2 for a,b in zip(rect[2:],expected))
        harness.wait_until(lambda:native(original_size))
        native(win32gui.PostMessage,hwnd,win32con.WM_CLOSE,0,0)
        page.wait_for_function('id=>!floatingEditors.has(id)',arg=id)
        page.wait_for_function("id=>nodeEditorSizes.get(id)?.routingMode==='fixed'",arg=id)
    assert index.read_bytes()==original and not index.with_name('library-scan.lock').exists()
    assert not errors, errors
    print('PASS: five Kilohearts editors, both themes, zoom, viewport resize, re-entry, native click and floating fallback.',flush=True)


if __name__=='__main__':
    host,bundle,fixture = map(Path,sys.argv[1:4])
    harness.check_edit_history=verify
    harness.main(host.resolve(),bundle.resolve(),False,True,history_only=True,fixture=json.loads(fixture.read_text(encoding='utf-8-sig')))
