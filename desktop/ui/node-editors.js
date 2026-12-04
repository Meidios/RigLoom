'use strict';

let showNodePanels=true,editorGeneration=0;
const nodeEditorSizes=new Map();
const editorDrafts=new Map();
let canvasFrame=0,canvasBusy=false,canvasQueued=false,nativePanels=false,lastCanvasLayout='';
let requestedEditorIds=[];
let floatingEditors=new Set();
let dropPreviews=new Map();
let canvasMotion=null;
// Decoded before the next gesture and retained under the native child, including offscreen.
const editorFrames=new Map();
const frameCapture=new Map();
const prewarmed=new Set();

// A hidden WebView may not receive animation callbacks until its host reveals it.
function waitForCanvasPaint(){
  if(document.hidden)return;
  return new Promise(resolve=>{
    const fallback=setTimeout(resolve,160);
    requestAnimationFrame(()=>requestAnimationFrame(()=>{clearTimeout(fallback);resolve();}));
  });
}
function cancelCanvasMotion(){
  if(!canvasMotion)return;
  clearTimeout(canvasMotion.timer);
  canvasMotion=null;
}
function moveCanvasWithEditors(change){
  if(document.hidden||!showNodePanels||!nativePanels||!mapRenderer||!state.chain.length)return change();
  canvasMotion??={};
  clearTimeout(canvasMotion.timer);
  canvasMotion.timer=setTimeout(()=>{canvasMotion=null;scheduleCanvasEditors();},150);
  const result=change();
  scheduleCanvasEditors();
  return result;
}

function clearDropPreviews(){
  dropPreviews=new Map();lastCanvasLayout='';scheduleCanvasEditors();
}

