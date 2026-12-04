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
function commit(change,changedId='',onApplied,inspectorEdit) {
  const group=historyGroup();
  releaseSurfaceTriggers();
  return queueGraphEdit(async session=>{
    const next=sharinganRuntime?await request('patch'):structuredClone(state.patch);
    if(change(next)===false)return;
    const performed=new Map();liveDuringEdit=performed;
    let updated;
    try{updated=await request('editPatch',{patch:next,changed:changedId,historyGroup:group});}
    finally{liveDuringEdit=null;}
    if(state!==session)return;
    for(const [id,value] of performed){
      const c=updated.controls.find(item=>item.id===id);
      if(c?.type==='vector'&&typeof value==='object')updateLocalControl(updated,c,value.x,null,value.y);
      else if(c&&value>=c.min&&value<=c.max&&(c.type!=='button'||value===c.min||value===c.max))
        updateLocalControl(updated,c,value);
    }
    state.patch=updated;onApplied?.();
    if(sharinganRuntime){runtimeMirrors?.update();return;}
    modified();notice();renderPatch();
    if(changedId)mapRenderer?.pulseControl(changedId);
    if(inspectorEdit)refreshInspectorValues?.();else await paintInspector();
  },inspectorEdit?.field);
}
function editInspector(change,{control='',applied,field}={}) {
  return commit(change,control,applied,{field});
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
let resetPointer=null;
document.addEventListener('pointerdown',e=>{
  if(!e.isPrimary)return;
  resetPointer=null;
  if(e.button!==0||!e.ctrlKey||e.shiftKey||e.altKey||e.metaKey)return;
  const control=e.composedPath().find(target=>parameterResets.has(target))??e.target.closest?.('label')?.control;
  if(!parameterResets.has(control)||control.disabled||control.readOnly)return;
  resetPointer=e.pointerId;
  e.preventDefault();e.stopImmediatePropagation();
  control.focus?.({preventScroll:true});
  act(parameterResets.get(control))();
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
  initCanvasSplit();
  $('unlink').onclick=act(disconnect);
  initControlShelf();
  initGraphCommands();
  initPanelCommands();
  initNodeEditors();
}
function updateWireHint() {
  $('mapTools').hidden=!sourcePort&&!selectedWire&&nodeSelection.size<2;
  $('wireHint').textContent=sourcePort?(sourceKind==='control'?'Select a target node':sourceKind==='gate'?'Select a Gate / Reset input':'Select a target input')+' · Esc 取消':selectedWire?ioWireName(selectedWire):nodeSelection.size>1?'已选 '+nodeSelection.size+' 个节点':'';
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
  if(selectedWire.type==='control'||selectedWire.type==='analysis'){showIoWire(box,selectedWire);return;}
  if(selectedWire.type && selectedWire.type!=='midi'){showModWire(box,selectedWire);return;}
  const head=el('div','','paramHead');head.append(el('h3',selectedWire.type==='midi'?'MIDI Connection':'Audio Connection'),el('p',ioWireName(selectedWire)),action('Disconnect',disconnect));box.append(head);
}
function activateView(mode) {
  if(mode===view||!state.patch)return;
  view=mode;clearWireSource();closeGraphMenu();notice();
  if(dualView){updateWorkspaceChrome();updateWireHint();}
  else renderPatch();
  return renderParams();
}
function updateGridSnapButton() {
  const button=$('gridSnap'),map=view==='map';
  const label=(map?'Routing':'应用面板')+' 网格吸附';
  button.setAttribute('aria-controls',map?'chain':'surfaceCanvas');
  button.setAttribute('aria-label',label);
  button.setAttribute('aria-pressed',String(snapGrid[view]));
  button.title=label+' · '+gridStep+' px';
}
function updateWorkspaceChrome() {
  for(const mode of ['map','panel']){
    const active=mode===view;
    $(mode+'Tab').setAttribute('aria-pressed',String(active));
    $(mode+'Pane').classList.toggle('isActive',active);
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
  $('panelTab').title='Panel · '+visiblePanelControls(state.patch).length+' 个控件'+(meters?' · Analyzers: '+meters:'')+(nregions?' · '+nregions+' 个区域':'')+(texts?' · '+texts+' 项文字':'');
  const area=$(view+'Pane').querySelector('.canvasArea');
  if($('notice').parentElement!==area)area.append($('notice'));
}
function renderPatch() {
  if(!state.patch)return;
  if(armedChannel&&!controlOutput(armedChannel))clearWireSource();
  if(graphMenu?.matches('.parameterMenu')){
    const {channel,modSource,node}=graphMenu.dataset;
    if(!(modSource?modById(modSource):controlOutput(channel))||!targetForControl(node))closeGraphMenu();
  }
  const showMap=dualView||view==='map',showPanel=dualView||view==='panel';
  const mapBox=$('chain'),panelBox=$('surfaceCanvas'),deck=$('canvasDeck');
  const layoutChanged=deck.classList.contains('dual')!==dualView;
  if(mapRenderer&&(layoutChanged||!showMap))mapRenderer.viewport.capture();
  if(mapRenderer&&!showMap){releaseSurfaceTriggers();mapRenderer.viewport.destroy();mapRenderer=null;}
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
function curve(x,y,u,v,bend=0) { const d=Math.max(36,Math.abs(u-x)*.46);return 'M '+x+' '+y+' C '+(x+d)+' '+(y+bend)+', '+(u-d)+' '+(v+bend)+', '+u+' '+v; }
function createMap(box) {
  const frame=el('div','','graphFrame'),world=el('div','','graphWorld');
  const wires=document.createElementNS(svgNS,'svg');wires.classList.add('wires');world.append(wires);
  const nodes=new Map(),cables=new Map(),positionDrafts=new Map();
  const viewport=createCanvasViewport(box,'map',frame,world,()=>{
    let left=0,top=0,right=0,bottom=0;
    for(const n of nodes.values()){
      left=Math.min(left,n.offsetLeft);top=Math.min(top,n.offsetTop);
      right=Math.max(right,n.offsetLeft+n.offsetWidth);bottom=Math.max(bottom,n.offsetTop+n.offsetHeight);
    }
    return {left,top,right,bottom};
  });
  function anchor(id,side,kind='audio',channel){
    const n=nodes.get(id),p=n.querySelector('.'+side+'[data-port="'+kind+'"]'+(channel?'[data-channel="'+CSS.escape(channel)+'"]':''));
    let x=p.offsetWidth/2,y=p.offsetHeight/2;
    for(let e=p;e&&e!==n;e=e.offsetParent){x+=e.offsetLeft;y+=e.offsetTop;}
    return [n.offsetLeft+n.clientLeft+x,n.offsetTop+n.clientTop+y];
  }
  function redraw(moved) {
    scheduleCanvasEditors();
    for(const {from,to,line,hit,flow} of cables.values()) {
      if(moved&&!moved.has(from)&&!moved.has(to))continue;
      const edge=hit.graphLink;
      const d=curve(...anchor(from,'output',edge.out??'audio',edge.type==='control'?edge.channel:edge.fromPort),...anchor(to,'input',edge.input??'audio',edge.type==='analysis'?edge.channel:null),edge.bend??0);
      if(line.getAttribute('d')!==d){line.setAttribute('d',d);flow.setAttribute('d',d);hit.setAttribute('d',d);hit.graphPath=new Path2D(d);}
      line.classList.toggle('selected',!!selectedWire&&edgeKey(selectedWire)===edgeKey(edge));
    }
  }
  function syncCables() {
    const keep=new Set();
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
      const hit=cables.get(key).hit;hit.graphLink=link;
      hit.setAttribute('aria-label',signalNames[hit.dataset.signal]+' · '+ioWireName(link));
      if(selectedWire&&edgeKey(selectedWire)===key)selectedWire=link;
    }
    for(const [key,cable] of cables)if(!keep.has(key)){cable.line.remove();cable.hit.remove();cable.flow.remove();cables.delete(key);}
    if(selectedWire&&!keep.has(edgeKey(selectedWire)))selectedWire=null;
  }
  async function connect(from,to,out,input,channel,fromPort){
    clearWireSource();selectedWire=null;updateWireHint();
    if(out==='audio'&&input==='audio')await commit(p=>p.links.push(fromPort?{from,to,fromPort}:{from,to}));
    else if(out==='midi'&&input==='midi')await commit(p=>(p.midiLinks??=[]).push({from,to}));
    else if(out==='audio'&&input==='analysis')await commit(p=>{const m=p.analyzers?.find(m=>m.id===channel);if(m)setAudioSource(m,'source',from,fromPort);});
    else await connectModPorts(from,to,out,input,fromPort);
  }
  function port(id,side,kind='audio',channel=null){
    const p=el('button','','port '+side);p.dataset.id=id;p.dataset.port=kind;p.dataset.signal=portSignal[kind];
    if(channel)p.dataset.channel=channel;
    let dragged=false;
    function compatible(other){
      if(!other||other.dataset.id===id||other.classList.contains(side))return false;
      const output=side==='output'?p:other,input=side==='input'?p:other;
      if(output.dataset.signal!==input.dataset.signal)return false;
      if(input.dataset.port==='reset' && modById(input.dataset.id)?.kind==='textModulator')return modById(output.dataset.id)?.kind==='trigger';
      const from=output.dataset.id,to=input.dataset.id;
      if(output.dataset.port==='audio'&&input.dataset.port==='audio')return !state.patch.links.some(r=>r.from===from&&r.to===to&&(r.fromPort??0)===Number(output.dataset.channel??0));
      if(output.dataset.port==='midi')return !(state.patch.midiLinks??[]).some(r=>r.from===from&&r.to===to);
      const fixed=input.dataset.port==='target'&&inputMapping(modById(to)?.kind);
      if(output.dataset.port==='value'&&fixed)return !(state.patch.modRoutes??[]).some(r=>r.from===from&&r.to===to&&r.key===fixed.key);
      return true;
    }
    async function join(output,input,x,y){
      const from=output.dataset.id,to=input.dataset.id,kind=output.dataset.port;
      if(kind==='control')return chooseMappedParameter(output.dataset.channel,to,x,y);
      if(kind==='value'){
        const target=input.dataset.port==='target'&&inputMapping(modById(to)?.kind);
        if(target)return editInspector(model=>{
          let routes=model.modRoutes??=[];
          if(routes.some(r=>r.from===from&&r.to===to&&r.key===target.key))return false;
          if(target.key==='input')routes=model.modRoutes=routes.filter(r=>r.to!==to || r.key!==target.key);
          routes.push({from,to,...target,depth:1});
        });
        return chooseMappedParameter(null,to,x,y,from);
      }
      return connect(from,to,kind,input.dataset.port,input.dataset.channel,Number(output.dataset.channel??0));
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
            if(edge.type==='control'||edge.type==='analysis')continue;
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
        const at=worldPoint(world,move),fixed=anchor(id,side,kind,channel);
        const free=hovered?anchor(hovered.dataset.id,opposite,hovered.dataset.port,hovered.dataset.channel):[at.x,at.y];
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
      if(hasAudioPorts(mod.kind)){
        if(modKinds[mod.kind].sampler)node.append(port(id,'input','midi'),port(id,'input','reset'));
        else node.append(port(id,'input','audio'));
        if(!modKinds[mod.kind].split)node.append(port(id,'output','audio'));
      }
      if(mod.kind==='trigger')node.append(port(id,'output','gate'));
      else if(!modKinds[mod.kind].audio)node.append(port(id,'output','value'),port(id,'input',inputMapping(mod.kind)?'target':modKinds[mod.kind].audioTap?'tap':'reset'));
      node.classList.toggle('shaperNode',shaperIds.includes(mod.kind));
      if(mod.kind==='follower')node.append(port(id,'output','gate'));
      const fixed=inputMapping(mod.kind);
      if(mod.kind==='gain')node.append(port(id,'input','target'));
      if((!modKinds[mod.kind].audio||modKinds[mod.kind].sampler)&&builtinControlCatalog[mod.kind])node.append(port(id,'input',fixed?'parameter':'target'));
      if(fixed)node.querySelector('[data-port=target]').dataset.label=fixed.label;
      node.modPanel=createModPanel(mod,port);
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
      node.append(bypassButton(id,mod?.bypass));
      if(!mod||builtinControlCatalog[mod.kind]){node.classList.add('mappable');node.append(port(id,'input','mapping'));}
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
    }finally{node.remove();}
  }
  function update(cameraCaptured=false){
    if(!cameraCaptured)viewport.capture();
    const ids=['IN',...state.chain.map(s=>s.id),'OUT',...(state.patch.mods??[]).map(m=>m.id),systemId('controller'),systemId('analyzer')],keep=new Set(ids);
    for(const [id,node] of nodes)if(!keep.has(id)){
      node.remove();nodes.delete(id);positionDrafts.delete(id);editorFrames.delete(id);prewarmed.delete(id);frameCapture.delete(id);
      panelViewExceptions.delete(id);
    }
    world.classList.toggle('withEditors',hasExpandedEditors());
    let autoX=136;
    ids.forEach((id,i)=>{
      const endpoint=id==='IN'||id==='OUT',slot=state.chain[i-1],mod=modById(id),system=systemKind(id);
      let node=nodes.get(id);
      if(node&&(node.dataset.system??null)!==system){node.remove();nodes.delete(id);positionDrafts.delete(id);node=null;}
      if(!node){
        node=createNode(id,endpoint,mod,system);
        world.insertBefore(node,nodes.get('OUT')??null);nodes.set(id,node);
      }
      if(system)updateSystemNode(node,system,port);
      else if(!endpoint){
        const bypassed=!!(mod??slot).bypass;
        node.classList.toggle('bypassed',bypassed);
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
        p.title=title.title+' · '+portNames[p.dataset.port]+' '+side+(p.dataset.label?' · '+p.dataset.label:'');p.setAttribute('aria-label',p.title);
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
    if(currentCables)for(const cable of cables.values()){
      const edge=cable.hit.graphLink,source=status?.levels?.[edge.from],ports=status?.ports?.[edge.from];
      let active=false;
      switch(edge.type){
        case 'control':break;
        case 'midi':active=ports?.midi;break;
        case 'gate':active=source?.gatePulse;break;
        case 'mod':active=source?.signal && edge.depth!==0 && !bypass.has(edge.to);break;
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
  return {viewport,update,redraw,measureMod,pointSettings:id=>nodes.get(id)?.modPanel?.pointSettings,
    triggerSettings:id=>nodes.get(id)?.modPanel?.triggerSettings,
    hasSignals:()=>cables.size>0||state.patch.mods?.length>0,showActivity,clearActivity,pulseControl,updateTrace(mod){
    nodes.get(mod.id)?.modPanel?.update(mod);
  }};
}
function showCurrent(input,value) {
  input.value=currentText(value);
}
function updateLocalControl(patch,c,value,graph,y){
  c.value=value;if(c.type==='vector')c.y=y;
  const updated=new Set();
  for(const map of c.maps){
    const mod=modById(map.node,patch);
    if(!mod)continue;
    const spec=builtinParameters(mod).find(p=>p.key===map.key);if(!spec)continue;
    const t=c.type==='vector'?vectorWeight(c,map.output):(value-c.min)/(c.max-c.min);
    const n=bounded(map.low+t*(map.high-map.low),0,1),{min,max,scale,element}=spec;
    const offset=min===0?1:0;
    let v=scale==='log'||scale==='cut'?bounded((min+offset)*Math.pow((max+offset)/(min+offset),n)-offset,min,max):min+n*(max-min);
    if(scale==='cut'){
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
    group.append(el('h3','已选 '+panelSelection.size+' 项'),el('p',panelCountText(),'meta'));
    const actions=el('div','','widgetTools');
    actions.append(action('就地复制',()=>insertPanelItems({duplicate:true})),action('删除所选',()=>deletePanelItems()));
    group.append(actions);return;
  }
  const mirror=state.patch?.mirrors?.find(m=>m.id===controlId);
  if(mirror){
    const form=el('div','','configCard');box.append(form);form.append(el('h3','Sharingan'));
    const source=selectField(form,'Routing Source');source.append(new Option('选择组件',''));
    for(const item of [...(state.patch.mods??[]),...state.chain])source.append(new Option(nodeName(item.id,' - '),item.id));
    source.value=mirror.source;
    source.onchange=act(()=>commit(p=>{const item=panelItem(p,mirror.id);if(item)item.source=source.value;}));
    panelItemLayout(box,mirror,'mirrors');return;
  }
  const text=state.patch?.texts?.find(item=>item.id===controlId);
  if(text){
    const form=el('div','','configCard'),label=el('label','文字','field'),field=panelTextField(text);
    form.append(el('h3',panelTextName(text)),label);label.append(field);box.append(form);
    panelColorField(form,text);panelItemLayout(box,text,'texts');
    refreshInspectorValues=()=>{
      if(document.activeElement!==field)field.value=panelItem(state.patch,text.id)?.text??'';
    };
    return;
  }
  const region=state.patch?.regions?.find(r=>r.id===controlId);
  const analyzer=state.patch?.analyzers?.find(m=>m.id===controlId);
  const bank=state.patch?.controlGroups?.find(g=>g.id===controlId);
  let channelSelect;
  if(bank){
    const header=el('div','','configCard');box.append(header);
    header.append(el('h3',(bank.type==='slider'?'Slider':names[bank.type])+'-'+bank.members.length));
    const groupName=inputField(header,'组件名称','text',bank.name);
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
    },{field:groupName}),()=>panelItem(state.patch,bank.id).name,'名称不能为空。');
    channelSelect=selectField(header,'Channel');
    for(const id of bank.members)channelSelect.add(new Option(channelCaption(bank,panelItem(state.patch,id)),id));
    if(!bank.members.includes(selectedChannelId))selectedChannelId=bank.members[0];
    channelSelect.value=selectedChannelId;channelSelect.onchange=()=>selectPanelChannel(bank.id,channelSelect.value);
  }
  const c=region??analyzer??state.patch?.controls.find(v=>v.id===(bank?selectedChannelId:controlId));if(!c){box.append(empty('settings-2','未选择控件','点击面板上的控件或区域标题以编辑。'));return;}
  const form=el('div','','configCard');box.append(form);form.append(el('h3',bank?'Channel Parameters':region?'区域':analyzer?analyzerTypes[c.kind].name:c.type==='vector'?'Vector-'+c.vectorMode.toUpperCase():names[c.type]));
  const name=inputField(form,'名称','text',c.name);
  const model=()=>panelItem(state.patch,c.id);
  let auto;
  liveField(name,()=>name.value.trim()||null,value=>{
    if(auto)auto.checked=false;
    return editInspector(p=>{
      const item=panelItem(p,c.id);
      if(item.name===value&&!item.autoName)return false;
      item.name=value;if(auto)item.autoName=false;
    },{field:name});
  },()=>model().name,'名称不能为空。');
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
  const group=el('div','','pair');form.append(group);
  const endpoints=c.type!=='button'?['Minimum','Maximum']:c.buttonMode==='trigger'?['Released Value','Pressed Value']:['Off Value','On Value'];
  const min=inputField(group,endpoints[0]+' (%)','number',currentText(c.min)),max=inputField(group,endpoints[1]+' (%)','number',currentText(c.max));
  const current=inputField(form,'Current Value (%)','number','');current.id='editValue';
  current.readOnly=c.buttonMode==='trigger';
  showCurrent(current,c.value);
  const range={min:c.min,max:c.max};
  const floor=(c.bipolar??(c.min<0))?-100:0;
  function syncLimits(){
    min.min=floor;min.max=(Math.ceil(range.max*10)-1)/10;
    max.min=(Math.floor(range.min*10)+1)/10;max.max=100;
    current.min=range.min;current.max=range.max;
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
    },()=>currentText(model()[key]),'请输入有效的百分比。',{defaultValue:()=>bounded(key==='min'?floor:100,Number(field.min),Number(field.max)),range:()=>({
      value:range[key],step:1,min:Number(field.min),max:Number(field.max)
    })});
  }
  if(!current.readOnly)liveField(current,()=>{
    const v=current.valueAsNumber,lo=range.min,hi=range.max;
    if(c.type==='button')return v===lo||v===hi?v:null;
    return Number.isFinite(v)?bounded(roundTenth(v),lo,hi):null;
  },value=>editInspector(p=>{
    const item=panelItem(p,c.id);
    if(item.value===value)return false;
    item.value=value;
  },{control:c.id,field:current}),()=>currentText(model().value),c.type==='button'?'当前值须为关闭值或开启值。':'当前值须在控件范围内。',{
    defaultValue:()=>panelDefaultValue(model()),range:()=>({...range,value:model().value,step:c.type==='button'?range.max-range.min:0})
  });
  panelColorField(form,c);
  const layout=panelItemLayout(box,bank??c,bank?'controlGroups':'controls');
  const mappings=el('div','','configCard panelMappings');box.insertBefore(mappings,layout);
  await editPanelMappings(mappings,c,rev);
}
function panelItemLayout(box,c,collection){
  const layout=panelLayoutFields(box,c),items=state.patch[collection],order=items.findIndex(x=>x.id===c.id);
  const tools=el('div','','widgetTools');layout.append(tools);
  for(const [label,iconName,delta] of [['上移一层','arrow-up',1],['下移一层','arrow-down',-1]]){
    const b=button(label,iconName,()=>commit(p=>{
      const peers=p[collection],i=peers.findIndex(x=>x.id===c.id);
      if(i>=0&&i+delta>=0&&i+delta<peers.length)[peers[i],peers[i+delta]]=[peers[i+delta],peers[i]];
    }));
    b.disabled=order+delta<0||order+delta>=items.length;tools.append(b);
  }
  const region=collection==='regions';
  tools.append(button(region?'删除区域':collection==='texts'?'删除文字':collection==='analyzers'?'Remove Analyzer':'删除控件','trash-2',()=>deletePanelItems([c.id])));
  return layout;
}
async function editPanelMappings(mappings,c,rev){
  const header=el('div','','mappingHeading'),count=el('small',c.maps.length+' 个目标');mappings.append(header);
  header.append(el('h3','Parameter Mapping'),count);
  const destinations=[...state.chain,...(state.patch.mods??[]).filter(m=>builtinControlCatalog[m.kind])];
  if(!destinations.length){mappings.append(el('p','Add an effect or built-in module to select a target parameter.','meta'));return;}
  const editor=el('div','','mappingEditor'),add=action('Add Target',()=>switchEditor(null));
  mappings.append(add,editor);
  const heading=el('h4');editor.append(heading);
  const source=c.type==='vector'?selectField(editor,'Vector Output'):null;
  if(source)vectorChannels(c).forEach((label,i)=>source.add(new Option(label,i)));
  const nodes=selectField(editor,'Target Node'),search=inputField(editor,'Search parameters','search',''),params=selectField(editor,'Target Parameter');
  for(const n of destinations)nodes.add(new Option(nodeName(n.id),n.id));
  const ends=el('div','','pair');editor.append(ends);
  const low=inputField(ends,'Start (%)','number',0),high=inputField(ends,'End (%)','number',100);
  for(const field of [low,high]){field.min=0;field.max=100;}
  const maps=()=>panelItem(state.patch,c.id).maps;
  const same=(m,node,key)=>m?.node===node&&m.key===key;
  let editing,loadTicket=0,parameters=[];
  function renderRows(){
    for(const row of mappings.querySelectorAll('.mapRow'))row.remove();
    count.textContent=maps().length+' 个目标';
    for(const m of maps()){
      const row=el('div','','mapRow'),desc=el('div');
      desc.append(el('strong',(source?vectorChannels(c)[m.output]+' → ':'')+(m.label||m.key)),el('small',nodeName(m.node)),el('small',currentText(100*m.low)+'% → '+currentText(100*m.high)+'%'));
      const edit=action('编辑',()=>switchEditor(m));edit.title='编辑 '+nodeName(m.node)+' · '+(m.label||m.key);
      row.append(desc,edit,button('Remove Mapping','trash-2',()=>commit(p=>{
        const item=panelItem(p,c.id);item.maps=item.maps.filter(x=>!same(x,m.node,m.key));
      })));mappings.insertBefore(row,add);
    }
  }
  function writeMapping(endpoint){
    const node=nodes.value,key=params.value,label=params.selectedOptions[0]?.text;
    if(!key)return;
    const session=editing,mapping={node,key,label,low:session.low,high:session.high,...(source?{output:Number(source.value)}:{})};
    return editInspector(p=>{
      const targets=panelItem(p,c.id).maps,original=session.target;
      const index=original?targets.findIndex(m=>same(m,original.node,original.key)):-1;
      if(original&&index<0)throw Error('This mapping has been removed.');
      if(targets.some((m,i)=>i!==index&&same(m,node,key)))throw Error('This parameter is already mapped to the control.');
      if(index<0)targets.push(mapping);else targets[index]=mapping;
    },{control:c.id,field:session.fields[endpoint],applied:()=>{
      session.target=mapping;
      if(rev!==paramsRevision||!editor.isConnected)return;
      renderRows();
      if(editing===session){heading.textContent='Edit Target';add.hidden=false;}
    }});
  }
  function filter(preferred){
    const term=search.value.trim().toLowerCase(),options=[];
    for(const param of parameters){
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
    editing={target:mapping,low:mapping?.low??0,high:mapping?.high??1,fields:{low:{},high:{}}};editor.hidden=false;add.hidden=!mapping;
    if(source)source.value=String(mapping?.output??0);
    nodes.value=mapping?.node??(destinations.find(d=>!maps().some(m=>m.node===d.id))??destinations[0]).id;
    heading.textContent=mapping?'Edit Target':'Add Target';
    low.value=currentText(editing.low*100);high.value=currentText(editing.high*100);
    await loadParams(mapping?.key);
  }
  async function switchEditor(mapping){
    await edits;
    if(rev!==paramsRevision||!editor.isConnected)return;
    const current=mapping&&maps().find(m=>same(m,mapping.node,mapping.key));
    if(!mapping||current)await openEditor(current);
  }
  for(const [field,key] of [[low,'low'],[high,'high']]){
    liveField(field,()=>decimalValue(field),percent=>{
      editing[key]=percent/100;return writeMapping(key);
    },()=>currentText(editing[key]*100),'Mapping range must be between 0% and 100%.',{defaultValue:key==='low'?0:100});
  }
  search.oninput=()=>filter(params.value);
  nodes.onchange=act(()=>loadParams(editing.target?.node===nodes.value?editing.target.key:undefined));
  params.onchange=act(()=>writeMapping());
  if(source)source.onchange=params.onchange;
  renderRows();
  if(c.maps.length)editor.hidden=true;else await openEditor(null);
}
