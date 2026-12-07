'use strict';
const $ = id => document.getElementById(id);
const bridge = window.chrome.webview;
const pending = new Map();
let serial = 0, selected = -1, loading = false;
let state = { name: '', dirty: false, modules: [], chain: [] };
const historySession=crypto.randomUUID();
let gestureNumber=0,historyPointer=false;
const historyGroup=()=>historyPointer || document.activeElement?.matches('input:not([type=range]),textarea')
  ?historySession+'/'+gestureNumber:'';
document.addEventListener('pointerdown',()=>{++gestureNumber;historyPointer=true;},true);
for(const end of ['pointerup','pointercancel'])window.addEventListener(end,()=>{historyPointer=false;});
window.addEventListener('blur',()=>{historyPointer=false;});
document.addEventListener('focusin',()=>{if(!historyPointer)++gestureNumber;},true);
document.addEventListener('keydown',e=>{
  if(!e.target.matches?.('input:not([type=range]),textarea') || e.ctrlKey || e.key==='Enter')++gestureNumber;
},true);
function request(cmd, args = {}, files) {
  const id = ++serial;
  return new Promise((resolve, reject) => {
    const message = {request:id, cmd, ...args};
    if(files)bridge.postMessageWithAdditionalObjects(message,files);
    else bridge.postMessage(message);
    pending.set(id, {resolve, reject});
  });
}
let themeKeys = [];
function applyWorkspaceTheme(theme, palette, toolbar = {}) {
  const {style, dataset} = document.body;
  for (const key of themeKeys) if (!Object.hasOwn(theme, key)) style.removeProperty('--'+key);
  themeKeys = Object.keys(theme);
  for (const [key,value] of Object.entries(theme)) style.setProperty('--'+key,value);
  for (const [key,value] of Object.entries(toolbar)) style.setProperty('--toolbar-'+key,value+'px');
  dataset.skin = palette;
  refreshPanelColorTheme?.();
}
bridge.addEventListener('message', ({data}) => {
  if (data.theme) {
    applyWorkspaceTheme(data.theme, data.palette ?? 'dark', data.toolbar);
  } else if (data.routingOpacity) {
    const {Ports,Cables}=data.routingOpacity;
    document.body.style.setProperty('--port-opacity',Ports/100);
    document.body.style.setProperty('--cable-opacity',Cables/100);
  } else if (data.canvasWheel) {
    const {x,y,delta}=data.canvasWheel,clientX=x/devicePixelRatio,clientY=y/devicePixelRatio;
    if($('chain').contains(document.elementFromPoint(clientX,clientY)))
      mapRenderer?.viewport.zoomAt(clientX,clientY,-delta*100/120);
  } else if (data.exitEdit) {
    act(async()=>{
      document.activeElement?.blur(); releaseSurfaceTriggers(); await edits; await request('exitEdit');
    })();
  } else if (data.presetRenamed) {
    $('title').textContent=state.name=data.presetRenamed;
  } else if (data.historyShortcut) {
    act(()=>replayHistory(data.historyShortcut))();
  } else if (data.focusPluginSearch) {
    focusPluginSearch();
  } else if (data.saveShortcut) {
    saveSnapshot(data.saveShortcut);
  } else if (data.editorNotice) { notice(data.editorNotice); }
  else if (data.nativeChanged) { modified(); }
  else if (data.libraryScan) {
    state.libraryScan=data.libraryScan;showLibraryScan(data.libraryScan);
    if(data.modules){state.modules=data.modules;renderLibrary();}
  }
  else if (data.modules) {
    state.modules=data.modules;
    renderLibrary();
  }
  else {
    const op = pending.get(data.id); if (!op) return; pending.delete(data.id);
    if (data.error) op.reject(new Error(data.error)); else op.resolve(data.data);
  }
});
function showLibraryScan(scan) {
  $('scan').disabled=scan.busy;
  $('scanStatus').textContent=scan.text;
  $('scanStatus').hidden=!scan.text;
}
function notice(message='', error=false) {
  $('notice').textContent = message; $('notice').hidden = !message; $('notice').classList.toggle('error',error);
}
function act(fn) { return async event => { try { await fn(event); } catch (ex) { notice(ex.message,true); } }; }
let activeFileDrop=null;
function fileDropTarget(e){
  const target=e.target.closest?.('.patchNode,.sharingan');
  return target?.loadDroppedAsset?target:null;
}
function showFileDrop(target){
  if(activeFileDrop===target)return;
  activeFileDrop?.classList.remove('fileDropActive');
  activeFileDrop=target;
  activeFileDrop?.classList.add('fileDropActive');
}
document.addEventListener('dragover',e=>{
  if(!e.dataTransfer?.types.includes('Files'))return;
  const target=fileDropTarget(e);
  e.preventDefault();e.stopPropagation();
  e.dataTransfer.dropEffect=target?'copy':'none';
  showFileDrop(target);
},true);
document.addEventListener('dragleave',e=>{
  if(activeFileDrop&&!activeFileDrop.contains(e.relatedTarget))showFileDrop(null);
});
document.addEventListener('drop',act(async e=>{
  if(!e.dataTransfer?.types.includes('Files'))return;
  e.preventDefault();e.stopPropagation();showFileDrop(null);
  const target=fileDropTarget(e);
  if(!target)return;
  const files=e.dataTransfer.files;
  if(files.length!==1)throw Error('Drop one file at a time.');
  await target.loadDroppedAsset(files[0]);
}),true);
window.addEventListener('blur',()=>showFileDrop(null));
function el(tag, text='', cls='') {
  const node = document.createElement(tag); node.textContent = text; if (cls) node.className = cls; return node;
}
function paintIcon(node,name) { node.style.setProperty('--icon','url("icons/'+name+'.svg")'); }
document.querySelectorAll('[data-icon]').forEach(i => paintIcon(i,i.dataset.icon));
function icon(name) { const node=el('i'); paintIcon(node,name); node.setAttribute('aria-hidden','true'); return node; }
function button(label, name, action) {
  const b=el('button','','icon'); b.title=label; b.setAttribute('aria-label',label); b.append(icon(name)); b.onclick=act(action); return b;
}
function bypassButton(id,pressed,useRoutingSelection=false){
  const b=button('Bypass','power',async()=>{
    b.disabled=true;
    try{
      if(useRoutingSelection && nodeSelection.has(id) && nodeSelection.size>1){
        const selection=new Set(nodeSelection);
        releaseSurfaceTriggers();
        await queueGraphEdit(async session=>{
          const nodes=[...session.chain,...(session.patch.mods??[])].filter(node=>selection.has(node.id));
          if(!nodes.length)return;
          const value=nodes.some(node=>!node.bypass);
          const changes=nodes.map(node=>({id:node.id,value}));
          const result=await request('bypassNodes',{changes});
          if(state!==session || !result.previous.length)return;
          state.chain=result.chain;state.patch=result.patch;
          modified();notice();renderPatch();await paintInspector();
        });
      }else if(modById(id))await editInspector(p=>{
        const mod=modById(id,p);if(!mod)return false;
        mod.bypass=!mod.bypass;
      });
      else await queueGraphEdit(async session=>{
        const index=session.chain.findIndex(slot=>slot.id===id);if(index<0)return;
        const chain=await request('bypass',{index,value:!session.chain[index].bypass});
        if(state!==session)return;
        state.chain=chain;
        if(sharinganRuntime){runtimeMirrors.update();return;}
        modified();renderChain();await paintInspector();
      });
    }finally{b.disabled=false;}
  });
  b.classList.add('bypass');b.dataset.param='@enabled';b.setAttribute('aria-pressed',String(!!pressed));return b;
}
function empty(symbol, title, hint) {
  const box=el('div','','empty'); box.append(icon(symbol),el('h3',title)); if(hint)box.append(el('p',hint)); return box;
}
function modified() { state.dirty=true; $('dirty').hidden=false; }
function replayHistory(cmd){
  if(!state.patch || document.querySelector('dialog[open]'))return;
  document.activeElement?.blur();releaseSurfaceTriggers();
  return queueGraphEdit(async session=>{
    const result=await request(cmd);
    if(state!==session)return;
    state.chain=result.chain;state.patch=result.patch;state.dirty=result.dirty;
    $('dirty').hidden=!state.dirty;notice();
    updateFloatingEditors(result.floatingEditors);
    const ids=new Set(['IN','OUT',systemId('controller'),systemId('analyzer'),...state.chain.map(n=>n.id),...(state.patch.mods??[]).map(m=>m.id)]);
    selectNodes([...nodeSelection].filter(id=>ids.has(id)));
    setPanelSelection([...panelSelection].filter(id=>panelItem(state.patch,id)));
    renderPatch();await paintInspector();
  });
}
document.addEventListener('keydown',e=>{
  if(e.defaultPrevented || e.isComposing || !e.ctrlKey || e.altKey || e.metaKey || e.key.toLowerCase()!=='z'
      || document.querySelector('dialog[open]') || e.target.matches?.('input[type=search],#search,[contenteditable=true]'))return;
  e.preventDefault();act(()=>replayHistory(e.shiftKey?'redo':'undo'))();
});
async function inspect(path,name,point,insertEdge=null) {
  if (loading) return;
  const session=state;
  loading=true; notice('Loading '+name+'…');
  try {
    const types=await request('inspect',{path});
    if(state!==session)return;
    if (!types.length) throw Error('No effects or instruments found in this module.');
    if (types.length===1) await add(path,types[0],point,insertEdge); else {
      $('types').replaceChildren(); for (const type of types) {
        const b=el('button',type.name+(type.instrument?' · Instrument':'')); b.onclick=act(async()=>{ $('classes').close(); if(state===session)await add(path,type,point,insertEdge); }); $('types').append(b);
      }
      notice(); $('classes').showModal();
    }
  } finally { loading=false; }
}
function add(path,type,point,insertEdge=null) {
  return queueGraphEdit(async session=>{
    const {pos,midiPosition}=type.instrument?placeInstrument(point,{width:141,height:83}):{pos:point};
    const chain=await request('add',{path,uid:type.uid,position:pos,outputPosition:point&&outputPosition(),insertEdge,midiPosition});
    const patch=await request('patch');
    if(state!==session)return;
    state.chain=chain;state.patch=patch;view='map';selectNodes([chain.at(-1).id]);
    modified();notice();$('library').classList.remove('open');renderChain();
    $('chain').focus({preventScroll:true});
    if(!point||insertEdge)$('chain').querySelector('.patchNode.selected .nodeTitle')?.scrollIntoView({block:'nearest',inline:'nearest'});
    if(midiPosition)revealInstrumentPair(chain.at(-1).id);
    await paintInspector();
  });
}
function renderChain() { renderPatch(); }
let paramsRevision=0,refreshInspectorValues=null;
function renderParams(){return paintInspector(edits);}
async function paintInspector(pendingEdits) {
  const rev=++paramsRevision,box=$('params');
  refreshInspectorValues=null;
  refreshPanelColorTheme=null;
  box.replaceChildren();
  // A newly selected item may depend on an edit still being applied to the previous one.
  if(pendingEdits){await pendingEdits;if(rev!==paramsRevision)return;}
  const index=selected,slot=state.chain[index];
  $('inspectorTitle').textContent=view==='panel'?(panelSelection.size>1?'Panel Selection':state.patch?.regions?.some(r=>r.id===controlId)?'Region Settings':state.patch?.texts?.some(t=>t.id===controlId)?'Text Settings':state.patch?.analyzers?.some(m=>m.id===controlId)?'Analyzer Settings':'Control Settings'):'Node Parameters';
  if (view==='panel') { await editSurface(box,rev); return; }
  if (selectedWire) { showWireInspector(box); return; }
  if(nodeSelection.size===1&&systemKind([...nodeSelection][0])){showSystemInspector(box,systemKind([...nodeSelection][0]));return;}
  if(nodeSelection.size===1 && nodeSelection.has('OUT')){
    const card=el('div','','configCard'),label=el('label','','autoName'),check=el('input');
    check.type='checkbox';
    label.append(check,el('span','Dry Compensation'));
    card.append(el('h3','OUT'),label,el('p','Restores dry signal level on Delay and Reverb paths feeding OUT. Compensation follows Mix and Bypass.','meta'));
    box.append(card);
    refreshInspectorValues=()=>{check.checked=!!state.patch.dryCompensation;};
    refreshInspectorValues();
    check.onchange=act(async()=>{
      const checked=check.checked;
      try{
        await editInspector(p=>{
          if(!!p.dryCompensation===checked)return false;
          if(checked)p.dryCompensation=true;
          else delete p.dryCompensation;
        },{field:check});
      }catch(error){
        if(check.isConnected && check.checked===checked)check.checked=!!state.patch.dryCompensation;
        throw error;
      }
    });
    return;
  }
  if(selectedMod && modById(selectedMod)){await editMod(box,modById(selectedMod),rev);return;}
  if(!slot) { box.append(empty('sliders-horizontal','No Effect Selected','Select a plug-in to view its connections.')); return; }
  $('inspectorTitle').textContent='Plugin Connections';
  const head=el('div','','paramHead'); head.append(el('h3',slot.name),el('div',slot.vendor,'meta'));
  const open=button('','plugin-panel',async()=>{
    if(nodePanelExpanded(slot.id)&&!floatingEditors.has(slot.id)&&!nodeEditorSizes.get(slot.id)?.error){locateNodeEditor(slot.id);return;}
    await openFloatingEditor(slot.id);
  });
  open.id='inspectorEditor';open.dataset.node=slot.id;
  updateEditorAction(open);head.append(open);
  const bypass=bypassButton(slot.id,slot.bypass,true);
  const remove=button('Remove Node','trash-2',()=>deleteGraphNodes([slot.id]));
  head.append(bypass,remove); box.append(head);
  const updateConnections=pluginConnections(box,slot.id),updateMappings=existingModEditor(box,slot.id);
  refreshInspectorValues=()=>{updateConnections();updateMappings();};
}
document.addEventListener('keydown',e=>{
  if (e.key!=='Enter' || !e.target.matches?.('input[type="checkbox"]') || e.defaultPrevented || e.isComposing
      || e.ctrlKey || e.altKey || e.metaKey || e.shiftKey || document.querySelector('dialog[open]')) return;
  e.preventDefault();
  if (!e.repeat) e.target.click();
});
let transportSpaceHeld=false;
window.addEventListener('keydown',e=>{
  if(e.key!==' '||e.defaultPrevented)return;
  if(!e.repeat)transportSpaceHeld=false;
  const target=e.target;
  const textInput=target instanceof HTMLInputElement && ['text','search','email','password','tel','url'].includes(target.type);
  const editingText=target.isContentEditable || ((textInput || target instanceof HTMLTextAreaElement) && !target.readOnly);
  if(!transportSpaceHeld && (e.isComposing||e.ctrlKey||e.altKey||e.metaKey||e.shiftKey
      ||document.querySelector('dialog[open]')||editingText
      ||(target instanceof HTMLSelectElement && CSS.supports('selector(:open)') && target.matches(':open'))))return;
  // Capture Space before a component's key handler or the browser activates the focused control.
  e.preventDefault();e.stopImmediatePropagation();
  if(!e.repeat){
    transportSpaceHeld=true;
    act(()=>request('hostTransportSpace'))();
  }
},true);
window.addEventListener('keyup',e=>{
  if(e.key!==' '||!transportSpaceHeld)return;
  transportSpaceHeld=false;
  e.preventDefault();e.stopImmediatePropagation();
},true);
window.addEventListener('blur',()=>{transportSpaceHeld=false;});
async function apply(next,reset) {
  if(!next)return; state=next;
  if(next.openRouting)view='map';
  if(reset){closeGraphMenu();resetGraph();resetSurfaceCanvas();}
  showLibraryScan(state.libraryScan);
  $('title').textContent=state.name; $('dirty').hidden=!state.dirty; renderLibrary(); renderChain(); await renderParams();
}
function reviewExportConnections(check) {
  const dialog=$('exportReview'), back=$('reviewConnections');
  dialog.dataset.severity=check.blocked?'error':'warning';
  $('exportTitle').textContent=check.blocked?'Could Not Save Snapshot':'Check Routing Before Saving';
  $('exportExplanation').textContent=check.blocked
    ?'No audio source is connected to OUT. Select a port to locate it on the canvas.'
    :'OUT is connected. Check the unconnected ports below.';
  $('ignoreWarnings').hidden=check.blocked;back.classList.toggle('primary',check.blocked);
  let target=check.issues[0];
  const rows=check.issues.map(issue=>{
    const row=el('li'),locate=el('button');
    const side=issue.port==='midi'?'MIDI Input':issue.port==='input'?'Audio Input':'Audio Output';
    let detail=side+' is disconnected';
    if(issue.node==='IN')detail='Main input is not connected to an effect or OUT';
    else if(issue.node==='OUT')detail='No audio input connected to OUT';
    else if(check.blocked&&issue.port==='output')detail='Audio output has no route to OUT';
    locate.type='button';locate.title='Locate this port in Routing';
    locate.append(el('strong',issue.label),el('span',detail),icon('chevron-right'));
    locate.onclick=()=>{target=issue;dialog.close('review');};
    row.append(locate);return row;
  });
  $('exportIssues').replaceChildren(...rows);
  return new Promise(resolve=>{
    dialog.addEventListener('close',()=>resolve({action:dialog.returnValue,target}),{once:true});
    dialog.returnValue='';dialog.showModal();back.focus();
    $('exportIssues').scrollTop=0;
  });
}
async function locateExportPort(issue,blocked) {
  view='map';closeGraphMenu();$('library').classList.remove('open');
  selectNodes([issue.node]);renderPatch();
  const box=$('chain'),node=box.querySelector('[data-node="'+CSS.escape(issue.node)+'"]');
  const port=node?.querySelector(issue.port==='midi'?'.port.input[data-port="midi"]':'.port.'+issue.port+'[data-port="audio"]');
  if(port){
    port.dataset.review=blocked?'error':'warning';
    port.addEventListener('blur',()=>delete port.dataset.review,{once:true});
    node.scrollIntoView({block:'nearest',inline:'nearest'});
  }
  (port??box).focus({preventScroll:true});await renderParams();
}
const saveTools=$('saveTools'), saveTrigger=$('saveMenuButton'), saveMenu=$('saveMenu');
function showSaveMenu(open) {
  if (open && (saveTrigger.disabled || !state.patch)) return;
  if (saveMenu.hidden===!open) return;
  saveMenu.hidden=!open;
  saveTrigger.setAttribute('aria-expanded',String(open));
  scheduleCanvasEditors();
}
saveTools.onpointerenter=()=>showSaveMenu(true);
saveTools.onpointerleave=()=>{if (!saveMenu.contains(document.activeElement)) showSaveMenu(false);};
saveTools.onfocusout=e=>{if (!saveTools.contains(e.relatedTarget)) showSaveMenu(false);};
saveTrigger.onclick=e=>{
  if (e.detail===0) { showSaveMenu(true); $('save').focus(); }
};
saveTools.onkeydown=e=>{
  if (!['ArrowDown','ArrowUp','Home','End'].includes(e.key)) return;
  e.preventDefault();
  showSaveMenu(true);
  const items=[...saveMenu.children], index=items.indexOf(document.activeElement);
  const next=e.key==='Home'?0:e.key==='End'?items.length-1:index<0?(e.key==='ArrowUp'?items.length-1:0)
    :(index+(e.key==='ArrowUp'?-1:1)+items.length)%items.length;
  items[next].focus();
};
document.addEventListener('pointerdown',e=>{if (!saveTools.contains(e.target)) showSaveMenu(false);},true);
window.addEventListener('blur',()=>showSaveMenu(false));
window.addEventListener('keydown',e=>{
  if(sharinganRuntime)return;
  if (e.key==='Escape' && !saveMenu.hidden) {
    if (saveMenu.contains(document.activeElement)) saveTrigger.focus();
    showSaveMenu(false);
  } else if (e.ctrlKey && !e.altKey && !e.metaKey && e.key.toLowerCase()==='s' && !e.isComposing) {
    e.preventDefault(); e.stopImmediatePropagation();
    if (!e.repeat) saveSnapshot(e.shiftKey?'saveAs':'save');
  }
},true);
const saveSnapshot=act(async cmd=>{
  if (!state.patch || saveTrigger.disabled || document.querySelector('dialog[open]')) return;
  const session=state;
  if (saveMenu.contains(document.activeElement)) saveTrigger.focus({preventScroll:true});
  showSaveMenu(false);
  saveTrigger.disabled=true;
  try{
    releaseSurfaceTriggers();notice();await edits;
    if (state!==session) return;
    let revision=liveControlRevision, next=await request(cmd);
    while(next?.exportCheck){
      if (state!==session) return;
      const check=next.exportCheck;
      const {action,target}=await reviewExportConnections(check);
      if(action==='review')await locateExportPort(target,check.blocked);
      if(action!=='export'||check.blocked)return;
      revision=liveControlRevision;
      next=await request(cmd,{acceptedWarnings:check.issues});
    }
    if(next && state===session){
      $('title').textContent=state.name=next.name;
      // Live controls update on input, before the host acknowledges them.
      if (liveControlRevision===revision) { state.dirty=!!next.dirty; $('dirty').hidden=!state.dirty; }
      notice(`Saved “${next.name}”.`);
    }
  }finally{
    saveTrigger.disabled=false;
    if(document.activeElement===document.body)saveTrigger.focus({preventScroll:true});
  }
});
for (const cmd of ['save','saveAs']) $(cmd).onclick=()=>saveSnapshot(cmd);
const presetsButton=$('open');
presetsButton.onclick=act(async()=>{
  if(presetsButton.disabled)return;
  presetsButton.disabled=true;
  try {
    releaseSurfaceTriggers();
    await edits;
    const next=await request('open'); if(!next)return;
    await apply(next,true); notice();
  } finally {presetsButton.disabled=false;}
});
initLibrary();
$('settings').onclick=act(()=>request('settings'));
$('scan').onclick=act(()=>request('scan'));
$('cancel').onclick=()=>$('classes').close();
$('libraryToggle').onclick=()=>$('library').classList.toggle('open');
function focusPluginSearch(){
  if(sharinganRuntime||view!=='map'||!state.patch||document.querySelector('dialog[open],.graphMenu[role=dialog]'))return;
  if($('libraryToggle').getClientRects().length)$('library').classList.add('open');
  const search=$('search');
  search.focus({preventScroll:true});search.select();
}
window.addEventListener('keydown',e=>{
  if(!e.ctrlKey||e.shiftKey||e.altKey||e.metaKey||e.key.toLowerCase()!=='f')return;
  e.preventDefault();e.stopImmediatePropagation();
  if(!e.repeat&&!e.isComposing)focusPluginSearch();
},true);
document.addEventListener('pointerdown',e=>{if(!e.target.closest('#library,#libraryToggle,#libraryDialog'))$('library').classList.remove('open');});
document.addEventListener('keydown',e=>{if(e.key==='Escape'&&!document.querySelector('dialog[open]'))$('library').classList.remove('open');});
if(sharinganRuntime)initNodeEditors();else initPatch();
(async()=>{
  try {
    builtinControlCatalog=await request('parameters',{builtinCatalog:true});
    if(sharinganRuntime){await startSharinganRuntime();return;}
    await apply(await request('ready'),true);
    if(state.routingReview?.issue?.node)await locateExportPort(state.routingReview.issue,state.routingReview.blocked);
    await waitForCanvasPaint();
    await request('editorPresented');
  } catch (error) { await request('editorError',{message:error.message}); }
})();
