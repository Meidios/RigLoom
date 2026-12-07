'use strict';

let panelSelection=new Set(),panelClipboard=null;
let selectedChannelId=null;
function selectPanelChannel(groupId,id){
  const changed=selectedChannelId!==id;
  selectedChannelId=id;
  if(setPanelSelection([groupId],groupId)||changed)act(renderParams)();
}
let panelSelectionRevision=0;

function setPanelSelection(ids,primary,fromDuplicate=false){
  const next=new Set(ids);
  const active=next.has(primary)?primary:next.has(controlId)?controlId:next.values().next().value??null;
  if(active===controlId && next.size===panelSelection.size && [...next].every(id=>panelSelection.has(id)))return false;
  if(!fromDuplicate)++panelSelectionRevision;
  panelSelection=next;controlId=active;
  panelRenderer?.paintSelection();
  return true;
}
function choosePanelItems(ids,primary){
  if(setPanelSelection(ids,primary) && view==='panel')act(renderParams)();
}
function togglePanelItem(id){
  const next=new Set(panelSelection);
  if(!next.delete(id))next.add(id);
  choosePanelItems(next,id);
}
function selectAllPanelItems(){
  const p=state.patch;
  choosePanelItems([...(p.regions??[]),...visiblePanelControls(p),...(p.analyzers??[]),...(p.texts??[]),...(p.mirrors??[]),...(p.panelWidgets??[])].map(item=>item.id));
}
function panelCountText(){
  const regions=(state.patch.regions??[]).filter(r=>panelSelection.has(r.id)).length;
  const meters=(state.patch.analyzers??[]).filter(m=>panelSelection.has(m.id)).length;
  const texts=(state.patch.texts??[]).filter(t=>panelSelection.has(t.id)).length,controls=panelSelection.size-regions-meters-texts;
  return [controls&&'Controls: '+controls,meters&&'Analyzers: '+meters,regions&&'Regions: '+regions,texts&&'Text items: '+texts].filter(Boolean).join(' · ');
}

