'use strict';

// Match validatePanelBounds. The full span must fit a Chromium scroll frame at 400% zoom.
const panelMaxPosition=1<<21,panelMinSize=80,panelMaxSize=4096;
let panelRenderer=null,revealPanelOnOpen=true;
function panelMinHeight(item){
  if(panelWidgetTypes[item.kind])return panelWidgetTypes[item.kind].minHeight;
  if(analyzerTypes[item.kind] && item.orientation==='vertical')return 112;
  return item.members?32+32*item.members.length:item.kind==='label'?24:item.kind==='comment'?40:panelMinSize;
}
function panelMinWidth(item){
  if(item.orientation==='vertical' && item.kind==='loudness')return 136;
  if(item.orientation==='vertical' && item.kind==='peak')return 104;
  return item.members?152:panelMinSize;
}
function panelPixel(value){return roundToStep(value,snapGrid.panel?gridStep:1);}
function savedBounds(c,index){
  return c.bounds??{x:16+index%3*160,y:16+Math.floor(index/3)*160,width:144,height:144};
}
function panelItem(p,id){return p.controls.find(c=>c.id===id)??p.controlGroups?.find(g=>g.id===id)??p.regions?.find(r=>r.id===id)??p.analyzers?.find(m=>m.id===id)??p.texts?.find(t=>t.id===id)??p.mirrors?.find(m=>m.id===id)??p.panelWidgets?.find(w=>w.id===id);}
function visiblePanelControls(p){
  const groups=p.controlGroups??[];
  if(!groups.length)return p.controls;
  const members=new Set(groups.flatMap(g=>g.members));
  return [...p.controls.filter(c=>!members.has(c.id)),...groups];
}
function channelCaption(group,channel){
  const prefix=group.name+' · ';
  return channel.name.startsWith(prefix)?channel.name.slice(prefix.length):channel.name;
}
function newPanelBounds(c,patch,point,box,source){
  let width=144,height=144;
  if(c.type==='slider'){const vertical=c.orientation==='vertical';width=vertical?112:208;height=vertical?192:112;}
  if(c.type==='vector'){width=192;height=216;}
  if(c.type==='sharingan'){
    const kind=modById(source,patch)?.kind;
    if(kind==='sampler'){width=336;height=608;}
    else if(kind==='ott'){width=352;height=432;}
    else if(kind==='loom'){width=768;height=512;}
    else if(kind==='strata'){width=592;height=432;}
    else if(kind==='scanner8'){width=320;height=352;}
    else{width=320;height=['filter','delay','reverb','eq','saturator'].includes(kind)?376:288;}
  }
  if(c.type==='text'){width=c.kind==='label'?176:240;height=c.kind==='label'?32:104;}
  if(c.type==='button'){width=128;height=112;}
  if(c.type==='panelWidget'){({width,height}=panelWidgetTypes[c.kind]);}
  if(c.channels){width=c.type==='button'?184:240;height=(c.channels===4?2:1)*(c.type==='slider'?150:c.type==='knob'?106:72)+40;}
  if(c.type==='analyzer'){
    const plot=analyzerTypes[c.kind].plot;
    const vertical=c.orientation==='vertical';
    width=plot?272:vertical?160:192;
    height=plot?160:vertical?208:c.kind==='loudness'?152:c.kind==='monoPeak'?96:128;
  }
  const region=c.type==='region',regions=patch.regions??[];
  if(region){width=352;height=256;}
  const at=(x,y)=>({x:bounded(panelPixel(x),-panelMaxPosition,panelMaxPosition),y:bounded(panelPixel(y),-panelMaxPosition,panelMaxPosition),width,height});
  if(point)return at(point.x,point.y);
  const controlRects=visiblePanelControls(patch).map(savedBounds).concat((patch.analyzers??[]).map(m=>m.bounds),(patch.texts??[]).map(t=>t.bounds),(patch.mirrors??[]).map(m=>m.bounds),(patch.panelWidgets??[]).map(m=>m.bounds)),regionRects=regions.map(r=>r.bounds);
  function freeSpace(obstacles,left,top,right,bottom){
    const occupied=obstacles.slice().sort((a,b)=>a.x-b.x);
    const rows=new Set([top,...occupied.map(r=>Math.ceil((r.y+r.height+8)/gridStep)*gridStep).filter(y=>y>top)]);
    for(const y of [...rows].sort((a,b)=>a-b)){
      if(y+height>bottom)break;
      let x=left;
      for(const r of occupied){
        if(y>=r.y+r.height+8||y+height+8<=r.y||x>=r.x+r.width+8)continue;
        if(x+width+8<=r.x)break;
        x=Math.ceil((r.x+r.width+8)/gridStep)*gridStep;
      }
      if(x+width<=right)return at(x,y);
    }
    return null;
  }
  if(!region && regions.length){
    const selected=panelItem(patch,controlId)?.bounds;
    const area=regions.find(r=>r.id===controlId)??regions.findLast(({bounds:r})=>selected
      && selected.x>=r.x && selected.y>=r.y && selected.x+selected.width<=r.x+r.width && selected.y+selected.height<=r.y+r.height);
    if(area){
      const r=area.bounds,slot=freeSpace(controlRects,panelPixel(r.x+16),panelPixel(r.y+48),r.x+r.width-16,r.y+r.height-16);
      if(slot)return slot;
    }
  }
  panelRenderer?.viewport.capture();
  const view=canvasViews.panel,left=panelPixel(view.x+16),top=panelPixel(view.y+16);
  // In Routing-only view the hidden Panel will occupy the current canvas width when opened.
  const viewportWidth=box.clientWidth||$('chain').clientWidth;
  const right=Math.max(left+width,view.x+viewportWidth/view.scale-16);
  return freeSpace(region?regionRects:controlRects.concat(regionRects),left,top,right,Infinity);
}
function resetSurfaceCanvas(){
  panelRenderer?.destroy();panelRenderer=null;Object.assign(canvasViews.panel,{x:0,y:0,scale:1});
  revealPanelOnOpen=true;
  selectedChannelId=null;
  const first=(state.patch&&visiblePanelControls(state.patch)[0]?.id)??state.patch?.analyzers?.[0]?.id??state.patch?.texts?.[0]?.id??state.patch?.mirrors?.[0]?.id??state.patch?.panelWidgets?.[0]?.id??state.patch?.regions?.[0]?.id;
  setPanelSelection(first?[first]:[]);
}
function panelLayoutFields(box,c){
  const card=el('div','','configCard panelLayoutForm');card.dataset.geometry=c.id;
  card.append(el('h3','Position & Size'));box.append(card);
  const rect=savedBounds(c,state.patch.controls.indexOf(c));
  for(const pair of [[['x','X (px)'],['y','Y (px)']],[['width','Width (px)'],['height','Height (px)']]]){
    const row=el('div','','pair');card.append(row);
    for(const [key,label] of pair){
      const field=inputField(row,label,'number',rect[key]),size=key==='width'||key==='height';
      field.min=key==='height'?panelMinHeight(c):size?panelMinWidth(c):-panelMaxPosition;field.max=size?panelMaxSize:panelMaxPosition;field.step='1';
      field.dataset.axis=key;
      liveField(field,()=>validNumber(field),value=>{
        const pixels=panelPixel(value);
        return editInspector(p=>{
          const item=panelItem(p,c.id);
          if(!item.bounds)item.bounds={...rect};
          if(item.bounds[key]===pixels)return false;
          item.bounds[key]=pixels;
        },{field}).then(()=>{
          if(card.isConnected && controlId===c.id)
            $('surfaceCanvas').querySelector('.widget.selected')?.scrollIntoView({block:'nearest',inline:'nearest'});
        });
      },()=>panelItem(state.patch,c.id)?.bounds?.[key]??rect[key],'Enter a whole number of pixels within the allowed range.');
    }
  }
  return card;
}

