'use strict';

const modKinds={
  sampler:{name:'Sampler',group:'Samplers',audio:true,sampler:true,knobs:['sampleGain','tune','velocityAmount']},
  tinySampler:{name:'Tiny Sampler',group:'Samplers',audio:true,sampler:true,knobs:['sampleGain']},
  textModulator:{name:'Text Modulator',group:'Modulation Utilities',knobs:['glide','chaos']},
  invert:{name:'Invert',group:'Modulation Utilities',knobs:[]},
  trigger:{name:'Trigger',group:'Triggers',knobs:[]},
  adsr:{name:'ADSR',group:'Envelopes',knobs:['attack','decay','sustain','release']},
  ad:{name:'AD',group:'Envelopes',knobs:['attack','decay']},ar:{name:'AR',group:'Envelopes',knobs:['attack','release']},
  segments:{name:'Segments',group:'Envelopes',knobs:['duration'],curve:true},
  spectrumFollower:{name:'Spectrum Follower',group:'Envelopes',audioTap:true,knobs:['attack','spectrumRelease']},
  follower:{audioTap:true,name:'Follower',group:'Envelopes',knobs:['followerSmooth','threshold','hysteresis','hold']},
  lfo:{name:'LFO',group:'LFO',knobs:['rate','phase']},curves:{name:'Curves',group:'LFO',knobs:['rate','phase'],curve:true},
  wavetable:{name:'Wavetable LFO',group:'LFO',knobs:['rate','phase','index']},
  sh:{name:'Sample & Hold LFO',group:'LFO',knobs:['rate','smooth']},
  random:{name:'Random',group:'LFO',knobs:['randomSlew','correlation','amount']},
  chebyshev:{name:'Chebyshev',group:'Shaper',knobs:['order']},
  distortion:{name:'Distortion',group:'Shaper',knobs:['drive']},
  hardClip:{name:'Hard Clip',group:'Shaper',knobs:['drive']},
  quantizer:{name:'Quantizer',group:'Shaper',knobs:['stepDb']},
  wavefolder:{name:'Wavefolder',group:'Shaper',knobs:['drive']},
  transfer:{name:'Transfer',group:'Shaper',curve:true,knobs:['transferDrive']},
  curve:{name:'Curve',group:'Shaper',curve:true,knobs:[]},
  utility:{name:'Utility',group:'Audio Utilities',audio:true,knobs:['volumeDb','gainDb','pan','stereoWidth']},
  gain:{name:'VCA',group:'Audio Utilities',audio:true,knobs:['gainDb']},
  msSplit:{name:'MS Split',group:'Audio Utilities',audio:true,split:true,knobs:[]},
  lrSplit:{name:'LR Split',group:'Audio Utilities',audio:true,split:true,knobs:[]},
  bandSplit:{name:'Freq Band Split',group:'Audio Utilities',audio:true,split:true,knobs:[]},
  audioMixer:{name:'Audio Mixer',group:'Mixers',audio:true,mixer:true,knobs:[]},modMixer:{name:'Modulation Mixer',group:'Mixers',mixer:true,knobs:[]}
};
const modDragType='application/x-snapshot-modulator';
const portNames={audio:'Audio',midi:'MIDI',value:'Modulation',target:'Modulation Target',parameter:'Parameter Modulation',mapping:'Control Mapping',tap:'Audio Tap',gate:'Gate',reset:'Gate / Reset'};
let selectedMod=null,sourceKind='audio',modShelfOpen=false;
function hasAudioPorts(kind){return modKinds[kind]?.audio || shaperIds.includes(kind);}
function outputLabels(m){
  if(m?.kind==='msSplit')return ['Mid','Side'];
  if(m?.kind==='lrSplit')return ['Left','Right'];
  if(m?.kind!=='bandSplit')return [];
  const cuts=m.cuts??[250,2500];
  return Array.from({length:cuts.length+1},(_,i)=>i===0?'Below '+frequencyText(cuts[0]):i===cuts.length?'Above '+frequencyText(cuts[i-1]):frequencyText(cuts[i-1])+' – '+frequencyText(cuts[i]));
}
function audioOutputName(id,port=0){
  const label=outputLabels(modById(id))[port];
  return nodeName(id)+(label?' · '+label:'');
}
function setAudioSource(item,key,id,port=0){
  item[key]=id;
  if(port)item[key+'Port']=port;else delete item[key+'Port'];
}
function audioSourceField(parent,label,key,lookup,fallback=''){
  const select=selectField(parent,label);
  select.dataset.param=key;
  bindOptionReset(select,JSON.stringify([fallback,0]));
  select.onchange=act(()=>{
    const [id,port]=JSON.parse(select.value);
    return editInspector(p=>setAudioSource(lookup(p),key,id,port),{field:select});
  });
  return (item=lookup(state.patch))=>{
    const ids=['IN',...state.chain.map(n=>n.id),...(state.patch.mods??[]).filter(m=>hasAudioPorts(m.kind)).map(m=>m.id)];
    const choices=[[JSON.stringify(['',0]),'Disconnected']];
    for(const id of ids){
      const n=Math.max(1,outputLabels(modById(id)).length);
      for(let i=0;i<n;++i)choices.push([JSON.stringify([id,i]),audioOutputName(id,i)]);
    }
    syncModOptions(select,choices);
    select.value=JSON.stringify([item[key]??fallback,item[key+'Port']??0]);
  };
}
function modById(id,p=state.patch){return p?.mods?.find(m=>m.id===id);}
function triggerSource(m,p=state.patch){return m.gates?.find(id=>modById(id,p)?.kind==='trigger');}
function modDefaults(kind){
  const m={kind,name:modKinds[kind].name,gates:[]};
  if(shaperIds.includes(kind)){
    if(kind==='curve'||kind==='transfer')m.points=[{x:0,y:0,bend:0},{x:1,y:1,bend:0}];
  }else if(modKinds[kind].curve){
    const pairs=kind==='segments'?[[0,0],[.16,1],[.62,.55],[1,0]]:[[0,0],[.36,.3],[.62,1],[1,0]];
    m.points=pairs.map(([x,y])=>({x,y,bend:0}));m.loopStart=1;m.loopEnd=2;
  }
  if(modKinds[kind].audioTap)m.listen='IN';
  if(kind==='spectrumFollower')Object.assign(m,{lowHz:45,highHz:120,attack:10,release:160,mode:'level',floorDb:-48,ceilingDb:-12});
  if(kind==='random')Object.assign(m,{bipolar:false,slew:0,correlation:0,amount:1});
  if(kind==='textModulator')Object.assign(m,{text:'雨落雨落，风9',glide:0,chaos:0,seed:1,algorithmVersion:1});
  if(kind==='trigger')Object.assign(m,{mode:'free',unit:'beat',beats:1,rate:1});
  if(kind==='bandSplit')m.cuts=[250,2500];
  return m;
}
function updateNodeTrace(host,m){
  const signature=JSON.stringify([m.kind,m.mode,m.attack,m.decay,m.sustain,m.release,m.wave,m.index,m.phase,m.bipolar,m.order,m.stepDb,m.driveDb,m.slew,m.correlation,m.amount]);
  if(host.dataset.signature===signature)return;
  host.dataset.signature=signature;
  const trace=modTrace(m,defaultPanelPaint,m.phase??0);
  if(modKinds[m.kind].group==='LFO'&&m.bipolar===false)trace.querySelector('.traceAxis').setAttribute('d','M2 29 H104');
  const svg=host.firstElementChild;
  if(!svg){host.append(trace);return;}
  // Keep the live sweep attached while editing the underlying waveform.
  const live=svg.querySelector('.liveScopeLayer');
  for(const child of [...svg.children])if(child!==live)child.remove();
  for(const child of [...trace.children])svg.insertBefore(child,live);
}

