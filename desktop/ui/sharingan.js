'use strict';

const sharinganRuntime=new URLSearchParams(location.search).has('sharingan');
let preferredMirror=null,runtimeMirrors=null;

function createSharingan(card,mirror){
  const source=()=>modById(mirror.source)??state.chain.find(s=>s.id===mirror.source);
  const initial=source(),body=el('div','','sharinganBody');
  card.classList.add('sharingan');card.append(body);
  let panel,fx,face;
  const bypass=initial?bypassButton(initial.id,initial.bypass):null;
  if(bypass)card.append(bypass);
  if(initial&&modById(mirror.source)){
    panel=createModPanel(initial,()=>el('span','','mirrorJack'),true);
    body.dataset.modKind=initial.kind;body.append(panel.element);
  }else if(initial){
    fx=el('div','','mirrorPlugin');face=el('div','','mirrorPluginFace');fx.append(face);body.append(fx);
    fx.dataset.source=initial.id;fx.dataset.mirror=mirror.id;
    fx.addEventListener('scroll',scheduleCanvasEditors);
    fx.onclick=()=>{preferredMirror=mirror.id;lastCanvasLayout='';scheduleCanvasEditors();};
  }else body.append(el('span',sharinganRuntime?'Not connected':'Choose a Routing Source in the inspector','meta'));
  return {
    name:()=>source()?.name??'Sharingan',
    disconnect(){panel?.disconnect?.();},
    update(){
      const model=source();if(panel&&model)panel.update(model);
      if(bypass){bypass.setAttribute('aria-pressed',String(!!model?.bypass));card.classList.toggle('bypassed',!!model?.bypass);}
      if(fx){
        const size=nodeEditorSizes.get(mirror.source);
        const scale=mirrorPluginScale(fx,size);
        const zoom=fx.offsetWidth?fx.getBoundingClientRect().width/fx.offsetWidth:1;
        const measured=zoom>0&&Math.abs((size?.reportScale??0)-scale*zoom)<.01;
        const width=measured?size.width/zoom:(size?.baseWidth??0)*scale;
        const height=measured?size.height/zoom:(size?.baseHeight??0)*scale;
        face.style.width=Math.max(fx.clientWidth,Math.ceil(width))+'px';
        face.style.height=Math.max(fx.clientHeight,Math.ceil(height))+'px';
        face.style.backgroundSize=width>0&&height>0?width+'px '+height+'px':'contain';
        face.style.backgroundImage=editorFrames.get(mirror.source)??'';
        face.textContent=size?.error??(floatingEditors.has(mirror.source)?'Open in a separate window':'');
      }
    },
    activity(status){
      const model=source(),reading=status.levels?.[mirror.source];
      const off=status.bypassed?.[mirror.source];
      if(bypass&&off!==undefined){
        bypass.setAttribute('aria-pressed',String(off));card.classList.toggle('bypassed',off);
      }
      if(model&&reading)panel?.showActivity?.(model,reading,status.rendered,performance.now(),status.ports?.[mirror.source]);
    }
  };
}
function mirrorPluginScale(slot,size){
  return size?.baseWidth&&size.baseHeight?bounded(Math.min(slot.clientWidth/size.baseWidth,slot.clientHeight/size.baseHeight),.25,1):1;
}
function mirrorPluginItems(baseScale){
  if(runtimeMirrors?.warmSources)return runtimeMirrors.warmSources.map(id=>({id,prewarm:true}));
  if(document.hidden||document.querySelector('dialog[open]'))return [];
  const box=sharinganRuntime?document.documentElement:$('surfaceCanvas');
  const rect=node=>{
    const b=node.getBoundingClientRect();return [b.left,b.top,b.right,b.bottom].map(v=>Math.round(v*devicePixelRatio));
  };
  const slots=[...document.querySelectorAll('.mirrorPlugin')].filter(el=>el.getClientRects().length);
  slots.sort((a,b)=>Number(b.dataset.mirror===preferredMirror)-Number(a.dataset.mirror===preferredMirror));
  const items=[],ids=new Set();
  for(const slot of slots){
    const id=slot.dataset.source;if(ids.has(id)||floatingEditors.has(id))continue;
    const area=rect(slot),bounds=rect(slot.firstElementChild),clip=intersectEditorRect(area,rect(box));
    if(!clip)continue;
    const card=slot.closest('.widget');
    const occluders=[...card.parentElement.children].slice([...card.parentElement.children].indexOf(card)+1)
      .filter(el=>el.matches('.widget'));
    for(const el of [graphMenu,$('notice'),$('library')?.matches('.open')?$('library'):null])if(el&&!el.hidden&&el.getClientRects().length)occluders.push(el);
    const cuts=occluders.map(rect).map(b=>intersectEditorRect(clip,b)).filter(Boolean);
    const zoom=slot.getBoundingClientRect().width/slot.offsetWidth;
    items.push({id,bounds,clip,cuts,bypassed:!!state.chain.find(s=>s.id===id)?.bypass,panelScale:bounded(mirrorPluginScale(slot,nodeEditorSizes.get(id))*zoom/baseScale,.25,4),
      capturePreview:performance.now()>=(frameCapture.get(id)?.next??0)});
    ids.add(id);
  }
  return items;
}