function createSurfaceCanvas(box){
  const frame=el('div','','surfaceGrid'),world=el('div','','surfaceWorld'),cards=new Map(),drafts=new Map();
  let meterEntries=[],analysisEntries=[],vectorEntries=[],componentEntries=[],scalarEntries=[];
  const hint=empty('sliders-horizontal','Panel is empty','Drag items from the left sidebar or click a Control Preset.');
  frame.append(hint);
  let cancelGesture=null;
  function point(e){return worldPoint(world,e);}
  const viewport=createCanvasViewport(box,'panel',frame,world,()=>{
    let left=0,top=0,right=0,bottom=0;
    for(const entry of cards.values())if(entry.rect){
      const r=entry.rect;
      left=Math.min(left,r.x);top=Math.min(top,r.y);
      right=Math.max(right,r.x+r.width+48);bottom=Math.max(bottom,r.y+r.height+48);
    }
    return {left,top,right,bottom};
  });
  function place(entry,r){
    entry.rect=r;
    const style=entry.card.style;style.left=r.x+'px';style.top=r.y+'px';style.width=r.width+'px';style.height=r.height+'px';
    if(entry.mirror){entry.mirror.update();scheduleCanvasEditors();}
  }
  function paintSelection(){
    world.classList.toggle('multiSelect',panelSelection.size>1);
    for(const [id,{card,title}] of cards){
      const chosen=panelSelection.has(id);
      card.classList.toggle('selected',chosen);title.setAttribute('aria-pressed',String(chosen));
    }
    $('panelTools').hidden=panelSelection.size<2;
    $('panelHint').textContent=panelSelection.size>1?panelSelection.size+' items selected · Drag a title or handle to move them together':'';
  }
  function marquee(e,region){
    e.preventDefault();box.focus({preventScroll:true});
    const before=new Set(panelSelection),primary=controlId,add=e.ctrlKey||e.shiftKey,keep=add?before:[];
    const listeners=new AbortController();
    function cleanup(){cancelGesture=null;listeners.abort();}
    cancelGesture=trackMarquee(frame,world,e,intersects=>{
      const hits=new Set(keep);
      for(const [id,{rect,card,title}] of cards){
        // A region's empty interior is also canvas for selecting the controls inside it.
        const height=card.classList.contains('panelRegion')?title.offsetTop+title.offsetHeight:rect.height;
        if(intersects(rect.x,rect.y,rect.width,height))hits.add(id);
      }
      setPanelSelection(hits);
    },dragged=>{
      cleanup();
      if(!dragged){
        if(region&&add)togglePanelItem(region);
        else choosePanelItems(region?[region]:keep,region);
      }else act(renderParams)();
    },()=>{
      cleanup();setPanelSelection(before,primary);
      if(world.isConnected&&view==='panel')act(renderParams)();
    });
    window.addEventListener('blur',cancelGesture,{signal:listeners.signal});
  }
  let skipClick=null;
  frame.addEventListener('pointerdown',e=>{
    if(e.button!==0||cancelGesture||e.target.closest('.panelTextInput'))return;
    skipClick=null;
    const card=e.target.closest('.widget'),id=card?.dataset.control;
    if(!card||(card.classList.contains('panelRegion')&&e.target===card)){marquee(e,id);return;}
    if(e.ctrlKey||e.shiftKey){
      e.preventDefault();e.stopPropagation();skipClick=id;
      box.focus({preventScroll:true});togglePanelItem(id);return;
    }
    if(e.target.closest('.widgetTitle,.resizeGrip'))return;
    choosePanelItems([id],id);
    if(!e.target.closest('.faceInput,.vectorGrid,.vectorFields input'))box.focus({preventScroll:true});
  },true);
  frame.addEventListener('click',e=>{
    const id=e.target.closest('.widget')?.dataset.control;
    if(id && !e.target.closest('.panelTextInput') && (e.ctrlKey||e.shiftKey||(skipClick===id&&e.detail>0))){
      e.preventDefault();e.stopPropagation();
    }
    skipClick=null;
  },true);
  function showMenu(e,id){
    if(id&&!panelSelection.has(id))choosePanelItems([id],id);
    const selected=panelSelection.size>0,at=point(e);
    showCanvasMenu(e,box,[
      ['Copy','Ctrl+C',selected,copyPanelItems],['Paste','Ctrl+V',!!panelClipboard,()=>insertPanelItems({point:at})],
      ['Duplicate','Ctrl+D',selected,()=>insertPanelItems({duplicate:true})],
      ['Delete','Del',selected,()=>deletePanelItems()],['Select All','Ctrl+A',cards.size>0,selectAllPanelItems]
    ]);
  }
  frame.oncontextmenu=e=>{
    if(e.target.closest('.panelTextInput'))return;
    e.preventDefault();if(!cancelGesture)showMenu(e,e.target.closest('.widget')?.dataset.control);
  };
  function openKeyboardMenu(){
    const rect=box.getBoundingClientRect(),title=cards.get(controlId)?.title.getBoundingClientRect();
    showMenu({clientX:bounded(title?.left??rect.left,rect.left,rect.right-24)+8,
      clientY:bounded(title?.bottom??rect.top,rect.top,rect.bottom-24)+4});
  }
  function resizedBounds(r,edge,dx,dy,item){
    const minWidth=panelMinWidth(item),minHeight=panelMinHeight(item);
    let {x,y,width,height}=r;
    if(edge.includes('e'))width=bounded(panelPixel(x+width+dx)-x,minWidth,panelMaxSize);
    if(edge.includes('s'))height=bounded(panelPixel(y+height+dy)-y,minHeight,panelMaxSize);
    if(edge.includes('w')){
      const end=x+width;x=bounded(panelPixel(x+dx),Math.max(-panelMaxPosition,end-panelMaxSize),Math.min(panelMaxPosition,end-minWidth));width=end-x;
    }
    if(edge.includes('n')){
      const end=y+height;y=bounded(panelPixel(y+dy),Math.max(-panelMaxPosition,end-panelMaxSize),Math.min(panelMaxPosition,end-minHeight));height=end-y;
    }
    return {x,y,width,height};
  }
  function gesture(e,entry,edge){
    if(e.button!==0||cancelGesture)return;
    e.preventDefault();
    const id=entry.model.id,start=point(e),anchor=entry.rect;
    choosePanelItems(edge||!panelSelection.has(id)?[id]:panelSelection,id);
    entry.title.focus({preventScroll:true});
    const records=[...panelSelection].map(key=>{
      const item=cards.get(key);
      return {key,item,rect:item.rect,previous:drafts.get(key),token:{bounds:item.rect}};
    });
    const rects=records.map(r=>r.rect),listeners=new AbortController();
    let moved=false,last=e,scrollFrame=0;
    function updateDrag(){
      const at=point(last),dx=at.x-start.x,dy=at.y-start.y;
      const delta=edge?null:panelDisplacement(rects,anchor,dx,dy);
      for(const {key,item,rect,token} of records){
        token.bounds=edge?resizedBounds(rect,edge,dx,dy,item.model):{...rect,x:rect.x+delta.x,y:rect.y+delta.y};
        drafts.set(key,token);place(item,token.bounds);
      }
      viewport.capture();viewport.fit(canvasViews.panel,true);
      const form=document.querySelector('.panelLayoutForm');
      if(form?.dataset.geometry===id)for(const field of form.querySelectorAll('[data-axis]'))field.value=entry.rect[field.dataset.axis];
    }
    function scrollAtEdge(){
      scrollFrame=0;if(!moved)return;
      const rect=box.getBoundingClientRect();
      const speed=(v,lo,hi)=>v<lo+18?-10:v>hi-18?10:0;
      const dx=speed(last.clientX,rect.left,rect.right),dy=speed(last.clientY,rect.top,rect.bottom);
      if(!dx&&!dy)return;
      if(viewport.panBy(dx,dy)){updateDrag();scrollFrame=requestAnimationFrame(scrollAtEdge);}
    }
    function cleanup(){
      cancelGesture=null;listeners.abort();cancelAnimationFrame(scrollFrame);
      for(const {item} of records)item.card.classList.remove('arranging');
    }
    function settle(restore){
      for(const {key,token,previous} of records){
        token.settled=true;
        if(drafts.get(key)!==token)continue;
        if(restore&&previous&&!previous.settled)drafts.set(key,previous);else drafts.delete(key);
      }
      if(world.isConnected){update();if(restore&&view==='panel')act(renderParams)();}
    }
    function move(m){
      if(!moved&&Math.hypot(m.clientX-e.clientX,m.clientY-e.clientY)<3)return;
      if(!moved)for(const {item} of records)item.card.classList.add('arranging');
      moved=true;last=m;updateDrag();
      if(!scrollFrame)scrollFrame=requestAnimationFrame(scrollAtEdge);
    }
    cancelGesture=trackPointer(e.currentTarget,e,move,async up=>{
      move(up);cleanup();
      if(!moved){choosePanelItems([id],id);return;}
      let saved=false;
      try{
        await commit(p=>{for(const {key,token} of records){const c=panelItem(p,key);if(c)c.bounds=token.bounds;}});
        saved=true;
      }finally{settle(!saved);}
    },()=>{cleanup();settle(true);});
    window.addEventListener('blur',cancelGesture,{signal:listeners.signal});
    window.addEventListener('keydown',key=>{if(key.key==='Escape'){key.preventDefault();cancelGesture?.();}},{signal:listeners.signal});
  }
  function addPerformanceFace(entry,groupId){
    const {card,model}=entry,button=model.type==='button';
    const readout=button&&(model.buttonMode==='trigger'||model.showValue===false)?null:el('output');
    card.classList.toggle('valueHidden',!readout);
    const face=makeSurfaceFace(model,v=>setLive(model,v,display));
    if(readout)bindParameterReset(readout,()=>setLive(model,panelDefaultValue(model),display));
    function display(v){
      model.value=v;
      face.display(v);
      if(readout)readout.textContent=button?(v===model.max?'On':'Off'):entry.mappedText||scaleText(v,model)+'%';
      if(entry.mappedText)face.element.querySelector('.faceInput').setAttribute('aria-valuetext',entry.mappedText);
      const input=$('editValue');
      if((controlId===model.id||(controlId===groupId&&selectedChannelId===model.id))&&input&&document.activeElement!==input)showCurrent(input,v,model);
    }
    entry.face=face;entry.display=display;
    face.element.addEventListener('focusin',()=>groupId?selectPanelChannel(groupId,model.id):choosePanelItems([model.id],model.id));
    card.append(face.element);
    if(readout)card.append(readout);
  }
  function editText(id){
    const entry=cards.get(id);
    if(!entry?.textBody || entry.card.querySelector('.panelTextInput'))return;
    const field=panelTextField(entry.model);
    field.classList.add('panelTextInput');
    entry.card.classList.add('writing');entry.card.append(field);
    field.addEventListener('blur',()=>{entry.card.classList.remove('writing');field.remove();},{once:true});
    field.addEventListener('keydown',e=>{
      if(e.isComposing||e.keyCode===229)return;
      if(e.key==='Escape'||(e.key==='Enter'&&(entry.model.kind==='label'||e.ctrlKey))){
        e.preventDefault();e.stopPropagation();field.blur();entry.title.focus({preventScroll:true});
      }
    });
    field.focus({preventScroll:true});field.select();
  }
  function makeCard(c,signature,region){
    const card=el('section','',region?'widget panelRegion':'widget'),title=el('button','','widgetTitle');
    const entry={card,title,model:{...c},signature,rect:null};
    card.dataset.control=c.id;title.type='button';card.append(title);
    if(region){
      title.id='region-'+c.id;card.setAttribute('aria-labelledby',title.id);
    }else if(c.kind==='sharingan'){
      entry.mirror=createSharingan(card,c);
    }else if(isPanelText(c)){
      card.classList.add('panelText',c.kind==='label'?'panelLabel':'panelComment');
      entry.textBody=el('span','','textBody');title.append(entry.textBody);
      title.ondblclick=()=>editText(c.id);
    }else if(analyzerTypes[c.kind]){
      entry.analysis=analysisFace(c);entry.unit=el('small','','analysisUnit');
      card.classList.add('analyzerWidget');card.append(entry.analysis.element,entry.unit);
    }else if(panelWidgetTypes[c.kind]){
      entry.component=makePanelWidgetFace(entry.model);card.classList.add('panelComponent');card.dataset.kind=c.kind;card.append(entry.component.element);
      entry.component.show();
    }else if(c.members){
      card.classList.add('channelGroup');
      const grid=el('div','','channelGrid');card.append(grid);
      entry.channels=c.members.map(id=>{
        const model={...panelItem(state.patch,id)},cell=el('div','','channelCell');
        const caption=el('span','','channelCaption');
        cell.dataset.channel=id;cell.append(caption);grid.append(cell);
        const channel={card:cell,model,caption};
        cell.addEventListener('pointerdown',()=>selectPanelChannel(c.id,id));
        addPerformanceFace(channel,c.id);
        return channel;
      });
    }else if(c.type==='vector'){
      card.classList.add('vectorWidget');
      const model=entry.model,change=(x,y)=>setLive(model,x,entry.display,y);
      entry.vector=makeVectorFace(model,change);card.append(entry.vector.element);
      const fields=vectorFields(card,()=>model,change);
      entry.display=x=>{entry.vector.display(x,model.y);fields(x,model.y);};
      entry.showUnits=fields.showUnits;
      card.addEventListener('focusin',()=>{if(controlId!==c.id)choosePanelItems([c.id],c.id);});
    }else addPerformanceFace(entry);
    title.onfocus=()=>{if(!panelSelection.has(c.id))choosePanelItems([c.id],c.id);};
    title.onclick=e=>{if(e.detail===0){choosePanelItems([c.id],c.id);if(entry.textBody)editText(c.id);}};
    title.onpointerdown=e=>gesture(e,entry,'');
    for(const edge of ['n','s','e','w','nw','ne','sw','se']){
      const handle=el('span','','resizeGrip');handle.dataset.edge=edge;handle.setAttribute('aria-hidden','true');
      handle.onpointerdown=e=>gesture(e,entry,edge);card.append(handle);
    }
    world.append(card);return entry;
  }
  function removeCard(entry){
    entry.face?.disconnect();
    entry.component?.disconnect?.();
    entry.mirror?.disconnect();
    for(const channel of entry.channels??[])channel.face.disconnect();
    entry.card.remove();
  }
  function update(cameraCaptured=false){
    if(!cameraCaptured)viewport.capture();
    const {regions=[],analyzers=[],texts=[],mirrors=[],panelWidgets=[]}=state.patch,items=[...regions,...visiblePanelControls(state.patch),...analyzers,...texts,...mirrors,...panelWidgets],ids=new Set(items.map(c=>c.id));
    const bypassed=new Set(state.chain.filter(node=>node.bypass).map(node=>node.id));
    const targets=new Set((state.patch.modRoutes??[]).filter(r=>r.depth!==0&&!bypassed.has(r.to)).map(r=>JSON.stringify([r.to,r.key])));
    meterEntries=[];analysisEntries=[];vectorEntries=[];componentEntries=[];scalarEntries=[];
    hint.hidden=items.length>0;
    if([...panelSelection].some(id=>!ids.has(id)))setPanelSelection([...panelSelection].filter(id=>ids.has(id)));
    for(const [id,entry] of cards)if(!ids.has(id)){removeCard(entry);cards.delete(id);drafts.delete(id);}
    const faceSignature=c=>[c.id,c.type,c.kind,c.min,c.max,c.orientation,c.buttonMode,c.showValue,c.vectorMode,c.kind==='sharingan'?c.source:null];
    items.forEach((c,i)=>{
      const region=i<regions.length,signature=region?'region':JSON.stringify(c.members?c.members.map(id=>faceSignature(panelItem(state.patch,id))):faceSignature(c));
      let entry=cards.get(c.id);
      if(!entry||entry.signature!==signature){if(entry)removeCard(entry);entry=makeCard(c,signature,region);cards.set(c.id,entry);}
      Object.assign(entry.model,c,{color:c.color});
      if(entry.textBody){
        entry.textBody.textContent=c.text||panelTextName(c);
        entry.title.title=panelTextName(c)+' · Double-click to edit text. Drag to move.';
        entry.title.setAttribute('aria-label',c.text||panelTextName(c));
        entry.card.style.setProperty('--textInk',c.color||'var(--ink)');
      }else{
        const name=entry.mirror?.name()??c.name,shown=region||c.showName===true;
        entry.card.classList.toggle('nameHidden',!shown);
        entry.title.textContent=shown?name:'';
        entry.title.title=name+' · Drag to move';
        entry.title.setAttribute('aria-label',name);
      }
      entry.card.style.setProperty('--controlAccent',c.color||(entry.analysis||c.kind==='modulationScope'?'var(--data-accent,var(--wireMod))':'var(--data-accent,var(--link))'));
      if(c.color){
        const [r,g,b]=c.color.slice(1).match(/../g).map(hex=>parseInt(hex,16));
        entry.card.style.setProperty('--meterOutline',r*.299+g*.587+b*.114>135?'#141416':'#F4F6F9');
      }else entry.card.style.removeProperty('--meterOutline');
      entry.card.classList.toggle('hasColor',!!c.color);
      if(entry.analysis){
        const unit=analyzerTypes[c.kind].unit;
        entry.analysis.setVisibility?.(c);
        entry.unit.textContent=c.source?unit:'Disconnected · '+unit;
        if(entry.source!==c.source || entry.port!==c.sourcePort)entry.analysis.show(c.source?{}:null);
        entry.source=c.source;entry.port=c.sourcePort;if(c.source)analysisEntries.push(entry);
      }
      if(entry.vector){
        const targets=JSON.stringify(c.maps.map(m=>[m.output,m.node,m.key]));
        if(entry.targets!==targets){entry.targets=targets;entry.showUnits();}
        vectorEntries.push(entry);entry.vector.grid.setAttribute('aria-label',c.name+' XY pad');
      }
      if(entry.component)componentEntries.push(entry);
      for(const part of entry.channels??(entry.face?[entry]:[])){
        const channel=part.model;
        if(entry.channels){
          const current=panelItem(state.patch,channel.id);
          Object.assign(channel,current,{color:current.color});
        }
        const mapping=channel.type!=='button'&&channel.maps;
        const target=mapping?.length===1?JSON.stringify([mapping[0].node,mapping[0].key]):null;
        if(target!==part.target){part.target=target;part.mappedText='';}
        if(entry.channels){
          part.caption.textContent=channelCaption(c,channel);
          part.card.style.setProperty('--controlAccent',channel.color||'var(--data-accent,var(--link))');
          part.card.classList.toggle('hasColor',!!channel.color);
          part.display(channel.value);
        }
        part.face.element.querySelector('.faceInput').setAttribute('aria-label',channel.name);
        part.face.meter(null);part.face.element.removeAttribute('title');part.meterMapping=null;
        scalarEntries.push(part);
        if(channel.type!=='button' && channel.maps.some(m=>m.low!==m.high&&targets.has(JSON.stringify([m.node,m.key]))))meterEntries.push(part);
      }
      entry.card.style.zIndex=i+1;
      place(entry,drafts.get(c.id)?.bounds??savedBounds(c,i-regions.length));entry.display?.(c.value);
    });
    const view=canvasViews.panel;
    if(revealPanelOnOpen&&box.clientWidth&&box.clientHeight){
      revealPanelOnOpen=false;
      const r=cards.get(controlId)?.rect;
      if(r){
        if(r.x<0||r.x>=box.clientWidth)view.x=r.x-16;
        if(r.y<0||r.y>=box.clientHeight)view.y=r.y-16;
      }
    }
    paintSelection();viewport.fit(view,true);
  }
  function showMeters(readings,revision){
    for(const entry of componentEntries){
      const widget=entry.model,reading=readings[widget.id];
      entry.component.show(reading,readings['@snapshots']);
      if(widget.kind==='modeSelector'&&reading?.modeValue!=null){
        const mod=modById(widget.node);
        if(mod&&mod[widget.key]!==reading.modeValue){
          mod[widget.key]=reading.modeValue;
          mapRenderer?.updateTrace(mod);panelRenderer?.updateMirrorSource(mod.id);
        }
      }
    }
    if(revision===liveControlRevision)for(const entry of scalarEntries){
      const c=entry.model,value=readings['@positions']?.[c.id];
      const text=entry.target&&readings['@readouts']?.[c.id]?.x||'';
      if(entry.mappedText!==text){entry.mappedText=text;entry.display(c.value);}
      if(!Number.isFinite(value)||value===c.value)continue;
      updateLocalControl(state.patch,panelItem(state.patch,c.id),value,mapRenderer);
      c.value=value;entry.display(value);if(controlId===c.id)refreshInspectorValues?.();
    }
    for(const entry of vectorEntries){
      const c=entry.model,v=readings?.[c.id];
      if(!v||revision!==liveControlRevision||pendingVectorWrites.has(c.id))continue;
      entry.showUnits(readings['@readouts']?.[c.id]);
      if(c.value===v.x&&c.y===v.y)continue;
      const item=panelItem(state.patch,c.id);
      updateLocalControl(state.patch,item,v.x,mapRenderer,v.y);
      c.value=v.x;c.y=v.y;entry.display(v.x);if(controlId===c.id)refreshInspectorValues?.();
    }
    for(const entry of analysisEntries)entry.analysis.show(readings?.[entry.model.id]??{});
    for(const entry of meterEntries){
      const reading=readings?.[entry.model.id];
      entry.face.meter(reading);
      const index=reading?.mapping??null;
      if(index===entry.meterMapping)continue;
      entry.meterMapping=index;
      const map=entry.model.maps[index];
      if(map)entry.face.element.title='Modulation Feedback · '+nodeName(map.node)+' · '+(map.label||map.key);
      else entry.face.element.removeAttribute('title');
    }
  }
  return {viewport,update,point,editText,paintSelection,showMeters,
    showMirrors(status){for(const e of cards.values())e.mirror?.activity(status);},
    updateMirrorSource(id){for(const e of cards.values())if(e.mirror&&e.model.source===id)e.mirror.update();},
    get hasMirrors(){return !!state.patch.mirrors?.some(m=>modById(m.source)||state.patch.modRoutes?.some(r=>r.to===m.source&&r.key===powerParameter.key)||state.patch.controls.some(c=>c.maps.some(t=>t.node===m.source&&t.key===powerParameter.key)));},openKeyboardMenu,cancelDrag:()=>cancelGesture?.(),
    get isDragging(){return !!cancelGesture;},get hasMeters(){return scalarEntries.some(entry=>entry.target)||meterEntries.length>0||analysisEntries.length>0||vectorEntries.length>0||componentEntries.length>0;},
    destroy(){viewport.destroy();cancelGesture?.();for(const e of cards.values())removeCard(e);}};
}