function resetNodeEditors(){
  cancelCanvasMotion();
  editorFrames.clear();frameCapture.clear();prewarmed.clear();
  ++editorGeneration;nodeEditorSizes.clear();editorDrafts.clear();dropPreviews=new Map();lastCanvasLayout='';floatingEditors=new Set(state.floatingEditors??[]);
  scheduleCanvasEditors();
}
function editorScale(id){return editorDrafts.get(id)?.scale??state.patch.editorScales?.[id]??1;}
function resizeNodeEditor(node,id,grip,e){
  if(e.button!==0 || editorDrafts.has(id))return;
  const size=nodeEditorSizes.get(id);
  if(!size?.width || floatingEditors.has(id))return;
  e.preventDefault();e.stopPropagation();selectNodes([id],id);
  const edge=grip.dataset.edge,west=edge.includes('w'),north=edge.includes('n');
  const x=node.offsetLeft,y=node.offsetTop,scale=editorScale(id),zoom=canvasViews.map.scale;
  const slot=node.querySelector('.nodeEditorSlot'),w=slot.offsetWidth,h=slot.offsetHeight;
  const draft={scale,x,y};
  editorDrafts.set(id,draft);
  function move(ev){return moveCanvasWithEditors(()=>{
    if(editorDrafts.get(id)!==draft)return;
    const dx=(ev.clientX-e.clientX)/zoom*(west?-1:1),dy=(ev.clientY-e.clientY)/zoom*(north?-1:1);
    const change=edge.length===2?(dx*w+dy*h)/(w*w+h*h):edge==='e'||west?dx/w:dy/h;
    draft.scale=bounded(Math.round(scale*(1+change)*1000)/1000,0.25,4);
    draft.x=bounded(Math.round(x+(west?w*(1-draft.scale/scale):0)),-nodePositionLimit,nodePositionLimit);
    draft.y=bounded(Math.round(y+(north?h*(1-draft.scale/scale):0)),-nodePositionLimit,nodePositionLimit);
    node.style.left=draft.x+'px';node.style.top=draft.y+'px';
    updateNodeEditor(node,id);mapRenderer?.redraw(new Set([id]));
  });}
  const listeners=new AbortController();
  function clear(){
    listeners.abort();
    if(editorDrafts.get(id)===draft){editorDrafts.delete(id);mapRenderer?.update();}
  }
  const cancel=trackPointer(grip,e,move,async up=>{
    listeners.abort();await move(up);
    try{
      if(draft.scale!==scale)await commit(p=>{
        (p.editorScales??={})[id]=draft.scale;
        p.positions[id]={x:draft.x,y:draft.y};
      });
    }finally{clear();}
  },clear,true);
  window.addEventListener('blur',cancel,{signal:listeners.signal});
  window.addEventListener('keydown',ev=>{if(ev.key==='Escape')cancel();},{signal:listeners.signal});
}
function updateNodeEditor(node,id){
  let slot=node.querySelector('.nodeEditorSlot');
  node.classList.toggle('expandedFx',showNodePanels);
  if(!showNodePanels){slot?.remove();node.querySelector('.editorEdges')?.remove();return;}
  if(!slot){
    slot=el('div','','nodeEditorSlot');slot.setAttribute('role','group');
    slot.append(el('div','','nativeEditorBounds'));node.append(slot);
    slot.addEventListener('scroll',scheduleCanvasEditors,{passive:true});
    const edges=el('div','','editorEdges');
    for(const edge of ['n','e','s','w','ne','nw','se','sw']){
      const grip=el('span','','resizeGrip');grip.dataset.edge=edge;grip.title='Drag to scale the plugin editor';
      grip.onpointerdown=e=>resizeNodeEditor(node,id,grip,e);edges.append(grip);
    }
    node.append(edges);
  }
  const size=nodeEditorSizes.get(id);
  const scale=editorScale(id),zoom=canvasViews.map.scale;
  const wantedWidth=(size?.baseWidth??224)*scale,wantedHeight=(size?.baseHeight??96)*scale;
  const measured=size?.width>0 && Math.abs(size.reportScale-scale*zoom)<0.0001;
  const liveWidth=measured?size.width/zoom:wantedWidth,liveHeight=measured?size.height/zoom:wantedHeight;
  // A vendor may clamp either the node scale or the canvas zoom to its native minimum.
  // Native outlines and DPI rounding can add a few pixels to an otherwise scalable view.
  const oversize=measured&&(liveWidth-wantedWidth>Math.max(6/zoom,wantedWidth*.02)||
    liveHeight-wantedHeight>Math.max(6/zoom,wantedHeight*.02));
  const width=oversize?Math.min(liveWidth,wantedWidth):liveWidth,height=oversize?Math.min(liveHeight,wantedHeight):liveHeight;
  node.style.setProperty('--editorWidth',width+'px');node.style.setProperty('--editorHeight',height+'px');
  slot.setAttribute('aria-label',nodeName(id)+(size?.generic?' · Generic Editor':' · Plugin Editor'));
  const message=floatingEditors.has(id)?'已在独立窗口打开':size?.error?'Plugin editor unavailable. View parameters in the inspector.':size?'':'Opening plugin editor…';
  const content=slot.firstElementChild;
  if(content.textContent!==message)content.textContent=message;
  const overflow=oversize&&!message;
  const frame=editorFrames.get(id);
  const overview=!!(overflow&&frame&&!slot.classList.contains('nativeDetail'));
  if(!overflow)slot.classList.remove('nativeDetail');
  slot.classList.toggle('fixedEditor',!!overflow&&!overview);
  slot.classList.toggle('scaledOverview',overview);
  content.style.width=(overflow&&!overview?liveWidth:width)+'px';content.style.height=(overflow&&!overview?liveHeight:height)+'px';
  if(frame&&content.editorFrame!==frame){content.editorFrame=frame;content.style.backgroundImage=frame;}
  if(overview){
    content.tabIndex=0;content.setAttribute('role','button');
    content.setAttribute('aria-label','Edit fixed-size plugin at native resolution');
  }else{content.removeAttribute('tabindex');content.removeAttribute('role');content.removeAttribute('aria-label');}
  const detail=()=>{if(!slot.classList.contains('scaledOverview'))return;
    slot.classList.add('nativeDetail');updateNodeEditor(node,id);scheduleCanvasEditors();};
  content.onclick=detail;
  content.onkeydown=ev=>{if(overview&&['Enter',' '].includes(ev.key)){ev.preventDefault();detail();}};
  slot.title=size?.error??(overview?'点击此处以原始尺寸编辑':overflow?'插件使用固定尺寸，可滚动查看完整界面':'');
}
function locateNodeEditor(id){
  const node=$('chain').querySelector('[data-node="'+CSS.escape(id)+'"]');
  if(!node)return;
  node.scrollIntoView({block:'nearest',inline:'nearest'});
  node.querySelector('.nodeTitle').focus({preventScroll:true});
  scheduleCanvasEditors();
}
function updateEditorAction(button){
  if(!button)return;
  const id=button.dataset.node;
  const label=floatingEditors.has(id)?'Open Floating Plugin Editor':showNodePanels&&!nodeEditorSizes.get(id)?.error?'Locate Plugin Editor':'Open Plugin Editor';
  button.title=label;
  button.setAttribute('aria-label',label);
}
function updateFloatingEditors(ids){
  if(!ids || (ids.length===floatingEditors.size && ids.every(id=>floatingEditors.has(id))))return;
  floatingEditors=new Set(ids);lastCanvasLayout='';
  mapRenderer?.update();updateEditorAction($('inspectorEditor'));scheduleCanvasEditors();
}
async function openFloatingEditor(id){
  if(!state.chain.some(slot=>slot.id===id))return;
  const session=state;
  if(nodeSelection.size!==1 || !nodeSelection.has(id)){selectNodes([id],id);await renderParams();}
  if(session!==state)return;
  const ids=await request('editor',{node:id});
  if(session===state)updateFloatingEditors(ids);
}
function scheduleCanvasEditors(){
  if(canvasFrame || (!nativePanels && (!showNodePanels||!state.chain.length)))return;
  canvasFrame=requestAnimationFrame(()=>{canvasFrame=0;act(()=>syncCanvasEditors(false))();});
}
function intersectEditorRect(a,b){
  const left=Math.max(a[0],b[0]),top=Math.max(a[1],b[1]),right=Math.min(a[2],b[2]),bottom=Math.min(a[3],b[3]);
  return right>left && bottom>top?[left,top,right,bottom]:null;
}
function canvasEditorLayout(){
  if(document.hidden||document.querySelector('dialog[open]'))return [];
  const movingFrames=!!canvasMotion&&!armedChannel&&!sourcePort&&!choosingControlTarget;
  if(movingFrames&&state.chain.every(s=>editorFrames.has(s.id)||floatingEditors.has(s.id)))return [];
  const box=$('chain'),r=box.getBoundingClientRect(),dpr=window.devicePixelRatio;
  const pixels=(l,t,r,b)=>[l,t,r,b].map(v=>Math.round(v*dpr));
  function rect(element){
    const b=element.getBoundingClientRect();return pixels(b.left,b.top,b.right,b.bottom);
  }
  const x=r.left+box.clientLeft,y=r.top+box.clientTop;
  const viewport=pixels(x,y,x+box.clientWidth,y+box.clientHeight);
  const blockers=[graphMenu,$('saveMenu'),$('notice'),$('mapTools'),document.querySelector('#library.open'),box.querySelector('.marquee')]
    .filter(el=>el && !el.hidden && el.getClientRects().length).map(rect);
  // Visit the frontmost DOM nodes first. Native child windows must also leave their ports and titles exposed.
  const nodes=[...box.querySelectorAll('.patchNode')].reverse();
  const front=[...nodes.filter(n=>n.classList.contains('selected')),...nodes.filter(n=>!n.classList.contains('selected'))];
  const items=[];
  let captureScheduled=false;
  for(const node of front){
    const slot=node.querySelector('.nodeEditorSlot'),id=node.dataset.node;
    const nodeRect=rect(node);
    if(!intersectEditorRect(nodeRect,viewport)){
      // Prepare one nearby panel at a time. Never create an unrelated, distant editor.
      const marginX=viewport[2]-viewport[0],marginY=viewport[3]-viewport[1];
      if(slot&&!captureScheduled&&!prewarmed.has(id)&&!editorFrames.has(id)&&!floatingEditors.has(id)&&!nodeEditorSizes.get(id)?.error&&
        intersectEditorRect(nodeRect,[viewport[0]-marginX,viewport[1]-marginY,viewport[2]+marginX,viewport[3]+marginY])){
        items.push({id,prewarm:true});captureScheduled=true;
      }
      continue;
    }
    const ports=[...node.querySelectorAll('.port')].map(rect);
    if(movingFrames&&slot&&editorFrames.has(id)){
      // Its cached frame already moves with the node. It can still cover a cold
      // editor behind it, but its changing bounds need no native layout message.
      blockers.push(nodeRect,...ports);continue;
    }
    if(slot&&!floatingEditors.has(id)&&!nodeEditorSizes.get(id)?.error){
      const bounds=rect(slot.firstElementChild),area=slot.getBoundingClientRect(),zoom=canvasViews.map.scale;
      const clip=intersectEditorRect(pixels(area.left,area.top,area.left+slot.clientWidth*zoom,area.top+slot.clientHeight*zoom),viewport);
      if(clip){
        const cuts=blockers.concat(ports,[...node.querySelectorAll('.editorEdges .resizeGrip')].map(rect)).map(b=>intersectEditorRect(clip,b)).filter(Boolean);
        if(!cuts.some(c=>c.every((v,i)=>v===clip[i]))){
          const hint=node.querySelector('.pluginDropHint');
          let dropHint=null;
          if(hint?.getClientRects().length){
            // Keep the cue inside the visible part of large or scrolled plugin editors.
            const mask=rect(hint.parentElement),unit=dpr*zoom;
            hint.style.transform='translate('+((clip[0]+clip[2]-mask[0]-mask[2])/(2*unit))+'px,'+
              ((clip[1]+clip[3]-mask[1]-mask[3])/(2*unit))+'px)';
            dropHint=rect(hint);
          }
          const wantsPreview=!!dropHint||!!armedChannel;
          const preview=dropPreviews.get(id);
          const cached=editorFrames.has(id),overview=slot.classList.contains('scaledOverview')&&
            Math.abs(nodeEditorSizes.get(id).reportScale-editorScale(id)*zoom)<.0001;
          const ready=cached||preview===slot.firstElementChild;
          const capture=!canvasMotion&&!captureScheduled&&nodeEditorSizes.has(id)&&
            (frameCapture.get(id)?.next??(cached?Infinity:0))<=performance.now();
          if(capture)captureScheduled=true;
          items.push({id,bounds,clip,cuts,dropHint:wantsPreview&&preview===false?dropHint:null,
            capturePreview:wantsPreview&&!ready&&preview!==false||capture,
            previewReady:wantsPreview&&ready||overview||!!canvasMotion&&cached&&!wantsPreview,
            passThrough:!!armedChannel||(wantsPreview&&preview===false),
            panelScale:editorScale(id),bypassed:node.classList.contains('bypassed')});
        }
      }
    }
    blockers.push(nodeRect,...ports);
  }
  return items;
}
async function syncCanvasEditors(poll){
  const enabled=!!(showNodePanels&&mapRenderer&&state.chain.length);
  if(!enabled||document.hidden)cancelCanvasMotion();
  if(canvasBusy){if(!poll)canvasQueued=true;return;}
  if(!enabled&&!nativePanels&&(!poll||!floatingEditors.size))return;
  const items=poll?null:enabled?canvasEditorLayout():[];
  const scale=canvasViews.map.scale;
  const signature=poll?'':JSON.stringify([enabled,items.length?scale:0,items]);
  if(!poll&&signature===lastCanvasLayout)return;
  const generation=editorGeneration,previews=dropPreviews;
  canvasBusy=true;
  try{
    let result;
    if(poll)result=await request('canvasEditorStatus');
    else{
      nativePanels=enabled;lastCanvasLayout=signature;
      requestedEditorIds=items.filter(item=>!item.prewarm).map(item=>item.id);
      result=await request('canvasEditors',{enabled,scale,items});
    }
    if(!result||generation!==editorGeneration)return;
    if(!poll){
      await Promise.all(Object.entries(result.previews??{}).map(async ([id,data])=>{
        const img=new Image();
        if(data){
          img.src='data:image/jpeg;base64,'+data;
          try{await img.decode();}catch{/* An unavailable frame leaves the themed slot visible. */}
        }
        if(generation!==editorGeneration)return;
        const node=$('chain').querySelector('[data-node="'+CSS.escape(id)+'"]');
        const bounds=node?.querySelector('.nativeEditorBounds');
        const ready=!!(bounds&&data&&img.complete&&img.naturalWidth);
        const now=performance.now();
        if(items.some(item=>item.id===id&&item.prewarm))prewarmed.add(id);
        else if(bounds){
          const failures=ready?0:(frameCapture.get(id)?.failures??0)+1;
          frameCapture.set(id,{time:now,failures,next:ready||failures>=3?Infinity:now+300*failures});
        }
        if(ready){
          editorFrames.set(id,'url("'+img.src+'")');updateNodeEditor(node,id);
        }
        if(previews===dropPreviews&&(armedChannel||node?.querySelector('.pluginDropHint')))previews.set(id,ready?bounds:false);
        canvasQueued=true;
      }));
    }
    if(result.dirty)modified();
    for(const id of result.changed??[]){
      const entry=frameCapture.get(id);
      if(entry&&editorFrames.has(id))entry.next=Math.min(entry.next,Math.max(performance.now(),entry.time+1000));
    }
    if(poll&&!canvasMotion&&requestedEditorIds.some(id=>frameCapture.get(id)?.next<=performance.now()))
      scheduleCanvasEditors();
    updateFloatingEditors(result.floating);
    if(!enabled||!showNodePanels||!mapRenderer)return;
    let resized=false;
    if(poll && requestedEditorIds.some(id=>!Object.hasOwn(result.sizes,id))){
      lastCanvasLayout='';scheduleCanvasEditors();
    }
    for(const [id,report] of Object.entries(result.sizes)){
      // Offscreen editors may still report a previous zoom. Convert to canvas units only
      // when laying out a node at the scale at which its native view was measured.
      const size=report.error?report:{width:report.widthPx/devicePixelRatio,height:report.heightPx/devicePixelRatio,hasFrame:report.hasFrame,
        baseWidth:report.baseWidthPx/devicePixelRatio,baseHeight:report.baseHeightPx/devicePixelRatio,reportScale:report.scale,generic:report.generic};
      const old=nodeEditorSizes.get(id);
      if(size.hasFrame&&!old?.hasFrame&&!editorFrames.has(id)){
        prewarmed.delete(id);frameCapture.delete(id);lastCanvasLayout='';scheduleCanvasEditors();
      }
      if(old && old.width===size.width && old.height===size.height && old.baseWidth===size.baseWidth && old.baseHeight===size.baseHeight &&
        old.reportScale===size.reportScale && old.error===size.error && old.generic===size.generic){old.hasFrame=size.hasFrame;continue;}
      nodeEditorSizes.set(id,size);resized=true;
    }
    if(resized){mapRenderer.update();updateEditorAction($('inspectorEditor'));}
    const id=result.activated;
    if(id && state.chain.some(n=>n.id===id) && (view!=='map'||nodeSelection.size!==1||!nodeSelection.has(id))){
      selectNodes([id],id);
      if(view!=='map')await activateView('map');else await renderParams();
    }
  }catch(error){
    lastCanvasLayout='';throw error;
  }finally{
    canvasBusy=false;
    if(canvasQueued){canvasQueued=false;scheduleCanvasEditors();}
  }
}
function initNodeEditors(){
  document.addEventListener('pointerdown',e=>{
    for(const slot of document.querySelectorAll('.nodeEditorSlot.nativeDetail')){
      if(slot.contains(e.target))continue;
      slot.classList.remove('nativeDetail');
      const node=slot.closest('.patchNode');updateNodeEditor(node,node.dataset.node);scheduleCanvasEditors();
    }
  },true);
  const toggle=$('nodePanels');
  try{showNodePanels=localStorage.getItem('studio.nodePanels')!=='off';}catch{}
  function updateToggle(){
    toggle.setAttribute('aria-pressed',String(showNodePanels));
    $('nodePanelLabel').textContent=showNodePanels?'Plugin Editor':'Compact View';
    toggle.title=showNodePanels?'Switch to Compact View':'Show the native plugin editor';
  }
  updateToggle();
  toggle.onclick=act(async()=>{
    if(view!=='map')await activateView('map');
    cancelCanvasMotion();
    showNodePanels=!showNodePanels;
    try{localStorage.setItem('studio.nodePanels',showNodePanels?'on':'off');}catch{}
    ++editorGeneration;lastCanvasLayout='';
    for(const [id,size] of nodeEditorSizes)if(size.error)nodeEditorSizes.delete(id);
    updateToggle();renderPatch();await renderParams();
  });
  const observer=new MutationObserver(scheduleCanvasEditors);
  for(const dialog of document.querySelectorAll('dialog'))observer.observe(dialog,{attributes:true,attributeFilter:['open']});
  observer.observe($('library'),{attributes:true,attributeFilter:['class']});
  observer.observe($('notice'),{attributes:true,childList:true});
  observer.observe(document.body,{childList:true});
  new ResizeObserver(scheduleCanvasEditors).observe($('chain'));
  $('chain').addEventListener('scroll',scheduleCanvasEditors,{passive:true});
  window.addEventListener('resize',scheduleCanvasEditors);
  document.addEventListener('visibilitychange',()=>{if(document.hidden)act(()=>syncCanvasEditors(false))();else scheduleCanvasEditors();});
  setInterval(()=>{if((nativePanels||floatingEditors.size)&&!document.hidden)act(()=>syncCanvasEditors(true))();},180);
}
