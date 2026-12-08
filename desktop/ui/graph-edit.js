'use strict';

const moduleDragType='application/x-snapshot-studio-module';
const nodePositionLimit=65536;
const camera=canvasViews.map;
let nodeSelection=new Set(), graphMenu=null, copiedLayout=null;
let nodeSelectionRevision=0;

function constrainedPixel(value,low,high,step){
  const first=Math.ceil(low/step)*step,last=Math.floor(high/step)*step;
  // A selection spanning the canvas can leave no grid intersection in its legal range.
  if(first>last)return bounded(value,low,high);
  return bounded(roundToStep(value,step),first,last);
}
function nodePixel(value,low,high){return constrainedPixel(value,low,high,snapGrid.map?gridStep:1);}
function nodePlacement(point,width=0,height=0){
  return {x:nodePixel(point.x,-nodePositionLimit,nodePositionLimit-width),
          y:nodePixel(point.y,-nodePositionLimit,nodePositionLimit-height)};
}

function selectNodes(ids,primary,fromDuplicate=false) {
  if(!fromDuplicate)++nodeSelectionRevision;
  nodeSelection=new Set(ids);
  selectedWire=null;clearWireSource();
  const active=primary??[...nodeSelection].find(id=>id!=='IN'&&id!=='OUT');
  selectedMod=modById(active)?.id??null;
  selected=state.chain.findIndex(slot=>slot.id===active);
  for(const node of $('chain').querySelectorAll('.patchNode'))
    node.classList.toggle('selected',nodeSelection.has(node.dataset.node));
  $('chain').querySelector('.cable.selected')?.classList.remove('selected');
  updateWireHint();
  scheduleCanvasEditors();
}
function resetGraph() {
  resetNodeEditors();
  mapRenderer?.destroy();mapRenderer=null;Object.assign(camera,{x:0,y:0,scale:1});
  selectNodes(state.chain.length?[state.chain[0].id]:[]);
}
function selectedEffects() {
  return [...$('chain').querySelectorAll('.patchNode.selected:not(.endpoint,.systemNode)')];
}
function selectAllGraphNodes() {
  selectNodes([...$('chain').querySelectorAll('.patchNode')].map(node=>node.dataset.node));
  return renderParams();
}
function deleteGraphNodes(ids) {
  return queueGraphEdit(async session=>{
    const targets=ids.filter(id=>modById(id)||session.chain.some(slot=>slot.id===id));
    if(!targets.length)return;
    const {chain,patch}=await request('remove',{ids:targets});
    if(state!==session)return;
    const active=selectedMod??session.chain[selected]?.id;
    state.chain=chain;state.patch=patch;
    if(!selectedWire){
      const remaining=[...nodeSelection].filter(id=>!targets.includes(id));
      selectNodes(remaining,remaining.includes(active)?active:undefined);
    }
    modified();renderPatch();await paintInspector();
  });
}
function outputPosition() {
  const out=$('chain').querySelector('[data-node="OUT"]');
  if(out)return {x:out.offsetLeft,y:out.offsetTop};
}
function selectedNodeLayout() {
  const positions={};
  if(mapRenderer){
    for(const n of selectedEffects())positions[n.dataset.node]={x:n.offsetLeft,y:n.offsetTop};
  }else{
    for(const id of nodeSelection)if(id!=='IN'&&id!=='OUT'&&state.patch.positions[id])
      positions[id]=state.patch.positions[id];
  }
  if(!Object.keys(positions).length)return null;
  const points=Object.values(positions),xs=points.map(p=>p.x),ys=points.map(p=>p.y);
  const left=Math.min(...xs),top=Math.min(...ys),right=Math.max(...xs),bottom=Math.max(...ys);
  return {positions,next:{x:left+24,y:top+24},width:right-left,height:bottom-top};
}
function copySelection() {
  const layout=selectedNodeLayout();
  if(!layout)return;
  return queueGraphEdit(async()=>{
    await request('copyNodes',{positions:layout.positions});copiedLayout=layout;
    notice('Nodes copied: '+Object.keys(layout.positions).length);
  });
}
function insertGraphNodes({point,duplicate=false}={}) {
  const original=duplicate?selectedNodeLayout():null,revision=nodeSelectionRevision,out=outputPosition();
  return queueGraphEdit(async session=>{
    // Queued duplicates follow prior copies unless the user has chosen a different selection.
    const layout=duplicate?(revision===nodeSelectionRevision?selectedNodeLayout()??original:original):copiedLayout;
    if(!layout)return;
    const box=$('chain');mapRenderer?.viewport.capture();
    let dest=point??{...layout.next};
    if(duplicate){
      if(dest.x+layout.width>nodePositionLimit)dest.x-=48;
      if(dest.y+layout.height>nodePositionLimit)dest.y-=48;
    }else if(!point&&(dest.x<camera.x||dest.y<camera.y||dest.x>camera.x+box.clientWidth/camera.scale-40||dest.y>camera.y+box.clientHeight/camera.scale-30))
      dest={x:camera.x+24,y:camera.y+24};
    dest=nodePlacement(dest,layout.width,layout.height);
    const args={...dest,outputPosition:outputPosition()??out};
    if(duplicate)args.positions=layout.positions;
    const result=await request(duplicate?'duplicateNodes':'pasteNodes',args);
    if(session!==state)return;
    state.chain=result.chain;state.patch=result.patch;
    const selectResult=!duplicate||revision===nodeSelectionRevision;
    if(selectResult)selectNodes(result.ids,undefined,duplicate);
    if(!duplicate)copiedLayout.next={x:dest.x+24,y:dest.y+24};
    modified();notice();renderPatch();
    if(view==='map'&&selectResult){
      box.focus({preventScroll:true});
      if(duplicate)box.querySelector('.patchNode.selected')?.scrollIntoView({block:'nearest',inline:'nearest'});
    }
    await paintInspector();
  });
}

