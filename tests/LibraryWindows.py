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
    verify_search_shortcut(page)
    verify_shelf(page, work, output)


def verify_search_shortcut(page):
    from EditModeWindows import preview_palette
    viewport = page.context.new_cdp_session(page)
    search = page.locator("#search")
    routing = page.locator("#chain")
    viewport.send("Emulation.setDeviceMetricsOverride", dict(width=1360, height=830, deviceScaleFactor=1, mobile=False))
    for palette in ("graphite", "dark"):
        preview_palette(page, palette)
        routing.press("Control+f")
        assert search.evaluate("field=>document.activeElement===field")
    search.fill("QA Format")
    routing.press("Control+f")
    assert search.evaluate("field=>field.selectionStart===0&&field.selectionEnd===field.value.length")
    search.fill("")

    viewport.send("Emulation.setDeviceMetricsOverride", dict(width=1000, height=830, deviceScaleFactor=1, mobile=False))
    assert search.is_hidden()
    routing.press("Control+f")
    assert search.is_visible() and search.evaluate("field=>document.activeElement===field")
    page.keyboard.press("Escape")
    assert search.is_hidden()

    page.locator("#panelTab").press("Enter")
    panel = page.locator("#surfaceCanvas")
    panel.press("Control+f")
    assert search.is_hidden() and panel.evaluate("node=>document.activeElement===node")
    page.locator("#dualView").press("Enter")
    assert routing.is_visible()
    panel.press("Control+f")
    assert search.is_hidden() and panel.evaluate("node=>document.activeElement===node")
    routing.press("Control+f")
    assert search.is_visible() and search.evaluate("field=>document.activeElement===field")
    page.keyboard.press("Escape")
    page.locator("#dualView").press("Enter")

    page.evaluate("()=>$('classes').showModal()")
    modal_focus = page.evaluate("document.activeElement.id")
    page.keyboard.press("Control+f")
    assert page.evaluate("document.activeElement.id") == modal_focus and search.is_hidden()
    page.keyboard.press("Escape")
    viewport.send("Emulation.clearDeviceMetricsOverride")
    viewport.detach()
    print("PASS: Ctrl+F focuses Routing search, opens the narrow shelf and stays inactive in Panel and modal dialogs.", flush=True)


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