async function startSharinganRuntime(){
  document.body.classList.add('mirrorRuntime');
  const stage=el('div','','mirrorStage');document.body.append(stage);
  state=await request('ready');
  const entries=(state.patch.mirrors??[]).map(m=>{
    const card=el('section','','widget'),title=el('div','','widgetTitle');card.append(title);stage.append(card);
    const view=createSharingan(card,m);return {m,card,title,view};
  });
  function layout(){
    if(!entries.length)return;
    const rects=entries.map(e=>e.m.bounds);
    const x=Math.min(...rects.map(r=>r.x)),y=Math.min(...rects.map(r=>r.y));
    const width=Math.max(...rects.map(r=>r.x+r.width))-x,height=Math.max(...rects.map(r=>r.y+r.height))-y;
    const scale=Math.min(innerWidth/width,innerHeight/height);
    canvasViews.panel.scale=scale;stage.style.transform='scale('+scale+')';
    for(const {m,card,title,view} of entries){
      const r=m.bounds;Object.assign(card.style,{left:(r.x-x)+'px',top:(r.y-y)+'px',width:r.width+'px',height:r.height+'px'});
      const name=view.name();
      title.textContent=m.showName===true?name:'';
      card.setAttribute('aria-label',name);view.update();
    }
    scheduleCanvasEditors();
  }
  const warmSources=[...new Set(entries.map(({m})=>m.source).filter(id=>state.chain.some(s=>s.id===id)))];
  runtimeMirrors={update:layout,activity:status=>entries.forEach(e=>e.view.activity(status)),warmSources};
  layout();window.addEventListener('resize',layout);
  if(warmSources.length){
    const deadline=performance.now()+450;
    do{
      lastCanvasLayout='';
      await syncCanvasEditors(false);
      if(warmSources.every(id=>editorFrames.has(id)||nodeEditorSizes.get(id)?.error))break;
      await new Promise(resolve=>setTimeout(resolve,32));
    }while(performance.now()<deadline);
  }
  await waitForCanvasPaint();
  await request('editorPresented');
  runtimeMirrors.warmSources=null;
  scheduleCanvasEditors();
  let busy=false,nextPatch=0;
  setInterval(async()=>{
    if(busy||document.hidden||!entries.some(e=>modById(e.m.source)))return;busy=true;
    try{
      const status=await request('graphStatus');if(status)runtimeMirrors.activity(status);
      if(performance.now()>nextPatch){
        nextPatch=performance.now()+250;
        const before=state.patch,p=await request('patch');
        if(p&&state.patch===before&&JSON.stringify(before.mods)!==JSON.stringify(p.mods)){state.patch=p;layout();}
      }
    }catch(error){notice(error.message,true);}finally{busy=false;}
  },50);
}