function closeGraphMenu() {if(graphMenu){graphMenu.remove();graphMenu=null;scheduleCanvasEditors();}}
function showCanvasMenu(e,box,items,title=null,className='') {
  closeGraphMenu();
  const menu=el('div','','graphMenu'+(title?' graphTargetMenu':''));graphMenu=menu;
  if(className)menu.classList.add(className);
  menu.tabIndex=-1;menu.setAttribute('role','menu');menu.setAttribute('aria-label',title??box.getAttribute('aria-label'));
  if(title)menu.append(el('strong',title,'graphMenuTitle'));
  for(const [label,key,enabled,run] of items) {
    const b=el('button');b.setAttribute('role','menuitem');b.disabled=!enabled;
    b.append(el('span',label));
    if(key)b.append(el('kbd',key));
    b.onclick=act(async()=>{closeGraphMenu();box.focus({preventScroll:true});await run();});
    menu.append(b);
  }
  document.body.append(menu);
  menu.style.left=Math.max(4,Math.min(e.clientX,innerWidth-menu.offsetWidth-4))+'px';
  menu.style.top=Math.max(4,Math.min(e.clientY,innerHeight-menu.offsetHeight-4))+'px';
  (menu.querySelector('button:enabled')??menu).focus({preventScroll:true});
  menu.onkeydown=ev=>{
    if(ev.key==='Escape'||ev.key==='Tab'){
      if(ev.key==='Escape')ev.preventDefault();
      ev.stopPropagation();closeGraphMenu();box.focus({preventScroll:true});return;
    }
    if(!['ArrowDown','ArrowUp'].includes(ev.key))return;
    const items=[...menu.querySelectorAll('button:enabled')];ev.preventDefault();
    items[(items.indexOf(document.activeElement)+(ev.key==='ArrowDown'?1:-1)+items.length)%items.length]?.focus();
  };
}
function initGraphCommands() {
  const box=$('chain');
  document.addEventListener('pointerdown',e=>{
    if(!graphMenu||graphMenu.contains(e.target))return;
    if(graphMenu.parameterWatch&&e.target.closest('.nodeEditorSlot')&&
       e.target.closest('.patchNode')?.dataset.node===graphMenu.dataset.node)return;
    if(!graphMenu.pickControl?.(e))closeGraphMenu();
  },true);
  document.addEventListener('click',e=>graphMenu?.pickControl?.(e),true);
  window.addEventListener('blur',()=>{
    // Native plug-in editors receive focus outside the WebView.
    if(!graphMenu?.parameterWatch)closeGraphMenu();
    clearWireSource();updateWireHint();
  });
  document.addEventListener('keydown',e=>{
    if(e.defaultPrevented||e.isComposing)return;
    if(view!=='map'||document.querySelector('dialog[open]'))return;
    if(e.target.closest?.('.modPanel input,.modPanel textarea,.modPanel select,.modPanel button,.modPanel summary'))return;
    if(e.key==='Escape'){clearWireSource();updateWireHint();return;}
    if(graphMenu?.matches('.parameterMenu,.graphTargetMenu')&&graphMenu.contains(e.target))return;
    if(!(e.target===document.body||box.contains(e.target)||graphMenu?.contains(e.target)))return;
    let command;
    if(e.ctrlKey&&!e.altKey&&!e.shiftKey){
      if(e.key.toLowerCase()==='a'&&!e.target.closest?.('input,textarea,select,[contenteditable="true"]'))command=selectAllGraphNodes;
      if(e.key.toLowerCase()==='c'&&selectedEffects().length)command=copySelection;
      if(e.key.toLowerCase()==='v')command=()=>insertGraphNodes();
      if(e.key.toLowerCase()==='d'){e.preventDefault();if(selectedEffects().length)command=()=>insertGraphNodes({duplicate:true});}
    }else if(e.key==='Delete'&&selectedWire)command=disconnect;
    else if(e.key==='Delete'){
      const ids=selectedEffects().map(node=>node.dataset.node);
      if(ids.length)command=()=>deleteGraphNodes(ids);
    }
    if(command){e.preventDefault();closeGraphMenu();if(!e.repeat)act(command)();}
  });
}