// Clamp the common displacement so that a group retains even its off-grid spacing at a canvas edge.
function panelDisplacement(rects,anchor,dx,dy){
  const step=snapGrid.panel?gridStep:1;
  function delta(axis,distance){
    if(!distance)return 0;
    const positions=rects.map(r=>r[axis]),start=anchor[axis];
    return constrainedPixel(start+distance,start-panelMaxPosition-Math.min(...positions),start+panelMaxPosition-Math.max(...positions),step)-start;
  }
  return {x:delta('x',dx),y:delta('y',dy)};
}
function capturePanelItems(p,selection){
  const entries=[];
  const copyEntry=(collection,item)=>{
    const model=structuredClone(item);
    if(model.buttonMode==='trigger')model.value=model.min;
    const gates=(p.mods??[]).flatMap(m=>(m.gates??[]).map(gateEdge)
      .filter(edge=>edge.from===item.id).map(edge=>({modId:m.id,toPort:edge.toPort??0})));
    return {collection,model,gates};
  };
  for(const collection of ['regions','controls','controlGroups','analyzers','texts','mirrors','panelWidgets']){
    (p[collection]??[]).forEach((item,i)=>{
      if(!selection.has(item.id))return;
      const entry=copyEntry(collection,item);
      entry.model.bounds={...savedBounds(item,i)};
      if(item.members)entry.channels=item.members.map(id=>copyEntry('controls',panelItem(p,id)));
      entries.push(entry);
    });
  }
  if(!entries.length)return null;
  const xs=entries.map(e=>e.model.bounds.x),ys=entries.map(e=>e.model.bounds.y);
  const origin={x:Math.min(...xs),y:Math.min(...ys)};
  const offset=max=>max+24>panelMaxPosition?-24:24;
  return {entries,origin,next:{x:origin.x+offset(Math.max(...xs)),y:origin.y+offset(Math.max(...ys))}};
}
function copyPanelItems(){
  const selected=new Set(panelSelection);
  return queueGraphEdit(()=>{
    const copy=capturePanelItems(state.patch,selected);
    if(copy){panelClipboard=copy;notice('Items copied: '+copy.entries.length);}
  });
}
async function insertPanelItems({duplicate=false,point}={}){
  const original=panelSelection,revision=panelSelectionRevision;
  let copy,inserted=[],nextPoint,missing=0;
  await commit(p=>{
    copy=duplicate?capturePanelItems(p,revision===panelSelectionRevision?panelSelection:original):panelClipboard;
    if(!copy)throw Error(duplicate?'Select the Panel items to duplicate.':'Copy Panel items before pasting.');
    let dest=point??copy.next;
    if(!point&&!duplicate){
      const box=$('surfaceCanvas');
      panelRenderer?.viewport.capture();
      const v=canvasViews.panel;
      if(dest.x<v.x||dest.y<v.y||dest.x>v.x+box.clientWidth/v.scale-32||dest.y>v.y+box.clientHeight/v.scale-24)
        dest={x:v.x+24,y:v.y+24};
    }
    const delta=panelDisplacement(copy.entries.map(e=>e.model.bounds),copy.origin,dest.x-copy.origin.x,dest.y-copy.origin.y);
    const targets=new Set(state.chain.map(n=>n.id));
    const entries=copy.entries.flatMap(e=>[e,...(e.channels??[])]);
    const ids=new Map(entries.map(e=>[e.model.id,crypto.randomUUID()]));
    for(const entry of entries){
      const {collection,model,gates}=entry;
      const item=structuredClone(model);
      item.id=ids.get(model.id);
      if(item.members)item.members=item.members.map(id=>ids.get(id));
      if(copy.entries.includes(entry)){item.bounds.x+=delta.x;item.bounds.y+=delta.y;inserted.push(item.id);}
      if(collection==='mirrors'&&item.source&&!targets.has(item.source)&&!modById(item.source,p)){item.source='';++missing;}
      if(collection==='panelWidgets'){
        if(item.source&&!modById(item.source,p)){setAudioSource(item,'source','');++missing;}
        if(item.node&&!targets.has(item.node)&&!modById(item.node,p)){item.node='';item.key='';++missing;}
      }
      if(collection==='analyzers'&&item.source){
        const source=modById(item.source,p);
        const ports=hasAudioPorts(source?.kind)?Math.max(1,outputLabels(source).length):
          item.source==='IN'||state.chain.some(n=>n.id===item.source)?1:0;
        if((item.sourcePort??0)>=ports){setAudioSource(item,'source','');++missing;}
      }
      if(item.maps){
        item.maps=item.maps.filter(mapping=>{
          const mod=modById(mapping.node,p);
          return targets.has(mapping.node)||!!mod&&(mapping.key===powerParameter.key||builtinParameters(mod).some(param=>param.key===mapping.key));
        });
        missing+=model.maps.length-item.maps.length;
      }
      for(const {modId,toPort} of gates){
        const mod=modById(modId,p);
        if(mod)(mod.gates??=[]).push(toPort?{from:item.id,toPort}:item.id);
        else ++missing;
      }
      (p[collection]??=[]).push(item);
    }
    nextPoint={x:copy.origin.x+delta.x+24,y:copy.origin.y+delta.y+24};
  },'',()=>{
    if(!duplicate && panelClipboard===copy)copy.next=nextPoint;
    if(!duplicate||revision===panelSelectionRevision)setPanelSelection(inserted,undefined,duplicate);
  });
  if(inserted.length && view==='panel' && panelSelection.has(inserted[0])){
    const box=$('surfaceCanvas');box.focus({preventScroll:true});
    box.querySelector('.widget.selected')?.scrollIntoView({block:'nearest',inline:'nearest'});
    if(missing)notice('Pasted. Missing mapping or trigger targets: '+missing);
  }
}
function deletePanelItems(ids=panelSelection){
  const removed=new Set(ids);
  if(!removed.size)return;
  return commit(p=>{
    if(p.controlGroups)p.controlGroups=p.controlGroups.filter(g=>{
      if(!removed.has(g.id))return true;
      for(const id of g.members)removed.add(id);
      return false;
    });
    p.controls=p.controls.filter(c=>!removed.has(c.id));
    if(p.regions)p.regions=p.regions.filter(r=>!removed.has(r.id));
    if(p.mirrors)p.mirrors=p.mirrors.filter(m=>!removed.has(m.id));
    if(p.panelWidgets)p.panelWidgets=p.panelWidgets.filter(w=>!removed.has(w.id));
    if(p.texts)p.texts=p.texts.filter(t=>!removed.has(t.id));
    if(p.analyzers)p.analyzers=p.analyzers.filter(m=>!removed.has(m.id));
    for(const m of p.mods??[])if(m.gates)m.gates=m.gates.filter(edge=>!removed.has(gateEdge(edge).from));
  },'',()=>setPanelSelection([...panelSelection].filter(id=>!removed.has(id))));
}
function nudgePanelItems(dx,dy,resize){
  const ids=[...panelSelection],primary=controlId;
  if(!ids.length || (resize && ids.length!==1))return;
  return commit(p=>{
    const items=ids.map(id=>panelItem(p,id)).filter(Boolean);
    if(!items.length)return;
    const rects=items.map(c=>savedBounds(c,p.controls.indexOf(c))),step=snapGrid.panel?gridStep:1;
    if(resize){
      const r={...rects[0]};
      if(dx)r.width=bounded(panelPixel(r.width+dx*step),panelMinWidth(items[0]),panelMaxSize);
      if(dy)r.height=bounded(panelPixel(r.height+dy*step),panelMinHeight(items[0]),panelMaxSize);
      items[0].bounds=r;
    }else{
      const anchor=rects[items.findIndex(c=>c.id===primary)]??rects[0];
      const delta=panelDisplacement(rects,anchor,dx*step,dy*step);
      items.forEach((c,i)=>{const r=rects[i];c.bounds={...r,x:r.x+delta.x,y:r.y+delta.y};});
    }
  }).then(()=>{
    if(view==='panel'&&controlId===primary)$('surfaceCanvas').querySelector('[data-control="'+CSS.escape(primary)+'"]')?.scrollIntoView({block:'nearest',inline:'nearest'});
  });
}
function initPanelCommands(){
  const box=$('surfaceCanvas');
  document.addEventListener('keydown',e=>{
    if(view!=='panel'||!panelRenderer||e.defaultPrevented||e.isComposing||document.querySelector('dialog[open]'))return;
    if(!(e.target===document.body||box.contains(e.target)||graphMenu?.contains(e.target)))return;
    if(e.target.closest('.vectorFields input,.panelTextInput'))return;
    if(panelRenderer.isDragging){
      if(e.key==='Escape'){e.preventDefault();panelRenderer.cancelDrag();}
      return;
    }
    if(e.key==='ContextMenu'||(e.shiftKey&&e.key==='F10')){
      e.preventDefault();panelRenderer.openKeyboardMenu();return;
    }
    let command;
    if(e.ctrlKey&&!e.shiftKey&&!e.altKey&&!e.metaKey){
      const key=e.key.toLowerCase();
      if(key==='a')command=selectAllPanelItems;
      if(key==='c'&&panelSelection.size)command=copyPanelItems;
      if(key==='v')command=()=>insertPanelItems();
      if(key==='d'){e.preventDefault();if(panelSelection.size)command=()=>insertPanelItems({duplicate:true});}
    }else if(!e.altKey&&!e.ctrlKey&&!e.metaKey){
      if(e.key==='Delete'&&panelSelection.size)command=()=>deletePanelItems();
      if(e.key==='Escape'&&panelSelection.size)command=()=>choosePanelItems([]);
      if(!graphMenu && !e.target.closest('.controlFace') && panelSelection.size){
        const move={ArrowLeft:[-1,0],ArrowRight:[1,0],ArrowUp:[0,-1],ArrowDown:[0,1]}[e.key];
        if(move && (!e.shiftKey||panelSelection.size===1)){
          e.preventDefault();act(()=>nudgePanelItems(...move,e.shiftKey))();return;
        }
      }
    }
    if(command){
      e.preventDefault();
      if(graphMenu){closeGraphMenu();box.focus({preventScroll:true});}
      if(!e.repeat)act(command)();
    }
  });
}