// Illustrative settings for the library artwork only. New nodes use modDefaults.
const shelfShaperExamples={
  chebyshev:{order:3},distortion:{driveDb:15},hardClip:{driveDb:9.5},
  quantizer:{stepDb:-10},wavefolder:{driveDb:13},
  transfer:{points:[{x:0,y:0},{x:.27,y:.8},{x:.65,y:.24},{x:1,y:1}]},
  curve:{points:[{x:0,y:0,bend:-.35},{x:.45,y:.73,bend:-.4},{x:1,y:1}]}
};
function moduleShelfPreview(kind,spec){
  if(shelfShaperExamples[kind]){
    const model={kind,...shelfShaperExamples[kind]},svg=modTrace(model);
    svg.classList.add('shelfPreview','shaperPreview');
    svg.setAttribute('viewBox','-2 -1 110 34');
    svg.querySelector('.traceAxis').setAttribute('d','M2 16 H104 M53 3 V29');
    for(const point of model.points?.slice(1,-1)??[])
      facePart(svg,'circle',{cx:2+point.x*102,cy:29-point.y*26,r:2.5,class:'shelfCurvePoint'});
    return svg;
  }
  if(!spec.audio&&!spec.mixer)return modTrace(modDefaults(kind));
  const svg=document.createElementNS(svgNS,'svg');
  faceAttrs(svg,{viewBox:'0 0 106 32',class:'shelfPreview','aria-hidden':'true',fill:'none',
    stroke:'currentColor','stroke-width':1.8,'stroke-linecap':'round','stroke-linejoin':'round'});
  facePart(svg,'use',{href:'icons/module-previews.svg#'+kind,width:106,height:32});
  return svg;
}
function appendModShelf(parent,term){
  const groupAliases={Samplers:'采样器 音频播放',Triggers:'触发',Envelopes:'包络',LFO:'低频振荡器',Shaper:'整形 波形塑形',Mixers:'混音', 'Audio Utilities':'音频工具','Modulation Utilities':'调制工具 反转 相反'};
  const matches=Object.entries(modKinds).filter(([key,s])=>(s.name+' '+s.group+' '+groupAliases[s.group]+' '+(key==='textModulator'?'文字 文本 ':'')+key+' Built-in Modules 内置组件').toLowerCase().includes(term));
  if(!matches.length)return;
  const area=el('details','','builtins');area.open=!!term||modShelfOpen;
  const summary=el('summary');summary.append(icon('chevron-right'),el('strong','Built-in Modules'),el('small',String(matches.length)));
  area.append(summary);area.ontoggle=()=>{if(!term&&area.isConnected)modShelfOpen=area.open;};
  for(const group of Object.keys(groupAliases)){
    const items=matches.filter(([,spec])=>spec.group===group);if(!items.length)continue;
    const grid=el('div','','modShelfGrid');area.append(el('h3',group),grid);
    for(const [kind,spec] of items){
      const b=el('button','','modTile');b.draggable=true;b.dataset.kind=kind;
      b.setAttribute('aria-label','添加 '+spec.name);b.title='添加 '+spec.name;
      b.append(moduleShelfPreview(kind,spec),el('span',spec.name));b.onclick=act(()=>addMod(kind));
      b.ondragstart=e=>{e.dataTransfer.setData(modDragType,kind);e.dataTransfer.effectAllowed='copy';};
      b.ondragend=()=>$('chain').classList.remove('dropActive');grid.append(b);
    }
  }
  parent.append(area);
}
async function addMod(kind,point){
  if(!Object.hasOwn(modKinds,kind))return;
  const id=crypto.randomUUID();mapRenderer?.viewport.capture();
  await commit(p=>{
    const mods=p.mods??=[],mod={...modDefaults(kind),id};let pos=point;
    // The graph may have been closed while a previous edit was being saved.
    if(!pos&&(!mapRenderer||!$('chain').clientWidth))pos=nodePlacement({x:camera.x+24,y:camera.y+152});
    if(!pos){
      const world=$('chain').querySelector('.graphWorld'),{width,height}=mapRenderer.measureMod(mod);
      const nodes=[...world.querySelectorAll('.patchNode')],gap=16;
      const columns=Math.max(1,Math.floor(($('chain').clientWidth/camera.scale-gap)/(width+gap)));
      const first=nodePlacement({x:camera.x+24,y:camera.y+152},width,height);
      let y=first.y;
      while(!pos){
        let nextY=y+height+gap;
        for(let col=0;col<columns;col++){
          const cell=nodePlacement({x:first.x+col*(width+gap),y},width,height);
          const hits=nodes.filter(n=>cell.x<n.offsetLeft+n.offsetWidth+gap&&cell.x+width+gap>n.offsetLeft&&
            cell.y<n.offsetTop+n.offsetHeight+gap&&cell.y+height+gap>n.offsetTop);
          if(!hits.length||y>=nodePositionLimit-height){pos=cell;break;}
          nextY=Math.min(nextY,...hits.map(n=>n.offsetTop+n.offsetHeight+gap+gridStep));
        }
        y=nextY;
      }
    }
    mods.push(mod);p.positions[id]=pos;
    if(kind==='sampler')(p.midiLinks??=[]).push({from:'IN',to:id});
  });
  if(!modById(id))return;
  selectNodes([id],id);renderPatch();await renderParams();$('library').classList.remove('open');
  if(view==='map'){
    $('chain').focus({preventScroll:true});
    $('chain').querySelector('.patchNode.selected')?.scrollIntoView({block:'nearest',inline:'nearest'});
  }
}
function graphEdges(){
  const p=state.patch,edges=[],outgoing=new Map(),incoming=new Map();
  for(const link of p.links){
    const out=outgoing.get(link.from)??0,into=incoming.get(link.to)??0;
    outgoing.set(link.from,out+1);incoming.set(link.to,into+1);
    // Fan parallel branches apart so their individual wires can be selected even on the same grid row.
    const rank=Math.max(out,into),bend=rank?(rank%2?-1:1)*Math.min(104,32*Math.ceil(rank/2)):0;
    edges.push({...link,bend,audioIndex:edges.length});
  }
  for(const link of p.midiLinks??[])edges.push({...link,type:'midi',out:'midi',input:'midi'});
  for(const m of p.mods??[]){
    if(modKinds[m.kind]?.audioTap&&m.listen!=='')edges.push({from:m.listen??'IN',to:m.id,fromPort:m.listenPort,type:'listen',out:'audio',input:'tap'});
    const driver=triggerSource(m,p);
    for(const id of driver?[driver]:m.gates??[])if(modById(id,p))edges.push({from:id,to:m.id,type:'gate',out:'gate',input:'reset'});
  }
  const parallelMods=new Map();
  for(const r of p.modRoutes??[]){
    const fixed=inputMapping(modById(r.to,p)?.kind);
    const input=fixed&&fixed.key!==r.key?'parameter':'target';
    const pair=JSON.stringify([r.from,r.to,input]),i=parallelMods.get(pair)??0;
    parallelMods.set(pair,i+1);
    edges.push({...r,type:'mod',out:'value',input,bend:(i%2?1:-1)*Math.ceil(i/2)*18});
  }
  const controller=systemId('controller'),analyzer=systemId('analyzer');
  for(const c of p.controls){
    const count=new Map();
    for(const m of c.maps){
      const i=count.get(m.node)??0;count.set(m.node,i+1);
      const bend=i===0?0:(i%2?1:-1)*Math.ceil(i/2)*18;
      edges.push({from:controller,to:m.node,type:'control',out:'control',input:'mapping',controlId:c.id,channel:c.type==='vector'?vectorPortId(c,m.output,p):c.id,
        sourceName:c.type==='vector'?c.name+' · '+vectorChannels(c)[m.output]:c.name,key:m.key,label:m.label||m.key,bend});
    }
  }
  for(const m of p.analyzers??[])if(m.source)edges.push({from:m.source,fromPort:m.sourcePort,to:analyzer,type:'analysis',out:'audio',input:'analysis',channel:m.id});
  return edges;
}
function edgeKey(e){return JSON.stringify([e.from,e.to,e.type??'',e.key??'',e.channel??'',e.fromPort??0]);}
function removeGraphEdge(p,e){
  if(!e.type)p.links=p.links.filter(l=>edgeKey(l)!==edgeKey(e));
  else if(e.type==='midi')p.midiLinks=p.midiLinks.filter(l=>l.from!==e.from||l.to!==e.to);
  else if(e.type==='control'){
    const c=p.controls.find(c=>c.id===(e.controlId??e.channel));if(c)c.maps=c.maps.filter(m=>m.node!==e.to || m.key!==e.key);
  }
  else if(e.type==='analysis'){
    const m=p.analyzers?.find(m=>m.id===e.channel);if(m?.source===e.from)setAudioSource(m,'source','');
  }
  else if(e.type==='listen')setAudioSource(modById(e.to,p),'listen','');
  else if(e.type==='gate'){const m=modById(e.to,p);m.gates=m.gates.filter(id=>id!==e.from);}
  else p.modRoutes=p.modRoutes.filter(r=>!(r.from===e.from&&r.to===e.to&&r.key===e.key));
}
async function connectModPorts(from,to,out,input,fromPort){
  if(out==='audio'&&input==='tap')return commit(p=>{setAudioSource(modById(to,p),'listen',from,fromPort);});
  if(out==='gate'&&input==='reset')return commit(p=>{
    const m=modById(to,p),clock=modById(from,p)?.kind==='trigger';
    m.gates=m.gates.filter(id=>modById(id,p)?.kind!=='trigger');
    if(!m.gates.includes(from))m.gates.push(from);
    if(!clock && modKinds[m.kind].group==='LFO' && m.kind!=='random')m.phaseMode='reset';
  });
  throw Error('These ports use different signal types.');
}
function inputMapping(kind){
  if(kind==='gain')return {key:'amplitude',label:'Amplitude CV'};
  if(kind==='invert')return {key:'input',label:'Modulation Input'};
  if(kind==='modMixer')return {key:'mix',label:'Mixer Input'};
  if(shaperIds.includes(kind))return {key:'input',label:'Shaper Input'};
  return null;
}
function defaultModDepth(to,key){return inputMapping(modById(to)?.kind)?.key===key?1:.25;}
function numberField(parent,name,read,min,max,change,defaultValue,unit=''){
  const field=inputField(parent,unit?'':name,'number',currentText(read()));field.min=min;field.max=max;
  if(unit){
    field.setAttribute('aria-label',name);
    const suffix=el('span',unit);suffix.setAttribute('aria-hidden','true');
    field.parentElement.classList.add('unitField');field.parentElement.append(suffix);
  }
  liveField(field,()=>decimalValue(field),v=>change(v,field),()=>currentText(read()),name+' must be between '+min+' and '+max+'.',{value:read,defaultValue});
  return field;
}
function saveDepth(from,to,key,depth,field){
  if(!from||!key||!Number.isFinite(depth)||Math.abs(depth)>1)throw Error('Choose a source, a target parameter and a depth between −100% and +100%.');
  return editInspector(p=>{
    const old=p.modRoutes?.find(r=>r.from===from&&r.to===to&&r.key===key);
    if(!old||old.depth===depth)return false;old.depth=depth;
  },{field});
}
function showModWire(box,edge){
  const card=el('div','','configCard');box.append(card);
  const titles={listen:'Audio Tap',gate:'Gate Trigger',mod:'Parameter Modulation'};
  card.append(el('h3',titles[edge.type]),el('p',audioOutputName(edge.from,edge.fromPort)+' → '+nodeName(edge.to)));
  if(edge.type==='mod'){
    card.append(el('p',edge.label||edge.key,'meta'));
    const route=()=>state.patch.modRoutes.find(r=>r.from===edge.from&&r.to===edge.to&&r.key===edge.key);
    numberField(card,'Depth (%)',()=>100*(route()?.depth??edge.depth),-100,100,(v,field)=>saveDepth(edge.from,edge.to,edge.key,v/100,field),()=>100*defaultModDepth(edge.to,edge.key));
  }
  card.append(action('Disconnect',disconnect));
}
let builtinControlCatalog={};
function builtinParameters(mod){
  return (builtinControlCatalog[mod.kind]??[]).flatMap(spec=>{
    const items=spec.scale==='point'?mod.points:spec.scale==='cut'?mod.cuts:null;
    return items?items.map((_,i)=>({...spec,key:spec.key+(i+1),name:spec.name+' '+(i+1),element:i})):spec;
  });
}
function destinationParameters(id,modulation=false){
  const mod=modById(id);
  if(mod){
    const params=builtinParameters(mod);
    return Promise.resolve(modulation&&modKinds[mod.kind].audio&&!modKinds[mod.kind].sampler?[]:params);
  }
  return request('parameters',{index:state.chain.findIndex(s=>s.id===id)});
}
function existingModEditor(parent,id){
  const card=el('div','','configCard');card.dataset.mapping='';parent.append(card);
  card.append(el('h3','Mappings'));
  const groups=new Map(),entries=new Map(),names=new Map();
  const parameterNames=list=>new Map(list.map(p=>[p.key,p.name]));
  const identity=(from,to,key)=>JSON.stringify([from,to,key]);
  function displayName({to,key,label}){
    const fixed=inputMapping(modById(to)?.kind);
    const stored=label||(fixed?.key===key?fixed.label:'');
    if(stored)return stored;
    if(!names.has(to)){
      names.set(to,new Map());
      destinationParameters(to).then(list=>{
        names.set(to,parameterNames(list));if(card.isConnected)refresh();
      }).catch(()=>{}); // A missing plug-in may have only its saved parameter key.
    }
    return names.get(to).get(key)||key;
  }
  function makeEntry({from,to,key}){
    const row=el('div','','modBinding'),fixed=inputMapping(modById(to)?.kind)?.key===key;
    const parameter=action('',()=>{
      const bounds=parameter.getBoundingClientRect();
      return chooseMappedParameter(null,to,bounds.left,bounds.bottom,from,{key},
        newKey=>entries.get(identity(from,to,newKey))?.parameter);
    });
    parameter.className='mappingParameter';parameter.disabled=!!fixed;
    if(!fixed)parameter.setAttribute('aria-haspopup','dialog');
    row.append(parameter);
    const read=()=>(state.patch.modRoutes??[]).find(r=>r.from===from&&r.to===to&&r.key===key);
    const depth=numberField(row,'Depth (%)',()=>100*(read()?.depth??0),-100,100,
      (v,input)=>saveDepth(from,to,key,v/100,input),()=>100*defaultModDepth(to,key),'%');
    row.append(button('Remove Modulation','trash-2',()=>editInspector(p=>removeGraphEdge(p,{from,to,key,type:'mod'}))));
    return {row,parameter,depth};
  }
  function refresh(){
    const routes=(state.patch.modRoutes??[]).filter(r=>r.from===id||r.to===id);
    const active=new Set(routes.map(r=>identity(r.from,r.to,r.key)));
    for(const [key,e] of entries)if(!active.has(key)){e.row.remove();entries.delete(key);}
    const rowCounts=new Map();card.hidden=!routes.length;
    for(const route of routes){
      const {from,to,key}=route,index=rowCounts.get(to)??0;
      let group=groups.get(to);
      if(!group){
        const section=el('section','','mappingGroup'),heading=el('h4'),rows=el('div','','mappingRows');
        section.append(heading,rows);card.append(section);
        group={section,heading,rows};groups.set(to,group);
      }
      if(!index)group.heading.textContent=nodeName(to,' - ');
      const routeId=identity(from,to,key);
      let entry=entries.get(routeId);
      if(!entry){entry=makeEntry(route);entries.set(routeId,entry);}
      const next=group.rows.children[index];
      if(next!==entry.row)group.rows.insertBefore(entry.row,next??null);
      rowCounts.set(to,index+1);
      const name=displayName(route);
      entry.parameter.textContent=name;
      entry.parameter.title=entry.parameter.disabled?name:'Choose Target Parameter · '+name;
      if(document.activeElement!==entry.depth)entry.depth.value=currentText(route.depth*100);
    }
    for(const [to,group] of groups)if(!rowCounts.has(to)){group.section.remove();groups.delete(to);}
  }
  refresh();return refresh;
}
function editMod(box,m){
  const head=el('div','','configCard modHead');box.append(head);
  const name=inputField(head,'Node Name','text',m.name);name.maxLength=64;
  head.append(button('移除组件','trash-2',()=>deleteGraphNodes([m.id])));
  liveField(name,()=>name.value.trim()||null,v=>editInspector(p=>{
    const item=modById(m.id,p);if(item.name===v)return false;item.name=v;
  },{field:name}),()=>modById(m.id)?.name??'','Enter a node name.');
  const points=mapRenderer?.pointSettings(m.id);
  if(points)box.append(points);
  const triggers=mapRenderer?.triggerSettings(m.id);
  if(triggers)box.append(triggers);
  refreshInspectorValues=existingModEditor(box,m.id);
}
let pollingMods=false;
setInterval(async()=>{
  if(pollingMods||document.hidden||!state.patch)return;
  const panel=panelRenderer,map=mapRenderer,session=state,patch=state.patch;
  if(!panel?.hasMeters&&!panel?.hasMirrors&&!map?.hasSignals())return;
  pollingMods=true;
  try{
    if(panel?.hasMeters){
      const revision=liveControlRevision,meters=await request('panelMeters');
      if(meters&&state.patch===patch&&panelRenderer===panel)panel.showMeters(meters,revision);
    }
    if((map?.hasSignals()||panel?.hasMirrors) && state===session && mapRenderer===map){
      const requestedPatch=state.patch;
      const status=await request('graphStatus');
      // The host drains the scope samples on read. Keep samples for surviving
      // nodes during knob edits, but only apply indexed cable data to its layout.
      if(status&&!document.hidden&&mapRenderer===map&&state===session){map?.showActivity(status,state.patch===requestedPatch);if(panelRenderer===panel)panel?.showMirrors(status);}
    }
  }catch(ex){notice(ex.message,true);}finally{pollingMods=false;}
},40);

document.addEventListener('visibilitychange',()=>{if(document.hidden)mapRenderer?.clearActivity();});