function trackPointer(target,e,move,finish,cancel,perFrame=false) {
  target.setPointerCapture(e.pointerId);
  const controller=new AbortController(),opts={signal:controller.signal};
  let frame=0,latest=null;
  function flush(){frame=0;const event=latest;latest=null;if(event)move(event);}
  target.addEventListener('pointermove',ev=>{
    if(ev.pointerId!==e.pointerId)return;
    if(!perFrame){move(ev);return;}
    latest=ev;if(!frame)frame=requestAnimationFrame(flush);
  },opts);
  function stop(ev) {
    if(ev.pointerId!==e.pointerId)return;
    controller.abort();
    cancelAnimationFrame(frame);
    if(ev.type==='pointerup')flush();
    if(target.hasPointerCapture(e.pointerId))target.releasePointerCapture(e.pointerId);
    if(ev.type==='pointerup')act(finish)(ev);else cancel();
  }
  for(const type of ['pointerup','pointercancel','lostpointercapture'])target.addEventListener(type,stop,opts);
  return ()=>{if(!controller.signal.aborted)stop({pointerId:e.pointerId,type:'pointercancel'});};
}
function trackMarquee(target,world,e,intersect,finish,cancel){
  const start=worldPoint(world,e),band=el('div','','marquee');
  let dragged=false;
  function move(event){
    const at=worldPoint(world,event);
    if(!dragged && Math.hypot(event.clientX-e.clientX,event.clientY-e.clientY)<3)return;
    if(!dragged){dragged=true;band.style.zIndex=world.childElementCount+1;world.append(band);}
    const left=Math.min(start.x,at.x),top=Math.min(start.y,at.y);
    const right=Math.max(start.x,at.x),bottom=Math.max(start.y,at.y);
    Object.assign(band.style,{left:left+'px',top:top+'px',width:(right-left)+'px',height:(bottom-top)+'px'});
    if(world.classList.contains('graphWorld'))scheduleCanvasEditors();
    intersect((x,y,w,h)=>x<=right&&x+w>=left&&y<=bottom&&y+h>=top);
  }
  function remove(){band.remove();if(world.classList.contains('graphWorld'))scheduleCanvasEditors();}
  return trackPointer(target,e,move,up=>{move(up);remove();return finish(dragged);},()=>{
    remove();cancel();
  });
}
function bindNodeGestures(node,title,id,redraw,positionDrafts) {
  title.onclick=act(async e=>{if(e.detail===0){selectNodes([id],id);await renderParams();}});
  title.onpointerdown=e=>{
    if(e.button!==0)return;
    e.preventDefault();title.focus({preventScroll:true});
    const add=e.ctrlKey||e.shiftKey,original=new Set(nodeSelection);
    if(add){if(original.has(id))original.delete(id);else original.add(id);selectNodes(original);}
    else selectNodes(nodeSelection.has(id)?nodeSelection:[id],id);
    const starts=[...$('chain').querySelectorAll('.patchNode.selected')].map(n=>({
      n,x:parseFloat(n.style.left),y:parseFloat(n.style.top),previous:positionDrafts.get(n.dataset.node)
    }));
    const anchor=starts.find(s=>s.n===node);
    if(!anchor){act(renderParams)();return;}
    const moving=new Set(starts.map(s=>s.n.dataset.node)),gesture={settled:false};
    const xs=starts.map(s=>s.x),ys=starts.map(s=>s.y),world=node.parentElement,start=worldPoint(world,e);
    const minX=anchor.x-nodePositionLimit-Math.min(...xs),maxX=anchor.x+nodePositionLimit-Math.max(...xs);
    const minY=anchor.y-nodePositionLimit-Math.min(...ys),maxY=anchor.y+nodePositionLimit-Math.max(...ys);
    function releaseDraft(restore){
      gesture.settled=true;
      for(const {n,x,y,previous} of starts){
        const key=n.dataset.node;
        if(positionDrafts.get(key)!==gesture)continue;
        if(restore && previous && !previous.settled){
          positionDrafts.set(key,previous);n.style.left=x+'px';n.style.top=y+'px';
        }else positionDrafts.delete(key);
      }
      if(node.isConnected)mapRenderer.update();
    }
    let moved=false,dx=0,dy=0;
    const spliceable=starts.length===1&&(canInsertMod(node.dataset.modKind)||patchModuleSpec(node.dataset.modKind)?.midiEffect||
      state.chain.some(s=>s.id===id&&!s.instrument));
    let insertion=null;
    const listeners=new AbortController();
    function move(m){
      if(!nodeSelection.has(id)||(!moved&&Math.hypot(m.clientX-e.clientX,m.clientY-e.clientY)<4))return;
      moved=true;
      return moveCanvasWithEditors(()=>applyMove(m));
    }
    function applyMove(m){
      if(gesture.settled||!node.isConnected)return;
      const at=worldPoint(world,m);
      const nextDx=nodePixel(anchor.x+at.x-start.x,minX,maxX)-anchor.x;
      const nextDy=nodePixel(anchor.y+at.y-start.y,minY,maxY)-anchor.y;
      if(nextDx===dx&&nextDy===dy){if(spliceable)insertion=highlightInsertion(world,m,node);return;}
      dx=nextDx;dy=nextDy;
      for(const {n,x,y} of starts){
        positionDrafts.set(n.dataset.node,gesture);n.style.left=(x+dx)+'px';n.style.top=(y+dy)+'px';
      }
      redraw(moving);
      if(spliceable)insertion=highlightInsertion(world,m,node);
    }
    const cancel=trackPointer(title,e,move,async up=>{
      listeners.abort();
      await move(up);
      clearInsertion(world);
      if(moved){
        try{
          if(dx||dy||insertion){
            const positions=Object.fromEntries(starts.map(({n,x,y})=>[n.dataset.node,{x:x+dx,y:y+dy}]));
            if(insertion)positions[id]=insertPosition(world,insertion,positions[id],node);
            await commit(p=>{
              for(const [key,point] of Object.entries(positions)){
                const system=systemKind(key);
                if(system)p[system+'Position']=point;else p.positions[key]=point;
              }
              if(insertion)insertGraphEffect(p,id,node.dataset.modKind,insertion);
            });
          }else await renderParams();
        }finally{releaseDraft(!dx&&!dy);}
        if(insertion&&node.isConnected)node.querySelector('.nodeTitle').scrollIntoView({block:'nearest',inline:'nearest'});
      }else{if(!add)selectNodes([id],id);await renderParams();}
    },()=>{
      listeners.abort();clearInsertion(world);releaseDraft(true);act(renderParams)();
    },true);
    window.addEventListener('blur',cancel,{signal:listeners.signal});
    window.addEventListener('keydown',ev=>{if(ev.key==='Escape'){ev.preventDefault();cancel();}},{signal:listeners.signal});
  };
}

