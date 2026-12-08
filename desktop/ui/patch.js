'use strict';
let view='map', dualView=false, selectedWire=null, sourcePort=null, controlId=null;
let mapRenderer=null;
let edits=Promise.resolve();
let queuedFieldEdit=null;
let liveDuringEdit=null,liveControlRevision=0;
const pendingVectorWrites=new Map();
const gridStep=8,snapGrid={map:true,panel:true};
const bounded=(value,low,high)=>Math.max(low,Math.min(high,value));
const roundToStep=(value,step)=>Math.round(value/step)*step;
const names={slider:'Fader',knob:'Knob',button:'Button',vector:'Vector'};
function nodeName(id,separator=' · ') {
  if(id==='IN'||id==='OUT')return id;
  const kind=systemKind(id);if(kind)return systemNames[kind];
  const mod=modById(id);if(mod)return mod.name;
  const index=state.chain.findIndex(s=>s.id===id);
  return index<0?'Unknown Node':String(index+1).padStart(2,'0')+separator+state.chain[index].name;
}
function action(text,fn) {const b=el('button',text);b.onclick=act(fn);return b;}
function inputField(parent,label,type,value) {
  const l=el('label',label,'field'),input=el('input');input.type=type;input.value=value;
  if(type==='number')input.step='any';l.append(input);parent.append(l);return input;
}
function selectField(parent,label) {
  const l=el('label',label,'field'),select=el('select');select.setAttribute('aria-label',label);l.append(select);parent.append(l);return select;
}
function selectPrompt(label){
  const option=new Option(label,'');option.disabled=true;return option;
}
function queueGraphEdit(run,field) {
  const session=state;
  if(field && queuedFieldEdit?.field===field && queuedFieldEdit.session===session){
    queuedFieldEdit.run=run;return queuedFieldEdit.promise;
  }
  const job={run,field,session};
  const operation=edits.then(async()=>{
    if(queuedFieldEdit===job)queuedFieldEdit=null;
    if(state!==session)return;
    await job.run(session);
  });
  job.promise=operation;queuedFieldEdit=field?job:null;
  edits=operation.catch(()=>{});return operation;
}
function samePatchValue(before,after) {
  if(before===after)return true;
  if(!before||!after||typeof before!=='object'||typeof after!=='object'||Array.isArray(before)!==Array.isArray(after))return false;
  if(Array.isArray(before))return before.length===after.length&&before.every((value,i)=>samePatchValue(value,after[i]));
  const keys=Object.keys(before);
  return keys.length===Object.keys(after).length&&keys.every(key=>Object.hasOwn(after,key)&&samePatchValue(before[key],after[key]));
}
function changedParameterNode(before,after,id) {
  // Native validation can normalize other fields in the same edit.
  const keys=Object.keys(before);
  if(keys.length!==Object.keys(after).length||keys.some(key=>key!=='mods'&&(!Object.hasOwn(after,key)||!samePatchValue(before[key],after[key]))))return null;
  const mods=before.mods??[],updated=after.mods??[];
  if(mods.length!==updated.length)return null;
  let target=null;
  for(let i=0;i<mods.length;++i){
    const previous=mods[i],next=updated[i];
    if(previous.id===id){
      if(previous.id!==next.id||previous.kind!==next.kind||previous.name!==next.name||previous.bypass!==next.bypass)return null;
      target=next;
    }else if(!samePatchValue(previous,next))return null;
  }
  return target;
}
function commit(change,changedId='',onApplied,inspectorEdit) {
  const group=historyGroup();
  releaseSurfaceTriggers();
  return queueGraphEdit(async session=>{
    const current=sharinganRuntime?await request('patch'):state.patch;
    const next=structuredClone(current),edit={};
    if(change(next,edit)===false)return;
    const modeEdits=[];
    for(const w of current.panelWidgets??[]){
      if(w.kind!=='modeSelector'||!w.node||!w.key)continue;
      const before=modById(w.node,current),after=modById(w.node,next);
      if(before&&after&&before[w.key]!==after[w.key])modeEdits.push({node:w.node,key:w.key});
    }
    const performed=new Map();liveDuringEdit=performed;
    let updated;
    try{updated=await request('editPatch',{patch:next,changed:changedId,historyGroup:group,modeEdits,...edit});}
    finally{liveDuringEdit=null;}
    if(state!==session)return;
    for(const [id,value] of performed){
      const c=updated.controls.find(item=>item.id===id);
      if(c?.type==='vector'&&typeof value==='object')updateLocalControl(updated,c,value.x,null,value.y);
      else if(c&&value>=c.min&&value<=c.max&&(c.type!=='button'||value===c.min||value===c.max))
        updateLocalControl(updated,c,value);
    }
    const localNode=mapRenderer&&inspectorEdit?.parameterNode&&!performed.size
      ?changedParameterNode(state.patch,updated,inspectorEdit.parameterNode):null;
    state.patch=updated;onApplied?.();
    if(sharinganRuntime){runtimeMirrors?.update();return;}
    modified();notice();
    if(localNode&&mapRenderer?.refreshParameterNode(localNode))panelRenderer?.updateMirrorSource(localNode.id);
    else renderPatch();
    if(changedId)mapRenderer?.pulseControl(changedId);
    if(inspectorEdit)refreshInspectorValues?.();else await paintInspector();
  },inspectorEdit?.field);
}
function editInspector(change,{control='',applied,field,parameterNode}={}) {
  return commit(change,control,applied,{field,parameterNode});
}
// Handle the parameter before canvas selection, range dragging or button activation.
const parameterResets=new WeakMap();
function bindParameterReset(control,reset){parameterResets.set(control,reset);}
function bindOptionReset(select,factory){
  bindParameterReset(select,()=>{
    const options=[...select.options];
    // Loop endpoints can be constrained by the current breakpoint list.
    const option=options.find(o=>o.value===String(factory)) ??
      (typeof factory==='number'&&options.length?options.reduce((a,b)=>Math.abs(+b.value-factory)<Math.abs(+a.value-factory)?b:a):null);
    if(option && select.value!==option.value){select.value=option.value;return select.onchange();}
  });
}
// Leave double-clicks on text, curve points and discrete controls to their own editors.
function resetTarget(e){
  const control=e.composedPath().find(target=>parameterResets.has(target))??e.target.closest?.('label')?.control;
  if(parameterResets.has(control)&&!control.disabled&&!control.readOnly)return control;
}
function resetParameter(e,control){
  e.preventDefault();e.stopImmediatePropagation();
  control.focus?.({preventScroll:true});
  act(parameterResets.get(control))();
}
document.addEventListener('dblclick',e=>{
  if(e.button!==0||e.ctrlKey||e.shiftKey||e.altKey||e.metaKey)return;
  const control=resetTarget(e);
  if(control?.matches('input[type=range],[role=slider],.vectorGrid'))resetParameter(e,control);
},true);
let resetPointer=null;
document.addEventListener('pointerdown',e=>{
  if(!e.isPrimary)return;
  resetPointer=null;
  if(e.button!==0||!e.ctrlKey||e.shiftKey||e.altKey||e.metaKey)return;
  const control=resetTarget(e);
  if(!control)return;
  resetPointer=e.pointerId;
  resetParameter(e,control);
},true);
document.addEventListener('click',e=>{
  if(resetPointer!==null && e.detail>0 && (e.pointerId===undefined || e.pointerId===resetPointer)){
    resetPointer=null;e.preventDefault();e.stopImmediatePropagation();
  }
},true);
// Keep partial numbers and IME composition in the input. Only complete values enter the edit queue.
function liveField(field,read,write,display,invalidMessage,drag={}) {
  let composing=false,last,dragText;
  const format=drag.format??(value=>field.step==='1'?String(value):currentText(value));
  const apply=act(async value=>{
    if(value==null){last=undefined;return;}
    if(value===last)return;
    last=value;
    try{await write(value);}catch(ex){last=undefined;throw ex;}
  });
  const submit=e=>{
    if(composing||e.isComposing||(e.type==='change'&&field.value===dragText))return;
    dragText=undefined;
    return apply(read());
  };
  if(drag.defaultValue!==undefined){
    const reset=async()=>{
      const value=typeof drag.defaultValue==='function'?drag.defaultValue():drag.defaultValue;
      if(!Number.isFinite(value))return;
      const shown=format(value);
      field.value=dragText=shown;last=undefined;
      await apply(value);
      if(field.isConnected && field.value===shown && dragText===shown)field.value=dragText=String(display());
    };
    bindParameterReset(field,reset);
    if(drag.face)bindParameterReset(drag.face,reset);
  }
  if(field.type==='number'&&(drag.range||(field.min!==''&&field.max!==''))){
    const range=drag.range??(()=>({value:drag.value?drag.value():field.valueAsNumber,
      min:Number(field.min),max:Number(field.max),step:Number(field.step)||0}));
    bindVerticalDrag(field,range,position=>{
      const value=drag.convert?drag.convert(position):position;
      if(!Number.isFinite(value))return;
      // A displayed tenth may stand for a finer drag position, e.g. the 0.01 Hz endpoint.
      field.value=dragText=format(value);
      apply(value);
    },undefined,async()=>{
      const shown=field.value;
      await edits;
      if(field.isConnected&&field.value===shown&&dragText===shown)field.value=dragText=String(display());
    });
  }
  field.addEventListener('compositionstart',()=>{composing=true;});
  field.addEventListener('compositionend',e=>{composing=false;submit(e);});
  field.addEventListener('input',submit);
  field.addEventListener('change',submit);
  field.addEventListener('focus',()=>{last=undefined;});
  field.addEventListener('blur',async()=>{
    const invalid=field.value!==dragText&&read()==null;
    await edits;
    if(!field.isConnected||document.activeElement===field)return;
    field.value=display();
    if(invalid)notice(invalidMessage,true);
  });
}
function validNumber(field) {
  return Number.isFinite(field.valueAsNumber)&&field.validity.valid?field.valueAsNumber:null;
}
// Text entry uses display units independently of the knob's normalized drag steps.
function decimalValue(field) {
  const value=validNumber(field);
  return value===null?null:bounded(roundTenth(value),field.min===''?-Infinity:Number(field.min),field.max===''?Infinity:Number(field.max));
}
function initPatch() {
  for(const mode of ['map','panel']){
    const activate=act(()=>activateView(mode)),pane=$(mode+'Pane');
    initCanvasZoom(mode,$(mode==='map'?'chain':'surfaceCanvas'));
    $(mode+'Tab').onclick=act(async()=>{
      await activateView(mode);
      if(view===mode)$(mode==='map'?'chain':'surfaceCanvas').focus({preventScroll:true});
    });
    for(const event of ['pointerdown','focusin','click','contextmenu'])pane.addEventListener(event,activate,true);
  }
  $('gridSnap').onclick=()=>{snapGrid[view]=!snapGrid[view];updateGridSnapButton();};
  initLibraryResize();
  initCanvasSplit();
  $('unlink').onclick=act(disconnect);
  initControlShelf();
  initGraphCommands();
  initPanelCommands();
  initNodeEditors();
}
function updateWireHint() {
  $('mapTools').hidden=!sourcePort&&!selectedWire&&nodeSelection.size<2;
  $('wireHint').textContent=sourcePort?(sourceKind==='control'?'Select a target node':sourceKind==='gate'?'Select a Gate / Reset input':'Select a target input')+' · Esc to cancel':selectedWire?ioWireName(selectedWire):nodeSelection.size>1?nodeSelection.size+' nodes selected':'';
  $('unlink').hidden=!selectedWire;
  scheduleCanvasEditors();
  document.querySelectorAll('.port.output').forEach(p=>p.classList.toggle('armed',p.dataset.id===sourcePort&&p.dataset.port===sourceKind&&(!armedChannel||armedChannel===p.dataset.channel)));
}
function disconnectWire(edge) {
  if(!edge)return;
  const key=edgeKey(edge);
  return commit(p=>{
    if(!graphEdges().some(link=>edgeKey(link)===key))return false;
    removeGraphEdge(p,edge);
  });
}
function disconnect() {
  return disconnectWire(selectedWire);
}
function showWireInspector(box) {
  if(['control','analysis','scope'].includes(selectedWire.type)){showIoWire(box,selectedWire);return;}
  if(selectedWire.type && selectedWire.type!=='midi'){showModWire(box,selectedWire);return;}
  const head=el('div','','paramHead');head.append(el('h3',selectedWire.type==='midi'?'MIDI Connection':'Audio Connection'),el('p',ioWireName(selectedWire)),action('Disconnect',disconnect));box.append(head);
}
function activateView(mode) {
  if(mode===view||!state.patch)return;
  view=mode;if(mode!=='map')closeComponentFinder(false);clearWireSource();closeGraphMenu();notice();
  if(dualView){updateWorkspaceChrome();updateWireHint();}
  else renderPatch();
  return renderParams();
}
function updateGridSnapButton() {
  const button=$('gridSnap'),map=view==='map';
  const label=(map?'Routing':'Panel')+' Grid Snap';
  button.setAttribute('aria-controls',map?'chain':'surfaceCanvas');
  button.setAttribute('aria-label',label);
  button.setAttribute('aria-pressed',String(snapGrid[view]));
  button.title=label+' · '+gridStep+' px';
}
function updateWorkspaceChrome() {
  for(const mode of ['map','panel']){
    const active=mode===view;
    $(mode+'Tab').setAttribute('aria-pressed',String(active));
  }
  $('dualView').setAttribute('aria-pressed',String(dualView));
  $('nodePanels').hidden=!dualView&&view!=='map';
  updateGridSnapButton();
  $('pluginShelf').hidden=view!=='map';$('controlShelf').hidden=view!=='panel';
  const shelfName=view==='map'?'Plugin Library':'Controls';
  $('library').setAttribute('aria-label',shelfName);
  $('libraryToggle').title=shelfName;$('libraryToggle').setAttribute('aria-label',shelfName);
  $('libraryToggle').setAttribute('aria-controls',view==='map'?'pluginShelf':'controlShelf');
  const nmods=state.patch.mods?.length??0;
  const nregions=state.patch.regions?.length??0;
  const meters=state.patch.analyzers?.length??0,texts=state.patch.texts?.length??0;
  $('mapTab').title='Routing · Plugins: '+state.chain.length+(nmods?' · Modules: '+nmods:'');
  $('panelTab').title='Panel · Controls: '+(visiblePanelControls(state.patch).length+(state.patch.panelWidgets?.length??0))+(meters?' · Analyzers: '+meters:'')+(nregions?' · Regions: '+nregions:'')+(texts?' · Text items: '+texts:'');
  const area=$(view+'Pane').querySelector('.canvasArea');
  if($('notice').parentElement!==area)area.append($('notice'));
}
function renderPatch() {
  if(!state.patch)return;
  if(sourceKind==='control'&&armedChannel&&!controlOutput(armedChannel))clearWireSource();
  if(graphMenu?.matches('.parameterMenu')){
    const {channel,modSource,node}=graphMenu.dataset;
    if(!(modSource?modById(modSource):controlOutput(channel))||!targetForControl(node))closeGraphMenu();
  }
  const showMap=dualView||view==='map',showPanel=dualView||view==='panel';
  const mapBox=$('chain'),panelBox=$('surfaceCanvas'),deck=$('canvasDeck');
  const layoutChanged=deck.classList.contains('dual')!==dualView;
  if(mapRenderer&&(layoutChanged||!showMap))mapRenderer.viewport.capture();
  if(mapRenderer&&!showMap){releaseSurfaceTriggers();mapRenderer.destroy();mapRenderer=null;}
  if(panelRenderer&&(layoutChanged||!showPanel))panelRenderer.viewport.capture();
  if(panelRenderer&&!showPanel){
    releaseSurfaceTriggers();
    panelRenderer.destroy();panelRenderer=null;
  }
  deck.classList.toggle('dual',dualView);
  $('canvasSplit').hidden=!dualView;
  $('mapPane').hidden=!showMap;$('panelPane').hidden=!showPanel;
  updateWorkspaceChrome();
  if(showMap){
    if(!mapRenderer)mapRenderer=createMap(mapBox);
    mapRenderer.update(layoutChanged);updateWireHint();
  }
  if(showPanel){
    if(!panelRenderer)panelRenderer=createSurfaceCanvas(panelBox);
    panelRenderer.update(layoutChanged);
  }
  scheduleCanvasEditors();
}
function curve(x,y,u,v,bend=0){
  const gap=u-x,d=gap>0?gap*.5:bounded(-gap*.35,32,120);
  const nearHorizontalReturn=gap<=0&&Math.abs(v-y)<24;
  if(nearHorizontalReturn)bend-=48;
  if(!bend)return `M ${x} ${y} C ${x+d} ${y}, ${u-d} ${v}, ${u} ${v}`;
  // Offset the midpoint of the split cubic. Both endpoints retain horizontal tangents.
  const middleX=(x+u)/2,middleY=(y+v)/2+bend,handle=(gap-d)/4,rise=(v-y)/4;
  return `M ${x} ${y} C ${x+d/2} ${y}, ${middleX-handle} ${middleY-rise}, ${middleX} ${middleY}`+
    ` C ${middleX+handle} ${middleY+rise}, ${u-d/2} ${v}, ${u} ${v}`;
}
function createMap(box) {
  const frame=el('div','','graphFrame'),world=el('div','','graphWorld');
  const wires=document.createElementNS(svgNS,'svg');wires.classList.add('wires');world.append(wires);
  const nodes=new Map(),cables=new Map(),positionDrafts=new Map(),portGroups=new WeakMap();
  const viewport=createCanvasViewport(box,'map',frame,world,()=>{
    let left=0,top=0,right=0,bottom=0;
    for(const n of nodes.values()){
      left=Math.min(left,n.offsetLeft);top=Math.min(top,n.offsetTop);
      right=Math.max(right,n.offsetLeft+n.offsetWidth);bottom=Math.max(bottom,n.offsetTop+n.offsetHeight);
    }
    return {left,top,right,bottom};
  });
  function jack(id,side,kind='audio',channel){
    const n=nodes.get(id),selector='.'+side+'[data-port="'+kind+'"]';
    const exact=channel==null?null:n.querySelector(selector+'[data-channel="'+CSS.escape(String(channel))+'"]');
    return exact??n.querySelector(selector);
  }
  function anchor(p){
    // Row-bound jacks can sit inside bordered, fractional-height containers.
    const r=p.getBoundingClientRect();
    const center=worldPoint(world,{clientX:r.left+r.width/2,clientY:r.top+r.height/2});
    return [center.x,center.y];
  }
  function redraw(moved) {
    scheduleCanvasEditors();
    const anchors=new Map();
    function position(port){
      if(!anchors.has(port))anchors.set(port,anchor(port));
      return anchors.get(port);
    }
    for(const {from,to,line,hit,flow,output,input,bend} of cables.values()) {
      if(moved&&!moved.has(from)&&!moved.has(to))continue;
      const edge=hit.graphLink;
      const d=curve(...position(output),...position(input),bend);
      if(line.getAttribute('d')!==d){line.setAttribute('d',d);flow.setAttribute('d',d);hit.setAttribute('d',d);hit.graphPath=new Path2D(d);}
      line.classList.toggle('selected',!!selectedWire&&edgeKey(selectedWire)===edgeKey(edge));
    }
  }
  function syncCables() {
    const keep=new Set(),groups=new Map();
    for(const link of graphEdges()) {
      const key=edgeKey(link);keep.add(key);
      if(!cables.has(key)){
        const line=document.createElementNS(svgNS,'path');line.classList.add('cable');
        const hit=document.createElementNS(svgNS,'path');hit.classList.add('cableHit');hit.setAttribute('tabindex','0');hit.setAttribute('role','button');
        hit.dataset.from=link.from;hit.dataset.to=link.to;
        if(link.type)line.classList.add(link.type+'Cable');
        line.dataset.signal=hit.dataset.signal=portSignal[link.out??'audio'];
        if(link.channel)hit.dataset.channel=link.channel;
        const choose=act(async e=>{
          const picked=e?.detail>0?wireAtPoint(world,e.clientX,e.clientY):null;
          const edge=(picked??hit).graphLink;
          if(e?.altKey&&e.button===0&&!e.ctrlKey&&!e.shiftKey&&!e.metaKey){
            e.preventDefault();box.focus({preventScroll:true});
            return disconnectWire(edge);
          }
          selectNodes([]);selectedWire=edge;redraw();updateWireHint();box.focus({preventScroll:true});await renderParams();
        });
        hit.onclick=choose;
        hit.onkeydown=e=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();choose();}};
        const flow=document.createElementNS(svgNS,'path');flow.classList.add('wireFlow');
        flow.dataset.signal=hit.dataset.signal;flow.setAttribute('aria-hidden','true');
        wires.append(line,hit,flow);cables.set(key,{from:link.from,to:link.to,line,hit,flow,until:0});
      }
      const cable=cables.get(key),hit=cable.hit;hit.graphLink=link;
      const sourceChannel=link.type==='control'?link.channel:link.fromPort;
      const targetChannel=link.type==='analysis'||link.type==='scope'?link.channel:link.toPort??0;
      cable.output=jack(link.from,'output',link.out??'audio',sourceChannel);
      cable.input=jack(link.to,'input',link.input??'audio',targetChannel);
      if(!groups.has(cable.output))groups.set(cable.output,new Map());
      const destinations=groups.get(cable.output);
      if(!destinations.has(cable.input))destinations.set(cable.input,[]);
      destinations.get(cable.input).push(cable);
      hit.setAttribute('aria-label',signalNames[hit.dataset.signal]+' · '+ioWireName(link));
      if(selectedWire&&edgeKey(selectedWire)===key)selectedWire=link;
    }
    // Only connections with the same two physical jacks need separate midpoints.
    for(const destinations of groups.values())for(const group of destinations.values()){
      const span=group.length-1,spacing=Math.min(18,96/Math.max(1,span));
      group.forEach((cable,i)=>{cable.bend=(i-span/2)*spacing;});
    }
    for(const [key,cable] of cables)if(!keep.has(key)){cable.line.remove();cable.hit.remove();cable.flow.remove();cables.delete(key);}
    if(selectedWire&&!keep.has(edgeKey(selectedWire)))selectedWire=null;
  }
  async function connect(from,to,out,input,channel,fromPort){
    clearWireSource();selectedWire=null;updateWireHint();
    if(out==='audio'&&input==='audio')await commit(p=>{
      const toPort=Number(channel??0);
      p.links.push({from,to,...(fromPort?{fromPort}:{}),...(toPort?{toPort}:{})});
    });
    else if(out==='midi'&&input==='midi')await commit(p=>(p.midiLinks??=[]).push({from,to,...(fromPort?{fromPort}:{})}));
    else if(out==='audio'&&input==='analysis')await commit(p=>{const m=p.analyzers?.find(m=>m.id===channel);if(m)setAudioSource(m,'source',from,fromPort);});
    else if(out==='value'&&input==='scope')await commit(p=>setAudioSource(panelItem(p,channel),'source',from,fromPort));
    else await connectModPorts(from,to,out,input,fromPort,Number(channel??0));
  }
  function portChannels(jack){
    return portGroups.get(jack)?.map((_,i)=>i)??[jack.dataset.channel];
  }
  function canConnectChannels(output,input,sourceChannel,targetChannel){
    const {id:from,port:out}=output.dataset,{id:to,port:into}=input.dataset;
    const fromPort=Number(sourceChannel??0),toPort=Number(targetChannel??0);
    if(out==='audio'&&into==='audio')
      return !state.patch.links.some(r=>r.from===from&&r.to===to&&(r.fromPort??0)===fromPort&&(r.toPort??0)===toPort);
    if(out==='midi')return !(state.patch.midiLinks??[]).some(r=>r.from===from&&r.to===to
      &&(!fromPort||!r.fromPort||r.fromPort===fromPort));
    if(out==='gate')return !hasGateConnection(modById(to),from,fromPort,toPort);
    const targetKind=modById(to)?.kind;
    const fixed=into==='target'&&!sharesModulationInput(targetKind)&&inputMapping(targetKind);
    if(out==='value'&&fixed)return !(state.patch.modRoutes??[]).some(r=>r.from===from&&(r.fromPort??0)===fromPort&&r.to===to&&r.key===fixed.key);
    return true;
  }
  function choosePortChannel(jack,x,y,available,choose){
    const labels=portGroups.get(jack);
    if(!labels)return choose(jack.dataset.channel);
    const input=jack.classList.contains('input'),signal=jack.dataset.signal;
    const title=nodeName(jack.dataset.id)+' '+(signal==='gate'?'Gate':signalNames[signal])+' '+(input?'Input':'Output');
    const unavailable=input?'Connected':'In Use';
    return showCanvasMenu({clientX:x,clientY:y},box,labels.map((label,i)=>{
      const enabled=available(i);
      return [label,enabled?'':unavailable,enabled,()=>choose(i)];
    }),title);
  }
  function join(output,input,x,y){
    const {id:from,port:kind}=output.dataset,{id:to,port:targetKind}=input.dataset;
    const session=state;
    const ready=()=>state===session&&output.isConnected&&input.isConnected;
    const canConnect=(fromChannel,toChannel)=>canConnectChannels(output,input,fromChannel,toChannel);
    function wire(fromChannel,toChannel){
      if(!ready()||!canConnect(fromChannel,toChannel))return;
      const fromPort=Number(fromChannel??0);
      if(kind==='control')return chooseMappedParameter(fromChannel,to,x,y);
      if(kind==='value'&&targetKind!=='scope'){
        const targetMod=modById(to)?.kind;
        const target=targetKind==='target'&&!sharesModulationInput(targetMod)&&inputMapping(targetMod);
        if(target)return editInspector(p=>addModulationRoute(p,{from,to,...target,fromPort}));
        return chooseMappedParameter(null,to,x,y,from,null,null,fromPort);
      }
      return connect(from,to,kind,targetKind,toChannel,fromPort);
    }
    if(portGroups.has(output)||portGroups.has(input)){
      clearWireSource();selectedWire=null;updateWireHint();
    }
    const inputs=portChannels(input);
    function chooseInput(fromChannel){
      if(!ready())return;
      return choosePortChannel(input,x,y,toChannel=>canConnect(fromChannel,toChannel),toChannel=>wire(fromChannel,toChannel));
    }
    return choosePortChannel(output,x,y,fromChannel=>inputs.some(toChannel=>canConnect(fromChannel,toChannel)),chooseInput);
  }
  function port(id,side,kind='audio',channel=null,labels=[]){
    const p=el('button','','port '+side);p.dataset.id=id;p.dataset.port=kind;p.dataset.signal=portSignal[kind];
    if(labels.length>1){
      portGroups.set(p,labels);
      p.setAttribute('aria-haspopup','menu');
    }else if(labels.length===1){
      if(labels[0]!==portNames[kind])p.dataset.label=labels[0];
      channel=channel??'0';
    }
    if(channel)p.dataset.channel=channel;
    let dragged=false;
    function compatible(other){
      if(!other||other.dataset.id===id||other.classList.contains(side))return false;
      const output=side==='output'?p:other,input=side==='input'?p:other;
      if(output.dataset.signal!==input.dataset.signal)return false;
      if(input.dataset.port==='reset' && ['textModulator','imageScanner'].includes(modById(input.dataset.id)?.kind)
          && modById(output.dataset.id)?.kind!=='trigger')return false;
      const inputs=portChannels(input);
      return portChannels(output).some(from=>inputs.some(to=>canConnectChannels(output,input,from,to)));
    }
    p.onclick=act(async e=>{
      if(dragged&&e.detail>0)return;
      if(side==='output'){
        clearWireSource();selectedWire=null;
        if(kind==='value'){notice('Drag the modulation output onto a target node.');updateWireHint();return;}
        sourcePort=id;sourceKind=kind;armedChannel=channel;setControlTargets(kind==='control');updateWireHint();
      }else if(sourcePort){
        const output=world.querySelector('.port.output.armed');
        if(!compatible(output)){notice('Choose a compatible port.');return;}
        const r=p.getBoundingClientRect();await join(output,p,r.right,r.bottom);
      }
    });
    p.onpointerdown=e=>{
      if(e.button!==0)return;
      // Preserve the armed output until a click on its input has been handled.
      if(side==='output')clearWireSource();
      dragged=false;
      const start={x:e.clientX,y:e.clientY};let preview,hovered,candidates=[];
      const opposite=side==='output'?'input':'output';
      function hover(next){
        if(hovered===next)return;
        hovered?.classList.remove('wireHover');hovered?.closest('.patchNode').classList.remove('wireHoverNode');
        hovered=next;hovered?.classList.add('wireHover');hovered?.closest('.patchNode').classList.add('wireHoverNode');
        scheduleCanvasEditors();
      }
      function cleanup(){
        cancelWireGesture=null;preview?.remove();hover(null);
        for(const target of candidates)target.classList.remove('wireCandidate');
        if(dragged){box.classList.remove('wireDrag');box.style.removeProperty('--dragSignal');setControlTargets(false);clearDropPreviews();}
      }
      function hit(x,y){
        const el=document.elementFromPoint(x,y);
        if(!el||!world.contains(el))return null;
        const direct=el.closest('.port');if(candidates.includes(direct))return direct;
        const n=el.closest('.patchNode');
        if(n){
          const ports=candidates.filter(c=>c.closest('.patchNode')===n);
          if(!direct&&kind==='value'&&ports.length>1)return ports.find(c=>c.dataset.port==='parameter')??null;
          if(ports.length===1&&(!direct||kind==='value'||kind==='control'))return ports[0];
        }
        let best=null,distance=14;
        for(const target of candidates){
          const b=target.getBoundingClientRect(),d=Math.hypot(x-b.left-b.width/2,y-b.top-b.height/2);
          if(d<distance){best=target;distance=d;}
        }
        return best;
      }
      function moveWire(move){
        if(!preview&&Math.hypot(move.clientX-start.x,move.clientY-start.y)<4)return;
        if(!preview){
          dragged=true;sourcePort=null;armedChannel=null;updateWireHint();
          preview=document.createElementNS(svgNS,'path');preview.setAttribute('class','cable preview');
          preview.dataset.signal=portSignal[kind];wires.append(preview);box.classList.add('wireDrag');
          box.style.setProperty('--dragSignal',getComputedStyle(p).getPropertyValue('--signal'));
          setControlTargets(['control','value','target','parameter','mapping'].includes(kind));
          // Upstream nodes cannot take this output. For a reverse drag, exclude downstream sources.
          const neighbors=new Map(),blocked=new Set([id]),pending=[id];
          for(const edge of graphEdges()){
            if(['control','analysis','scope'].includes(edge.type))continue;
            const [a,b]=side==='output'?[edge.to,edge.from]:[edge.from,edge.to];
            if(!neighbors.has(a))neighbors.set(a,[]);neighbors.get(a).push(b);
          }
          while(pending.length){
            for(const next of neighbors.get(pending.pop())??[])if(!blocked.has(next)){blocked.add(next);pending.push(next);}
          }
          candidates=[...world.querySelectorAll('.port.'+opposite)].filter(c=>compatible(c)&&!blocked.has(c.dataset.id));
          for(const target of candidates)target.classList.add('wireCandidate');
        }
        hover(hit(move.clientX,move.clientY));
        const at=worldPoint(world,move),fixed=anchor(p);
        const free=hovered?anchor(hovered):[at.x,at.y];
        preview.setAttribute('d',side==='output'?curve(...fixed,...free):curve(...free,...fixed));
      }
      cancelWireGesture=trackPointer(p,e,moveWire,async up=>{
        moveWire(up);const dest=hovered;cleanup();if(!dragged||!dest)return;
        const output=side==='output'?p:dest,input=side==='input'?p:dest;
        await join(output,input,up.clientX,up.clientY);
      },cleanup);
    };
    return p;
  }
  function createNode(id,endpoint,mod,system){
    const node=el('div','','patchNode'+(endpoint?' endpoint':''));node.dataset.node=id;
    const title=el('button','','nodeTitle');title.append(el('small'),el('strong'));
    node.append(title);
    if(system){node.dataset.system=system;updateSystemNode(node,system,port);}
    else if(mod){
      node.classList.add('modNode');
      node.dataset.modKind=mod.kind;
      const spec=patchModuleSpec(mod.kind);
      if(spec){
        node.classList.add('patchModuleNode');
        const add=(side,signal,labels)=>{
          if(labels.length)node.append(port(id,side,signal,null,labels));
        };
        if(spec.instrument||spec.midiEffect||spec.midiInput)add('input','midi',['MIDI']);
        add('input','audio',spec.audioInputs);
        add('input','reset',spec.triggers);
        add('input','target',['Parameters']);
        add('output','audio',selectableAudioOutputs(mod));
        add('output','midi',spec.midiOutputs);
        add('output','gate',spec.gates);
        add('output','value',spec.values);
      }else if(mod.kind==='imageScanner')node.append(port(id,'input','reset'),port(id,'output','audio'),port(id,'output','value'));
      else if(hasAudioPorts(mod.kind)){
        if(mod.kind==='macroOscillator'||mod.kind==='operatorFm'){
          const trigger=port(id,'input','reset');trigger.dataset.label='Trigger';
          node.append(port(id,'input','midi'),trigger);
        }else if(modKinds[mod.kind].sampler)node.append(port(id,'input','midi'),port(id,'input','reset'));
        else if(mod.kind==='osc')node.append(port(id,'input','midi'));
        else node.append(port(id,'input','audio',null,scannerInputNames.slice(0,modKinds[mod.kind].scannerInputs??0)));
        if(!modKinds[mod.kind].split&&!['macroOscillator','operatorFm'].includes(mod.kind))node.append(port(id,'output','audio'));
      }
      if(mod.kind==='midi'){
        node.append(port(id,'output','midi'),port(id,'output','gate'));
        for(const [channel,label] of midiValueOutputs(mod))node.append(port(id,'output','value',String(channel),[label]));
        node.dataset.ccs=JSON.stringify(mod.ccs);
      }else if(mod.kind==='trigger')node.append(port(id,'output','gate'));
      else if(!modKinds[mod.kind].audio&&!spec){
        if(mod.kind==='follower')node.append(port(id,'output','gate'));
        node.append(port(id,'output','value'),port(id,'input',inputMapping(mod.kind)?'target':modKinds[mod.kind].audioTap?'tap':'reset'));
      }
      node.classList.toggle('shaperNode',shaperIds.includes(mod.kind));
      const fixed=inputMapping(mod.kind),shared=sharesModulationInput(mod.kind);
      if(mod.kind==='gain'||modKinds[mod.kind].scannerInputs)node.append(port(id,'input','target'));
      if(!spec&&!shared)node.append(port(id,'input',fixed?'parameter':'target'));
      if(shared)node.querySelector('[data-port=target]').setAttribute('aria-haspopup','dialog');
      else if(fixed)node.querySelector('[data-port=target]').dataset.label=fixed.label;
      node.modPanel=createModPanel(mod,port);
      node.loadDroppedAsset=node.modPanel.loadDroppedAsset;
      node.append(node.modPanel.element);
    }else{
      const plugin=state.chain.find(s=>s.id===id);
      if(id!=='IN'&&!plugin?.instrument)node.append(port(id,'input'));
      if(id!=='OUT')node.append(port(id,'output'));
      if(id==='IN'||plugin?.midiOut)node.append(port(id,'output','midi'));
      if(id==='OUT'||plugin?.midiIn)node.append(port(id,'input','midi'));
      if(!endpoint){
        node.append(editorDisclosure(id));
        node.append(port(id,'input','target'));
        const mask=el('div','','pluginDropMask');
        mask.append(el('span','Drag it here !','pluginDropHint'));node.append(mask);
        node.ondblclick=act(e=>{
          if(nodePanelExpanded(id) || e.button!==0 || e.target.closest('.port,.bypass,.editorDisclosure'))return;
          e.preventDefault();return openFloatingEditor(id);
        });
      }
    }
    if(!system&&!endpoint){
      node.append(bypassButton(id,mod?.bypass,true));
      node.classList.add('mappable');node.append(port(id,'input','mapping'));
    }
    // Reserve the header for Mapping and bypass. Channel rows own their nested jacks.
    if(!system)for(const side of ['input','output']){
      const ports=node.querySelectorAll(':scope > .port.'+side+':not([data-port=mapping])');
      ports.forEach((p,i)=>p.style.setProperty('--port-row',i+(endpoint?0:1)));
    }
    bindNodeGestures(node,title,id,redraw,positionDrafts);
    return node;
  }
  function measureMod(mod){
    const node=createNode(mod.id,false,mod,null);
    node.style.visibility='hidden';
    world.append(node);
    try{
      node.modPanel.update(mod);
      return {width:node.offsetWidth,height:node.offsetHeight};
    }finally{node.modPanel.disconnect?.();node.remove();}
  }
  function update(cameraCaptured=false){
    if(!cameraCaptured)viewport.capture();
    const ids=['IN',...state.chain.map(s=>s.id),'OUT',...(state.patch.mods??[]).map(m=>m.id),systemId('controller'),systemId('analyzer')],keep=new Set(ids);
    for(const [id,node] of nodes)if(!keep.has(id)){
      node.modPanel?.disconnect?.();
      node.remove();nodes.delete(id);positionDrafts.delete(id);editorFrames.delete(id);prewarmed.delete(id);frameCapture.delete(id);
      panelViewExceptions.delete(id);
    }
    world.classList.toggle('withEditors',hasExpandedEditors());
    let autoX=136;
    ids.forEach((id,i)=>{
      const endpoint=id==='IN'||id==='OUT',slot=state.chain[i-1],mod=modById(id),system=systemKind(id);
      let node=nodes.get(id);
      if(node&&((node.dataset.system??null)!==system||(mod?.kind==='midi'&&node.dataset.ccs!==JSON.stringify(mod.ccs)))){
        node.modPanel?.disconnect?.();node.remove();nodes.delete(id);positionDrafts.delete(id);node=null;
      }
      if(!node){
        node=createNode(id,endpoint,mod,system);
        world.insertBefore(node,nodes.get('OUT')??null);nodes.set(id,node);
      }
      if(system)updateSystemNode(node,system,port);
      else if(!endpoint){
        const bypassed=!!(mod??slot).bypass;
        node.classList.toggle('bypassed',bypassed);
        if(modKinds[mod?.kind]?.scannerInputs)node.classList.toggle('scannerMapped',state.patch.controls.some(c=>c.maps.some(m=>m.node===id)));
        node.querySelector('.bypass').setAttribute('aria-pressed',String(bypassed));
        if(mod)node.modPanel.update(mod);else updateNodeEditor(node,id);
      }
      if(!positionDrafts.has(id)){
        let pos=system?(state.patch[system+'Position']??defaultSystemPosition(system)):editorDrafts.get(id)??state.patch.positions[id]??{x:i===0?24:autoX,y:56};
        if(system&&!state.patch[system+'Position']){
          const prior=ids.slice(0,i).map(key=>nodes.get(key)).filter(Boolean).sort((a,b)=>a.offsetTop-b.offsetTop);
          for(const n of prior){
            if(pos.x+node.offsetWidth+12>n.offsetLeft&&pos.x<n.offsetLeft+n.offsetWidth+12&&
                pos.y+node.offsetHeight+12>n.offsetTop&&pos.y<n.offsetTop+n.offsetHeight+12)
              pos={x:pos.x,y:Math.min(nodePositionLimit,Math.ceil((n.offsetTop+n.offsetHeight+16)/gridStep)*gridStep)};
          }
        }
        node.style.left=pos.x+'px';node.style.top=pos.y+'px';
      }
      if(i>0)autoX=Math.min(nodePositionLimit,Math.max(autoX,node.offsetLeft)+Math.max(176,node.offsetWidth+32));
      node.classList.toggle('selected',nodeSelection.has(id)&&!selectedWire);
      if(system)return;
      const title=node.firstElementChild;title.title=nodeName(id);
      const generic=nodePanelExpanded(id)&&nodeEditorSizes.get(id)?.generic?' · Generic Parameters':'';
      title.firstElementChild.textContent=endpoint?'Audio / MIDI':mod?modKinds[mod.kind].group:(slot.bypass?'Bypass':slot.instrument?'Instrument':'FX')+'  /  '+String(i).padStart(2,'0')+generic;
      title.querySelector('strong').textContent=endpoint?id:mod?mod.name:slot.name;
      for(const p of node.querySelectorAll('.port')){
        const side=p.classList.contains('input')?'Input':'Output';
        const type=mod?.kind==='trigger'&&mod.outputMode==='trigger'&&p.dataset.port==='gate'?'Trigger':portNames[p.dataset.port];
        p.title=title.title+' · '+type+' '+side+(p.dataset.label?' · '+p.dataset.label:'');p.setAttribute('aria-label',p.title);
      }
    });
    syncCables();viewport.fit(camera,true);redraw();
  }
  bindCanvasGestures(box,world,nodes,redraw);
  function clearActivity(){
    for(const cable of cables.values()){cable.until=0;cable.flow.classList.remove('transmitting');}
    for(const node of nodes.values())node.modPanel?.showActivity?.(null,{},false,Infinity);
  }
  function pulseControl(id){
    const now=performance.now();
    for(const cable of cables.values()){
      const edge=cable.hit.graphLink;
      if(edge.type==='control'&&(edge.controlId??edge.channel)===id){cable.until=now+220;cable.flow.classList.add('transmitting');}
    }
  }
  function showActivity(status,currentCables=true){
    const now=performance.now();
    const bypass=new Set(state.chain.filter(s=>s.bypass).map(s=>s.id));
    if(currentCables)for(const [id,off] of Object.entries(status?.bypassed??{})){
      const node=nodes.get(id);if(!node)continue;
      node.classList.toggle('bypassed',off);
      node.querySelector('.bypass')?.setAttribute('aria-pressed',String(off));
      const slot=state.chain.find(s=>s.id===id);
      if(slot){
        const label=node.querySelector('.nodeTitle small');
        const text=label.textContent.replace(/^(Bypass|Instrument|FX)/,off?'Bypass':slot.instrument?'Instrument':'FX');
        if(label.textContent!==text)label.textContent=text;
      }
      if(off)bypass.add(id);else bypass.delete(id);
    }
    if(currentCables)for(const cable of cables.values()){
      const edge=cable.hit.graphLink,source=status?.levels?.[edge.from],ports=status?.ports?.[edge.from];
      let active=false;
      switch(edge.type){
        case 'control':break;
        case 'midi':active=edge.fromPort?ports?.midiChannels&(1<<(edge.fromPort-1)):ports?.midi;break;
        case 'gate':active=source?.gateMask==null?source?.gatePulse:source.gateMask&(1<<(edge.fromPort??0));break;
        case 'mod':case 'scope':{
          const signal=source?.midiValues?.[edge.fromPort??0]?.active??
            (source?.valueMask==null?source?.signal:source.valueMask&(1<<(edge.fromPort??0)));
          active=signal && edge.depth!==0 && (edge.key===powerParameter.key||!bypass.has(edge.to));break;
        }
        case 'listen':case 'analysis':active=(ports?.audio??0)&(1<<(edge.fromPort??0));break;
        default:active=status?.links?.[edge.audioIndex];break;
      }
      if(active)cable.until=now+(edge.type==='midi'||edge.type==='gate'?180:90);
      cable.flow.classList.toggle('transmitting',now<cable.until);
    }
    for(const mod of state.patch.mods??[]){
      const node=nodes.get(mod.id),reading=status?.levels?.[mod.id];
      if(!node||!reading)continue;
      node.modPanel.showActivity?.(mod,reading,status.rendered,now,status.ports?.[mod.id]);
    }
  }
  function refreshParameterNode(mod){
    const node=nodes.get(mod.id);
    if(!node?.modPanel)return false;
    const width=node.offsetWidth,height=node.offsetHeight;
    node.modPanel.update(mod);
    if(width!==node.offsetWidth||height!==node.offsetHeight){viewport.capture();viewport.fit(camera,true);}
    redraw(new Set([mod.id]));
    return true;
  }
  function refreshModRoute(route){
    const key=edgeKey({...route,type:'mod'}),hit=cables.get(key)?.hit;
    if(hit)hit.graphLink={...hit.graphLink,...route,polarity:route.polarity};
    if(selectedWire&&edgeKey(selectedWire)===key)selectedWire=hit?.graphLink??{...selectedWire,...route,polarity:route.polarity};
    const panel=nodes.get(route.to)?.modPanel;
    if(route.key==='mix'&&modById(route.to)?.kind==='modMixer'){
      panel?.update(modById(route.to));panelRenderer?.updateMirrorSource(route.to);
    }else panel?.refreshModulation();
  }
  return {viewport,update,redraw,measureMod,refreshParameterNode,refreshModRoute,destroy(){for(const node of nodes.values())node.modPanel?.disconnect?.();viewport.destroy();},
    triggerSettings:id=>nodes.get(id)?.modPanel?.triggerSettings,
    hasSignals:()=>cables.size>0||state.patch.mods?.length>0,showActivity,clearActivity,pulseControl,updateTrace(mod){
    nodes.get(mod.id)?.modPanel?.update(mod);
  }};
}
function showCurrent(input,value,model) {
  if(input)input.value=model.type==='button'?(value===model.max?'on':'off'):currentText(value);
}
function updateLocalControl(patch,c,value,graph,y){
  c.value=value;if(c.type==='vector')c.y=y;
  const updated=new Set();
  for(const map of c.maps){
    const mod=modById(map.node,patch);
    const t=c.type==='vector'?vectorWeight(c,map.output):(value-c.min)/(c.max-c.min);
    const n=bounded(map.low+t*(map.high-map.low),0,1);
    if(map.key===powerParameter.key){
      const target=mod??state.chain.find(s=>s.id===map.node);
      if(target)target.bypass=n<=.5;
      continue;
    }
    if(!mod)continue;
    const spec=builtinParameters(mod).find(p=>p.key===map.key);if(!spec)continue;
    const {min,max,scale,element}=spec;
    const offset=min===0?1:0;
    let v=scale==='log'||scale==='cut'?bounded((min+offset)*Math.pow((max+offset)/(min+offset),n)-offset,min,max):min+n*(max-min);
    if(spec.band!==undefined)mod.bands.find(b=>b.id===spec.band)[spec.field]=v;
    else if(scale==='cut'){
      const left=mod.cuts[element-1]??min,right=mod.cuts[element+1]??max,gap=Math.min(.1,(right-left)/3);
      mod.cuts[element]=bounded(v,element?left+gap:min,element+1<mod.cuts.length?right-gap:max);
    }else if(scale==='point')mod.points[element].y=v;
    else{
      if(scale==='choice')v=spec.choices[Math.round(n*(spec.choices.length-1))];
      else if(scale==='toggle')v=n>=.5;
      else if(scale==='integer')v=Math.round(v);
      mod[map.key]=v;
    }
    updated.add(mod);
  }
  for(const mod of updated){graph?.updateTrace(mod);panelRenderer?.updateMirrorSource(mod.id);}
}
function setLive(c,value,display,y) {
  const current=state.patch.controls.find(control=>control.id===c.id);
  if(!current)return;
  const v=Math.max(current.min,Math.min(current.max,value));
  ++liveControlRevision;
  const vector=c.type==='vector',session=state;
  if(vector){y=bounded(y,-100,100);pendingVectorWrites.set(c.id,(pendingVectorWrites.get(c.id)??0)+1);}
  liveDuringEdit?.set(c.id,vector?{x:v,y}:v);
  updateLocalControl(state.patch,current,v,mapRenderer,y);c.value=v;if(vector)c.y=y;
  display(v);if(vector&&controlId===c.id)refreshInspectorValues?.();modified();
  return request('controlValue',{id:c.id,value:v,historyGroup:historyGroup(),momentary:c.buttonMode==='trigger',...(vector?{y}:{})}).then(()=>{if(state===session)mapRenderer?.pulseControl(c.id);})
    .catch(ex=>notice(ex.message,true)).finally(()=>{
      if(!vector)return;
      const count=pendingVectorWrites.get(c.id)-1;
      if(count)pendingVectorWrites.set(c.id,count);else pendingVectorWrites.delete(c.id);
    });
}
async function editSurface(box,rev) {
  if(panelSelection.size>1){
    const group=el('div','','configCard');box.append(group);
    group.append(el('h3',panelSelection.size+' items selected'),el('p',panelCountText(),'meta'));
    const actions=el('div','','widgetTools');
    actions.append(action('Duplicate',()=>insertPanelItems({duplicate:true})),action('Delete Selection',()=>deletePanelItems()));
    group.append(actions);return;
  }
  const mirror=state.patch?.mirrors?.find(m=>m.id===controlId);
  if(mirror){
    const form=el('div','','configCard');box.append(form);form.append(el('h3','Sharingan'));
    const source=selectField(form,'Routing Source');source.append(new Option('Choose a component',''));
    for(const item of [...(state.patch.mods??[]),...state.chain])source.append(new Option(nodeName(item.id,' - '),item.id));
    source.value=mirror.source;
    source.onchange=act(()=>commit(p=>{const item=panelItem(p,mirror.id);if(item)item.source=source.value;}));
    panelVisibilityField(form,mirror);
    panelItemLayout(box,mirror,'mirrors');return;
  }
  const text=state.patch?.texts?.find(item=>item.id===controlId);
  if(text){
    const form=el('div','','configCard'),label=el('label','Text','field'),field=panelTextField(text);
    form.append(el('h3',panelTextName(text)),label);label.append(field);box.append(form);
    panelColorField(form,text);panelItemLayout(box,text,'texts');
    refreshInspectorValues=()=>{
      if(document.activeElement!==field)field.value=panelItem(state.patch,text.id)?.text??'';
    };
    return;
  }
  const component=state.patch?.panelWidgets?.find(w=>w.id===controlId);
  if(component)return showPanelWidgetSettings(box,component);
  const region=state.patch?.regions?.find(r=>r.id===controlId);
  const analyzer=state.patch?.analyzers?.find(m=>m.id===controlId);
  const bank=state.patch?.controlGroups?.find(g=>g.id===controlId);
  let channelSelect;
  if(bank){
    const header=el('div','','configCard');box.append(header);
    header.append(el('h3',(bank.type==='slider'?'Slider':names[bank.type])+'-'+bank.members.length));
    const groupName=inputField(header,'Component Name','text',bank.name);
    liveField(groupName,()=>groupName.value.trim()||null,value=>editInspector(p=>{
      const g=panelItem(p,bank.id);
      if(g.name===value)return false;
      for(const id of g.members){
        const channel=panelItem(p,id),prior=channel.defaultName;
        if(prior.startsWith(g.name+' · ')){
          channel.defaultName=value+prior.slice(g.name.length);
          if(channel.name===prior)channel.name=channel.defaultName;
        }
      }
      g.name=value;
    },{field:groupName}),()=>panelItem(state.patch,bank.id).name,'Enter a name.');
    panelVisibilityField(header,bank);
    channelSelect=selectField(header,'Channel');
    for(const id of bank.members)channelSelect.add(new Option(channelCaption(bank,panelItem(state.patch,id)),id));
    if(!bank.members.includes(selectedChannelId))selectedChannelId=bank.members[0];
    channelSelect.value=selectedChannelId;channelSelect.onchange=()=>selectPanelChannel(bank.id,channelSelect.value);
  }
  const c=region??analyzer??state.patch?.controls.find(v=>v.id===(bank?selectedChannelId:controlId));if(!c){box.append(empty('settings-2','No item selected','Click a Panel item or a region title to edit it.'));return;}
  const form=el('div','','configCard');box.append(form);form.append(el('h3',bank?'Channel Parameters':region?'Region':analyzer?analyzerTypes[c.kind].name:c.type==='vector'?'Vector-'+c.vectorMode.toUpperCase():names[c.type]));
  const name=inputField(form,'Name','text',c.name);
  if(!region&&!bank)panelVisibilityField(form,c);
  if(c.type==='button'&&c.buttonMode!=='trigger')panelVisibilityField(form,c,'showValue');
  const model=()=>panelItem(state.patch,c.id);
  let auto;
  liveField(name,()=>name.value.trim()||null,value=>{
    if(auto)auto.checked=false;
    return editInspector(p=>{
      const item=panelItem(p,c.id);
      if(item.name===value&&!item.autoName)return false;
      item.name=value;if(auto)item.autoName=false;
    },{field:name});
  },()=>model().name,'Enter a name.');
  refreshInspectorValues=()=>{
    const item=model();if(!item)return;
    if(document.activeElement!==name)name.value=item.name;
    if(auto && document.activeElement!==name)auto.checked=item.autoName;
    if(channelSelect){
      const group=panelItem(state.patch,bank.id);
      for(const option of channelSelect.options)option.text=channelCaption(group,panelItem(state.patch,option.value));
    }
  };
  if(region||analyzer){
    if(analyzer){
      audioSourceField(form,'Audio Source','source',p=>panelItem(p,c.id))();
      form.append(el('p',analyzerTypes[c.kind].description,'meta'));
      if(c.kind==='loudness'){
        const rows=el('fieldset','','meterRows');
        rows.append(el('legend','Visible Readings'));form.append(rows);
        for(const [,label,title] of loudnessRows){
          const key='show'+label,option=el('label','','autoName'),check=el('input');
          check.type='checkbox';check.checked=c[key]!==false;
          option.append(check,el('span',label+' · '+title));rows.append(option);
          check.onchange=act(async()=>{
            const checked=check.checked;
            try{await editInspector(p=>{panelItem(p,c.id)[key]=checked;},{field:check});}
            catch(error){if(check.isConnected&&check.checked===checked)check.checked=model()[key]!==false;throw error;}
          });
          bindParameterReset(check,()=>{if(!check.checked){check.checked=true;return check.onchange();}});
        }
      }
    }
    panelColorField(form,c);
    panelItemLayout(box,c,region?'regions':'analyzers');
    return;
  }
  if(c.type==='vector'){
    const syncName=refreshInspectorValues;
    const fields=vectorFields(form,model,(x,y)=>setLive(model(),x,()=>panelRenderer?.update(),y));
    refreshInspectorValues=()=>{syncName();const item=model();if(item)fields(item.value,item.y);};
    panelColorField(form,c);
    const layout=panelItemLayout(box,c,'controls'),mappings=el('div','','configCard panelMappings');
    box.insertBefore(mappings,layout);await editPanelMappings(mappings,c,rev);return;
  }
  const naming=el('label','','autoName');auto=el('input');auto.type='checkbox';auto.checked=!!c.autoName;
  naming.append(auto,el('span','Use Mapped Parameter Name'));form.append(naming);
  auto.onchange=act(()=>{const checked=auto.checked;return editInspector(p=>{panelItem(p,c.id).autoName=checked;});});
  const isBipolar=item=>item.bipolar??(item.min<0);
  const polarity=c.type==='slider'||c.type==='knob'?selectField(form,'Polarity'):null;
  const refreshRange=c.type==='knob'?null:controlValueFields(form,c,model,isBipolar);
  let refreshMappingScale;
  if(polarity){
    polarity.add(new Option('Unipolar','unipolar'));
    polarity.add(new Option('Bipolar','bipolar'));
    polarity.value=isBipolar(c)?'bipolar':'unipolar';
    polarity.title='Change the percentage scale while keeping the current position.';
    polarity.onchange=act(async()=>{
      const bipolar=polarity.value==='bipolar';
      try{
        await editInspector(p=>{
          const item=panelItem(p,c.id);
          if(!item||isBipolar(item)===bipolar)return false;
          const convert=v=>bipolar?2*v-100:(v+100)/2;
          let low=convert(item.min),high=convert(item.max);
          // A very narrow legacy range can map both endpoints to the same number.
          if(low>=high){low=bipolar?-100:0;high=100;}
          const position=(item.value-item.min)/(item.max-item.min);
          Object.assign(item,{bipolar,min:low,max:high,value:bounded(low+position*(high-low),low,high)});
        },{control:c.id,field:polarity});
      }finally{
        const item=polarity.isConnected&&model();
        if(item){
          polarity.value=isBipolar(item)?'bipolar':'unipolar';
          refreshRange?.(item);
          refreshMappingScale?.();
        }
      }
    });
    bindOptionReset(polarity,'unipolar');
  }
  panelColorField(form,c);
  const layout=panelItemLayout(box,bank??c,bank?'controlGroups':'controls');
  const mappings=el('div','','configCard panelMappings');box.insertBefore(mappings,layout);
  refreshMappingScale=await editPanelMappings(mappings,c,rev);
}
function controlValueFields(form,c,model,isBipolar){
  const group=el('div','','pair');form.append(group);
  const endpoints=c.type!=='button'?['Minimum','Maximum']:c.buttonMode==='trigger'?['Released Value','Pressed Value']:['Off Value','On Value'];
  const min=inputField(group,endpoints[0]+' (%)','number',currentText(c.min)),max=inputField(group,endpoints[1]+' (%)','number',currentText(c.max));
  const button=c.type==='button';
  const current=!button?inputField(form,'Current Value (%)','number','')
    :c.buttonMode==='trigger'?null:selectField(form,'Current Value');
  if(current){
    current.id='editValue';
    if(button){
      current.add(new Option('Off','off'));current.add(new Option('On','on'));
      current.onchange=act(()=>{
        const on=current.value==='on';
        return editInspector(p=>{
          const item=panelItem(p,c.id);
          item.value=on?item.max:item.min;
        },{control:c.id,field:current});
      });
      bindOptionReset(current,'off');
    }
    showCurrent(current,c.value,c);
  }
  const range={min:c.min,max:c.max};
  const floor=()=>isBipolar(model()??c)?-100:0;
  function syncLimits(){
    min.min=floor();min.max=(Math.ceil(range.max*10)-1)/10;
    max.min=(Math.floor(range.min*10)+1)/10;max.max=100;
    if(!button){current.min=range.min;current.max=range.max;}
  }
  function refresh(item){
    range.min=item.min;range.max=item.max;syncLimits();
    min.value=currentText(item.min);max.value=currentText(item.max);showCurrent(current,item.value,item);
  }
  syncLimits();
  for(const [field,key] of [[min,'min'],[max,'max']]){
    let entry={};
    field.addEventListener('focus',()=>{entry={};});
    liveField(field,()=>{
      const v=field.valueAsNumber;
      return Number.isFinite(v)?bounded(roundTenth(v),Number(field.min),Number(field.max)):null;
    },value=>{
      range[key]=value;syncLimits();
      const lo=range.min,hi=range.max,session=entry;
      return editInspector(p=>{
        const item=panelItem(p,c.id);
        if(item.min===lo&&item.max===hi)return false;
        // Intermediate digits must not permanently clamp the starting value.
        const original=session.original??={value:item.value,on:item.type==='button'&&item.buttonMode!=='trigger'&&item.value===item.max};
        const value=item.type==='button'?(original.on?hi:lo):bounded(original.value,lo,hi);
        Object.assign(item,{min:lo,max:hi,value});
      },{control:c.id,field});
    },()=>currentText(model()[key]),'Enter a valid percentage.',{defaultValue:()=>bounded(key==='min'?floor():100,Number(field.min),Number(field.max)),range:()=>({
      value:range[key],step:1,min:Number(field.min),max:Number(field.max)
    })});
  }
  if(!button)liveField(current,()=>{
    const v=current.valueAsNumber,lo=range.min,hi=range.max;
    return Number.isFinite(v)?bounded(roundTenth(v),lo,hi):null;
  },value=>editInspector(p=>{
    const item=panelItem(p,c.id);
    if(item.value===value)return false;
    item.value=value;
  },{control:c.id,field:current}),()=>currentText(model().value),'Enter a value within the control range.',{
    defaultValue:()=>panelDefaultValue(model()),range:()=>({...range,value:model().value,step:0})
  });
  return refresh;
}
function panelItemLayout(box,c,collection){
  const layout=panelLayoutFields(box,c),items=state.patch[collection],order=items.findIndex(x=>x.id===c.id);
  const tools=el('div','','widgetTools');layout.append(tools);
  for(const [label,iconName,delta] of [['Bring Forward','arrow-up',1],['Send Backward','arrow-down',-1]]){
    const b=button(label,iconName,()=>commit(p=>{
      const peers=p[collection],i=peers.findIndex(x=>x.id===c.id);
      if(i>=0&&i+delta>=0&&i+delta<peers.length)[peers[i],peers[i+delta]]=[peers[i+delta],peers[i]];
    }));
    b.disabled=order+delta<0||order+delta>=items.length;tools.append(b);
  }
  const region=collection==='regions';
  tools.append(button(region?'Remove Region':collection==='texts'?'Remove Text':collection==='analyzers'?'Remove Analyzer':'Remove Control','trash-2',()=>deletePanelItems([c.id])));
  return layout;
}
async function editPanelMappings(mappings,c,rev){
  const header=el('div','','mappingHeading'),count=el('small','Targets: '+c.maps.length);mappings.append(header);
  header.append(el('h3','Parameter Mapping'),count);
  const destinations=[...state.chain,...(state.patch.mods??[])];
  if(!destinations.length){mappings.append(el('p','Add an effect or built-in module to select a target parameter.','meta'));return;}
  const editor=el('div','','mappingEditor'),add=action('Add Target',()=>switchEditor(null));
  mappings.append(add,editor);
  const heading=el('h4');editor.append(heading);
  const source=c.type==='vector'?selectField(editor,'Vector Output'):null;
  if(source)vectorChannels(c).forEach((label,i)=>source.add(new Option(label,i)));
  const nodes=selectField(editor,'Target Node'),search=inputField(editor,'Search parameters','search',''),params=selectField(editor,'Target Parameter');
  for(const n of destinations)nodes.add(new Option(nodeName(n.id),n.id));
  const knob=c.type==='knob';
  const floor=()=>{const item=panelItem(state.patch,c.id);return (item.bipolar??(item.min<0))?-100:0;};
  const percent=n=>floor()+n*(100-floor());
  const pendingLimits=knob?el('div','','pair'):null;
  if(knob)editor.append(pendingLimits);
  const ends=el('div','','pair');editor.append(ends);
  const low=inputField(ends,'Start (%)','number',0),high=inputField(ends,'End (%)','number',100);
  for(const field of [low,high]){field.min=0;field.max=100;}
  const maps=()=>panelItem(state.patch,c.id).maps;
  const same=(m,node,key)=>m?.node===node&&m.key===key;
  let editing,loadTicket=0,parameters=[];
  function renderRows(){
    for(const row of mappings.querySelectorAll('.mapRow'))row.remove();
    count.textContent='Targets: '+maps().length;
    for(const m of maps()){
      const row=el('div','','mapRow'),desc=el('div');
      const name=(source?vectorChannels(c)[m.output]+' → ':'')+(m.label||m.key);
      const detail=el('small',nodeName(m.node));
      desc.append(el('strong',name),detail);
      if(!knob)desc.append(el('small',outputText(m)));
      const edit=action('Edit',()=>switchEditor(m));edit.title='Edit '+nodeName(m.node)+' · '+(m.label||m.key);
      row.append(desc,edit,button('Remove Mapping','trash-2',()=>commit(p=>{
        const item=panelItem(p,c.id);item.maps=item.maps.filter(x=>!same(x,m.node,m.key));
      })));
      if(knob){
        row.classList.add('knobMapping');
        const limits=el('div','','pair');
        row.append(limits);
        limits.setAttribute('role','group');
        limits.setAttribute('aria-label',nodeName(m.node)+' · '+name);
        const updateDetail=map=>{
          const {start,end}=rangeOf(map);
          detail.textContent=nodeName(map.node)+(start===0&&end===1?'':' · '+outputText(map));
        };
        updateDetail(m);
        bindLimits(limits,{...rangeOf(m)},(key,value,field)=>editInspector(p=>{
          const target=panelItem(p,c.id).maps.find(item=>same(item,m.node,m.key));
          if(!target)return false;
          applyRange(target,{...rangeOf(target),[key]:value});
        },{control:c.id,field,applied:()=>{
          const target=maps().find(item=>same(item,m.node,m.key));
          if(target)updateDetail(target);
        }}));
      }
      mappings.insertBefore(row,add);
    }
  }
  function outputText(m){return currentText(100*m.low)+'% → '+currentText(100*m.high)+'%';}
  function rangeOf(m){
    return m?.knobRange??{min:0,max:1,start:m?.low??0,end:m?.high??1};
  }
  function applyRange(mapping,{min,max,start,end}){
    // Keep effective endpoints readable by existing engines, automation and older editors.
    mapping.low=min===0?start:start+min*(end-start);
    mapping.high=max===1?end:start+max*(end-start);
    if(min===0&&max===1)delete mapping.knobRange;
    else mapping.knobRange={min,max,start,end};
  }
  function writeMapping(endpoint){
    const node=nodes.value,key=params.value,label=params.selectedOptions[0]?.text;
    if(!key)return;
    const session=editing,{start,end}=session;
    const mapping={node,key,label,low:start,high:end,...(source?{output:Number(source.value)}:{})};
    // Only explicit range edits should drive the targets. Connecting preserves their values.
    const changedControl=endpoint?c.id:'';
    return editInspector(p=>{
      const targets=panelItem(p,c.id).maps,original=session.target;
      const index=original?targets.findIndex(m=>same(m,original.node,original.key)):-1;
      if(original&&index<0)throw Error('This mapping has been removed.');
      if(targets.some((m,i)=>i!==index&&same(m,node,key)))throw Error('This parameter is already mapped to the control.');
      if(knob)applyRange(mapping,{...(index<0?session:rangeOf(targets[index])),start,end});
      if(index<0)targets.push(mapping);else targets[index]=mapping;
    },{control:changedControl,field:session.fields[endpoint],applied:()=>{
      session.target=mapping;
      if(rev!==paramsRevision||!editor.isConnected)return;
      renderRows();
      if(editing===session){
        heading.textContent='Edit Target';add.hidden=false;
        if(knob)pendingLimits.replaceChildren();
      }
    }});
  }
  function filter(preferred){
    const term=search.value.trim().toLowerCase(),options=[];
    for(const param of parameters){
      // Keep the existing key for range edits without offering it as a new target.
      if(param.globalBypass||param.legacy){
        if(preferred===param.key&&same(editing.target,nodes.value,param.key)){
          const current=new Option(param.name,param.key);
          current.hidden=true;options.push(current);
        }
        continue;
      }
      const used=!same(editing.target,nodes.value,param.key)&&maps().some(m=>same(m,nodes.value,param.key));
      if(!used&&param.name.toLowerCase().includes(term))options.push(new Option(param.name,param.key));
    }
    const prompt=options.length?'Select a target parameter…':term?'No matching parameters':'No available parameters';
    params.replaceChildren(selectPrompt(prompt),...options);params.disabled=!options.length;
    params.value=options.some(o=>o.value===preferred)?preferred:'';
  }
  async function loadParams(preferred){
    const ticket=++loadTicket,node=nodes.value;parameters=[];params.replaceChildren(selectPrompt('Loading parameters…'));params.disabled=true;search.value='';
    const result=await destinationParameters(node);
    if(rev!==paramsRevision||ticket!==loadTicket||!editor.isConnected)return;
    parameters=result;filter(preferred);
  }
  async function openEditor(mapping){
    editing={target:mapping,...rangeOf(mapping),fields:{start:{},end:{}}};
    editor.hidden=false;add.hidden=!mapping;
    if(knob)showPendingLimits();
    if(source)source.value=String(mapping?.output??0);
    nodes.value=mapping?.node??(destinations.find(d=>!maps().some(m=>m.node===d.id))??destinations[0]).id;
    heading.textContent=mapping?'Edit Target':'Add Target';
    low.value=currentText(editing.start*100);high.value=currentText(editing.end*100);
    await loadParams(mapping?.key);
  }
  async function switchEditor(mapping){
    await edits;
    if(rev!==paramsRevision||!editor.isConnected)return;
    const current=mapping&&maps().find(m=>same(m,mapping.node,mapping.key));
    if(!mapping||current)await openEditor(current);
  }
  function showPendingLimits(){
    pendingLimits.replaceChildren();
    if(editing&&!editing.target)bindLimits(pendingLimits,editing,()=>{});
  }
  function bindLimits(limits,range,write){
    const min=inputField(limits,'Min (%)','number',0),max=inputField(limits,'Max (%)','number',100);
    limits.title='Limit the knob output before applying Start and End.';
    function sync(){
      min.min=floor();max.max=100;
      // A bipolar tenth can become half a tenth on the unipolar scale.
      min.max=(Math.ceil(Math.round(percent(range.max)*20)/2)-1)/10;
      max.min=(Math.floor(Math.round(percent(range.min)*20)/2)+1)/10;
    }
    sync();
    for(const [field,key] of [[min,'min'],[max,'max']]){
      const display=()=>currentText(percent(range[key]));
      field.value=display();
      liveField(field,()=>decimalValue(field),value=>{
        range[key]=(value-floor())/(100-floor());
        sync();
        return write(key,range[key],field);
      },display,'Min must be below Max.',{
        defaultValue:()=>key==='min'?floor():100,
        range:()=>({min:Number(field.min),max:Number(field.max),step:1,value:percent(range[key])})
      });
    }
  }
  for(const [field,key] of [[low,'start'],[high,'end']]){
    liveField(field,()=>decimalValue(field),percent=>{
      editing[key]=percent/100;return writeMapping(key);
    },()=>currentText(editing[key]*100),'Mapping range must be between 0% and 100%.',{defaultValue:key==='start'?0:100});
  }
  search.oninput=()=>filter(params.value);
  nodes.onchange=act(()=>loadParams(editing.target?.node===nodes.value?editing.target.key:undefined));
  params.onchange=act(()=>writeMapping());
  if(source)source.onchange=params.onchange;
  renderRows();
  if(c.maps.length)editor.hidden=true;else await openEditor(null);
  if(knob)return ()=>{renderRows();showPendingLimits();};
}