function bindCanvasGestures(box,world,nodes,redraw) {
  const frame=world.parentElement;
  function pickArmed(e){
    if(!armedChannel||sourceKind!=='control'||e.button!==0||e.target.closest('.bypass,.editorDisclosure'))return;
    const target=e.target.closest('.patchNode');
    if(!targetForControl(target?.dataset.node))return;
    e.stopPropagation();e.preventDefault();const r=target.getBoundingClientRect();
    act(()=>chooseMappedParameter(armedChannel,target.dataset.node,e.detail===0&&e.type==='click'?r.left+20:e.clientX,e.detail===0&&e.type==='click'?r.top+20:e.clientY))();
  }
  frame.addEventListener('pointerdown',pickArmed,true);
  frame.addEventListener('click',pickArmed,true);
  frame.onpointerdown=e=>{
    if(e.button!==0||e.target.closest('.patchNode,.cableHit'))return;
    e.preventDefault();box.focus({preventScroll:true});
    const before=new Set(nodeSelection),keep=e.shiftKey||e.ctrlKey?before:[];
    selectNodes(keep);
    trackMarquee(frame,world,e,intersects=>{
      const hits=new Set(keep);
      for(const [id,n] of nodes)
        if(intersects(n.offsetLeft,n.offsetTop,n.offsetWidth,n.offsetHeight))hits.add(id);
      selectNodes(hits);
    },renderParams,()=>{selectNodes(before);act(renderParams)();});
  };
  frame.oncontextmenu=act(async e=>{
    e.preventDefault();const pressed=e.target.closest('.cableHit'),node=e.target.closest('.patchNode');
    const hit=pressed&&document.elementsFromPoint(e.clientX,e.clientY).includes(pressed)?wireAtPoint(world,e.clientX,e.clientY)??pressed:pressed;
    const point=worldPoint(world,e),items=[];
    if(hit){
      selectNodes([]);selectedWire=hit.graphLink;redraw();updateWireHint();
      items.push(['Disconnect','Del',true,disconnect]);
    }else{
      if(node&&!nodeSelection.has(node.dataset.node))selectNodes([node.dataset.node],node.dataset.node);
      const ids=selectedEffects().map(selected=>selected.dataset.node),canCopy=ids.length>0;
      if(node&&canCopy)items.push(['Add to Panel','',true,()=>addSurfacePreset(sharinganPreset,undefined,ids)]);
      if(node||canCopy)items.push(['Copy','Ctrl+C',canCopy,copySelection]);
      items.push(['Paste','Ctrl+V',!!copiedLayout,()=>insertGraphNodes({point})]);
      if(node||canCopy)items.push(['Duplicate','Ctrl+D',canCopy,()=>insertGraphNodes({duplicate:true})]);
      if(ids.length)items.push(['Delete','Del',true,()=>deleteGraphNodes(ids)]);
    }
    items.push(['Select All','Ctrl+A',true,selectAllGraphNodes]);
    showCanvasMenu(e,box,items);await renderParams();
  });
  frame.ondragover=e=>{
    if(!e.dataTransfer.types.includes(moduleDragType)&&!e.dataTransfer.types.includes(modDragType))return;
    e.preventDefault();e.dataTransfer.dropEffect='copy';box.classList.add('dropActive');
    if(e.dataTransfer.types.includes(midiInsertDragType))highlightInsertion(world,e,null,true);
    else if(e.dataTransfer.types.includes(moduleDragType)||e.dataTransfer.types.includes(audioInsertDragType))highlightInsertion(world,e);
  };
  frame.ondragleave=e=>{if(!frame.contains(e.relatedTarget)){box.classList.remove('dropActive');clearInsertion(world);}};
  frame.ondrop=act(async e=>{
    e.preventDefault();box.classList.remove('dropActive');
    const kind=e.dataTransfer.getData(modDragType),path=e.dataTransfer.getData(moduleDragType);
    const isMod=Object.hasOwn(modKinds,kind);
    const midi=isMod&&patchModuleSpec(kind)?.midiEffect;
    const edge=(isMod?midi||canInsertMod(kind):!!path)?highlightInsertion(world,e,null,midi):null;clearInsertion(world);
    if(!isMod&&!state.modules.some(m=>m.Path===path))return;
    let point=nodePlacement(worldPoint(world,e));
    if(edge&&!isMod)point=insertPosition(world,edge,{x:point.x-70,y:point.y-32});
    await activateView('map');
    box.focus({preventScroll:true});
    if(isMod)await addMod(kind,point,edge);
    else await inspect(path,path.split(/[\\/]/).pop(),point,edge);
  });
}

function clearInsertion(world){world?.querySelector('.cable.insertTarget')?.classList.remove('insertTarget');}
function insertPosition(world,edge,point,moving,modSize){
  const nodes=[...world.querySelectorAll('.patchNode')],up=nodes.find(n=>n.dataset.node===edge.from),down=nodes.find(n=>n.dataset.node===edge.to);
  const width=modSize?.width??moving?.offsetWidth??(showNodePanels?240:141);
  const height=modSize?.height??moving?.offsetHeight??(showNodePanels?152:83);
  let {x,y}=point;
  const first=up.offsetLeft+up.offsetWidth+24,last=down.offsetLeft-width-24;
  const autoOutput=!moving&&!modSize && edge.to==='OUT' && !Object.hasOwn(state.patch.positions,'OUT');
  if(up.offsetLeft<down.offsetLeft){
    if(autoOutput)x=Math.max(first,x);
    else if(first<=last)x=bounded(x,first,last);
  }
  // A short cable may not have room for the new box. Keep the existing nodes where they are and expose all ports.
  const obstacles=nodes.filter(n=>n!==moving && !(autoOutput&&n===down) && (!n.dataset.system||state.patch[n.dataset.system+'Position']));
  for(const n of obstacles.sort((a,b)=>a.offsetTop-b.offsetTop)){
    if(x<n.offsetLeft+n.offsetWidth+12&&x+width+12>n.offsetLeft&&y<n.offsetTop+n.offsetHeight+12&&y+height+12>n.offsetTop)
      y=n.offsetTop+n.offsetHeight+24;
  }
  return nodePlacement({x,y});
}
function insertGraphEffect(p,id,kind,edge){
  const midi=patchModuleSpec(kind)?.midiEffect,field=midi?'midiLinks':'links';
  const links=spliceExisting(p[field]??[],id,edge);
  if(!links)throw Error('The '+(midi?'MIDI':'audio')+' connection has changed. Drag again.');
  p[field]=links;
}
function spliceExisting(links,id,edge){
  if(edge.from===id||edge.to===id)return null;
  const key=edgeKey(edge),target=links.find(l=>edgeKey(l)===key);
  if(!target)return null;
  const inputs=links.filter(l=>l.to===id),outputs=links.filter(l=>l.from===id);
  const serial=inputs.length===1&&outputs.length===1;
  const next=links.filter(l=>l!==target);
  function add(from,to,fromPort,settings,toPort=settings?.toPort??0){
    const link={...settings,from,to};
    if(fromPort)link.fromPort=fromPort;else delete link.fromPort;
    if(toPort)link.toPort=toPort;else delete link.toPort;
    if(!next.some(l=>edgeKey(l)===edgeKey(link)))next.push(link);
  }
  if(serial){
    // Move a serial insert and close its former gap. Branched nodes retain each existing tap and input.
    next.splice(next.indexOf(inputs[0]),1);next.splice(next.indexOf(outputs[0]),1);
    if(edgeKey({...outputs[0],from:inputs[0].from,fromPort:inputs[0].fromPort})!==key)
      add(inputs[0].from,outputs[0].to,inputs[0].fromPort??0,outputs[0]);
  }
  add(edge.from,id,edge.fromPort??0,serial?inputs[0]:null,inputs.length===1?inputs[0].toPort??0:0);
  add(id,edge.to,serial?outputs[0].fromPort??0:0,target);
  const seen=new Set(),active=new Set(),children=new Map();
  for(const l of next){if(!children.has(l.from))children.set(l.from,[]);children.get(l.from).push(l.to);}
  function hasCycle(n){
    if(active.has(n))return true;
    if(seen.has(n))return false;
    seen.add(n);active.add(n);const cycle=children.get(n)?.some(hasCycle);active.delete(n);return cycle;
  }
  return hasCycle(id)?null:next;
}
let wirePickContext=null;
function wireAtPoint(world,x,y,moving){
  const hits=[];
  for(const element of document.elementsFromPoint(x,y)){
    if(moving?.contains(element))continue;
    if(element.matches('.cableHit')&&world.contains(element))hits.push(element);
    if(element.closest('.patchNode,.graphMenu')||element===world.parentElement)break;
  }
  if(hits.length<2)return hits[0];
  // Hit areas are wider than the visible lines. Choose the nearest centreline in a parallel bundle.
  const pen=wirePickContext??=document.createElement('canvas').getContext('2d');
  const point=new DOMPoint(x,y).matrixTransform(hits[0].getScreenCTM().inverse());
  let best=hits[0],nearest=Infinity;
  for(const path of hits){
    let low=0,high=15;
    for(let i=0;i<7;++i){
      pen.lineWidth=(low+high)/2;
      if(pen.isPointInStroke(path.graphPath,point.x,point.y))high=pen.lineWidth;else low=pen.lineWidth;
    }
    if(high<nearest){nearest=high;best=path;}
  }
  return best;
}
function highlightInsertion(world,e,moving,midi=patchModuleSpec(moving?.dataset.modKind)?.midiEffect){
  let hit=wireAtPoint(world,e.clientX,e.clientY,moving);
  if(!hit&&moving){
    const r=moving.getBoundingClientRect(),port=moving.querySelector('.port.output[data-port='+(midi?'midi':'audio')+']').getBoundingClientRect(),y=port.top+port.height/2;
    for(const x of [r.left+r.width/2,r.left+r.width*.25,r.right-r.width*.25]){
      hit=wireAtPoint(world,x,y,moving);if(hit)break;
    }
  }
  if(hit && (midi?hit.graphLink.type!=='midi':!!hit.graphLink.type))hit=null;
  const edge=hit&&{from:hit.graphLink.from,to:hit.graphLink.to,fromPort:hit.graphLink.fromPort,toPort:hit.graphLink.toPort};
  if(hit&&moving&&!spliceExisting((midi?state.patch.midiLinks:state.patch.links)??[],moving.dataset.node,edge))hit=null;
  const line=hit?.previousElementSibling,old=world.querySelector('.cable.insertTarget');
  if(old!==line){old?.classList.remove('insertTarget');line?.classList.add('insertTarget');}
  return hit?edge:null;
}
