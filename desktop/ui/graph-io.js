'use strict';

const systemNames={controller:'Controller',analyzer:'Analyzer'};
const signalNames={audio:'Audio',midi:'MIDI',mod:'Modulation',gate:'Gate / Reset',control:'Control Mapping'};
const portSignal={audio:'audio',midi:'midi',tap:'audio',analysis:'audio',value:'mod',target:'mod',parameter:'mod',gate:'gate',reset:'gate',control:'control',mapping:'control'};
let armedChannel=null,cancelWireGesture=null,choosingControlTarget=false;

function systemId(kind){
  let id='@'+kind;
  while(state.chain.some(s=>s.id===id)||modById(id))id+='@';
  return id;
}
function systemKind(id){
  if(!id?.startsWith('@'))return null;
  return Object.keys(systemNames).find(kind=>systemId(kind)===id)??null;
}
function ioItems(kind){return kind==='controller'?controlOutputs():state.patch.analyzers??[];}
function defaultSystemPosition(kind){
  if(kind==='controller')return {x:24,y:168};
  const first=state.patch.controllerPosition??defaultSystemPosition('controller');
  return {x:24,y:Math.min(nodePositionLimit,Math.max(280,first.x<210?first.y+80+Math.max(1,ioItems('controller').length)*24:280))};
}
function targetForControl(id){return !!id && (state.chain.some(n=>n.id===id)||!!builtinControlCatalog[modById(id)?.kind]);}
function setControlTargets(on){
  if(choosingControlTarget===on)return;
  choosingControlTarget=on;
  $('chain').classList.toggle('mappingDrag',on);scheduleCanvasEditors();
}
function clearWireSource(){
  cancelWireGesture?.();sourcePort=null;
  if(armedChannel)clearDropPreviews();
  armedChannel=null;setControlTargets(false);
}
function updateSystemNode(node,kind,port){
  const controller=kind==='controller',side=controller?'output':'input',items=ioItems(kind);
  node.classList.add('systemNode',kind+'Node');
  const title=node.firstElementChild;
  title.querySelector('small').textContent=controller?'Control Output':'Analyzer Input';
  title.querySelector('strong').textContent=systemNames[kind];title.title=systemNames[kind];
  const signature=JSON.stringify(items.map(i=>[i.id,i.name]));
  if(node.dataset.channels===signature)return;
  node.dataset.channels=signature;
  const ports=new Map([...node.querySelectorAll('.port')].map(p=>[p.dataset.channel,p]));
  node.querySelector('.systemEmpty')?.remove();
  let last=title;
  items.forEach((item,i)=>{
    let p=ports.get(item.id),row=p?.previousElementSibling;
    if(!p){row=el('span','','systemChannel');p=port(node.dataset.node,side,controller?'control':'analysis',item.id);}
    ports.delete(item.id);row.textContent=row.title=item.name;
    p.style.top=(45+i*24)+'px';
    p.title=item.name+' · '+signalNames[p.dataset.signal]+' '+(controller?'Output':'Input');
    p.setAttribute('aria-label',p.title);
    if(last.nextElementSibling!==row)last.after(row,p);
    last=p;
  });
  for(const p of ports.values()){
    if(cancelWireGesture)clearWireSource();
    p.previousElementSibling.remove();p.remove();
  }
  if(!items.length)node.append(el('span',controller?'Add a control in the application panel':'Add an analyzer in the application panel','systemEmpty'));
}
function showSystemInspector(box,kind){
  const items=ioItems(kind),isOutput=kind==='controller',card=el('div','','configCard');
  card.append(el('h3',systemNames[kind]),el('p',isOutput?'Drag a control output onto an effect or built-in module to select a parameter.':'Connect an audio output to an analyzer input.','meta'));
  for(const item of items)card.append(action(item.name,()=>editIoItem(item.controlId??item.id)));
  card.append(action('打开应用面板',()=>activateView('panel')));box.append(card);
}
async function editIoItem(id){
  const group=state.patch.controlGroups?.find(g=>g.members.includes(id)),cardId=group?.id??id;
  if(group)selectedChannelId=id;
  setPanelSelection([cardId],cardId);
  if(view==='panel')await renderParams();else await activateView('panel');
  $('surfaceCanvas').querySelector('[data-control="'+CSS.escape(cardId)+'"]')?.scrollIntoView({block:'nearest',inline:'nearest'});
}
function ioWireName(edge){
  if(edge.type==='control')return edge.sourceName+' → '+nodeName(edge.to)+' · '+edge.label;
  if(edge.type==='analysis')return audioOutputName(edge.from,edge.fromPort)+' → '+(state.patch.analyzers?.find(m=>m.id===edge.channel)?.name??'Analyzer');
  return audioOutputName(edge.from,edge.fromPort)+' → '+nodeName(edge.to)+(edge.label?' · '+edge.label:'');
}
function pluginConnections(parent,id){
  function section(title){
    const card=el('section','','configCard pluginConnections'),list=el('ul');
    card.append(el('h3',title),list);parent.append(card);
    return list;
  }
  const inputs=section('Inputs'),outputs=section('Outputs');
  function display(list,peers){
    const rows=[];
    for(const {name,signal,type,count} of peers.values()){
      const row=el('li'),label=el('span',name,'connectionPeer');
      row.dataset.signal=signal;
      row.append(label,el('span',count>1?type+' ×'+count:type,'connectionType'));rows.push(row);
    }
    list.replaceChildren(...(rows.length?rows:[el('li','No connections','meta')]));
  }
  function refresh(){
    const incoming=new Map(),outgoing=new Map();
    for(const edge of graphEdges()){
      if(edge.to!==id && edge.from!==id)continue;
      const input=edge.to===id,peer=input?edge.from:edge.to,peers=input?incoming:outgoing;
      const signal=portSignal[edge.out??'audio'];
      const key=JSON.stringify([peer,signal,edge.channel??'',edge.fromPort??0]);
      const seen=peers.get(key);
      if(seen){++seen.count;continue;}
      let name=nodeName(peer,' - '),type=signalNames[signal];
      if(edge.type==='control')name+=' · '+edge.sourceName;
      else if(edge.type==='analysis'){
        const meter=state.patch.analyzers.find(a=>a.id===edge.channel);
        name+=' · '+meter.name;type='Audio Tap';
      }else if(edge.type==='listen')type='Audio Tap';
      else if(input && signal==='audio'){
        const port=outputLabels(modById(peer))[edge.fromPort??0];
        if(port)name+=' · '+port;
      }
      peers.set(key,{name,signal,type,count:1});
    }
    display(inputs,incoming);display(outputs,outgoing);
  }
  refresh();return refresh;
}
function showIoWire(box,edge){
  const card=el('div','','configCard');box.append(card);
  card.append(el('h3',edge.type==='control'?'Control Mapping':'Analyzer Tap'),el('p',ioWireName(edge)));
  if(edge.type==='control'){
    const m=state.patch.controls.find(c=>c.id===(edge.controlId??edge.channel))?.maps.find(m=>m.node===edge.to&&m.key===edge.key);
    if(m)card.append(el('p',currentText(m.low*100)+'% → '+currentText(m.high*100)+'%','meta'));
  }
  card.append(action('在应用面板编辑',()=>editIoItem(edge.controlId??edge.channel)),action('Disconnect',disconnect));
}
async function chooseMappedParameter(channel,node,x,y,modSource=null,existing=null,parameterButton=null){
  clearWireSource();updateWireHint();closeGraphMenu();
  const port=modSource?null:controlOutput(channel);
  const c=modSource?modById(modSource):panelItem(state.patch,port?.controlId);
  if(!c||!targetForControl(node))return;
  const session=state,menu=el('div','','graphMenu parameterMenu');graphMenu=menu;
  if(modSource)menu.dataset.modSource=modSource;else menu.dataset.channel=channel;
  menu.dataset.node=node;
  menu.setAttribute('role','dialog');menu.setAttribute('aria-label','Select a Mapping Target');
  const title=el('strong',existing?nodeName(node,' - '):(port?.name??c.name)+' → '+nodeName(node)),search=el('input','','parameterSearch'),list=el('div','','parameterChoices');
  title.title=title.textContent;search.type='search';search.placeholder='Search parameters';search.setAttribute('aria-label','Search parameters');
  list.append(el('p','Loading parameters…','meta'));menu.append(title,search,list);document.body.append(menu);
  function place(){
    menu.style.left=bounded(x,4,innerWidth-menu.offsetWidth-4)+'px';
    menu.style.top=bounded(y,4,innerHeight-menu.offsetHeight-4)+'px';scheduleCanvasEditors();
  }
  const valid=()=>menu===graphMenu&&session===state;
  let all=[],limit=80;
  const used=new Set(modSource?(state.patch.modRoutes??[]).filter(r=>r.from===modSource&&r.to===node).map(r=>r.key)
    :c.maps.filter(m=>m.node===node).map(m=>m.key));
  function dismiss(){
    closeGraphMenu();
    if(parameterButton){parameterButton(existing.key)?.focus({preventScroll:true});return;}
    const src=modSource?$('chain').querySelector('[data-node="'+CSS.escape(modSource)+'"] .port.output[data-port=value]'):
      $('chain').querySelector('.port.output[data-channel="'+CSS.escape(channel)+'"]');
    (src??$('chain')).focus({preventScroll:true});
  }
  async function bind(param){
    if(!valid()||used.has(param.key))return;
    dismiss();
    if(modSource){
      await editInspector(p=>{
        const routes=p.modRoutes??=[];
        if(routes.some(r=>r.from===modSource&&r.to===node&&r.key===param.key))return false;
        if(existing){
          const r=routes.find(r=>r.from===modSource&&r.to===node&&r.key===existing.key);
          if(!r)return false;r.key=param.key;r.label=param.name;
        }else routes.push({from:modSource,to:node,key:param.key,label:param.name,depth:defaultModDepth(node,param.key)});
      });
      if(parameterButton && document.activeElement===document.body)parameterButton(param.key)?.focus({preventScroll:true});
      return;
    }
    await commit(p=>{
      const control=p.controls.find(n=>n.id===c.id);
      if(!control||!targetForControl(node))throw Error('The control or target node has been removed.');
      if(!control.maps.some(m=>m.node===node&&m.key===param.key))control.maps.push({node,key:param.key,label:param.name,low:0,high:1,...(c.type==='vector'?{output:port.output}:{})});
    },c.id);
  }
  function fill(){
    const query=search.value.trim().toLocaleLowerCase(),matches=all.filter(p=>(p.name+' '+p.key).toLocaleLowerCase().includes(query));
    list.replaceChildren();
    for(const p of matches.slice(0,limit)){
      const b=action('',()=>bind(p));b.dataset.key=p.key;b.disabled=used.has(p.key);
      b.append(el('span',p.name||p.key));b.title=p.name+' · '+p.key;
      if(b.disabled)b.append(el('small','Mapped'));
      list.append(b);
    }
    if(matches.length>limit)list.append(action('Show More Parameters',()=>{
      const at=limit;limit+=80;fill();list.children[at]?.focus();
    }));
    if(!matches.length)list.append(el('p',query?'No matching parameters':'This node has no mappable parameters','meta'));
    place();
  }
  search.oninput=()=>{limit=80;list.scrollTop=0;fill();};
  menu.onkeydown=e=>{
    if(e.isComposing)return;
    if(e.key==='Escape'){e.preventDefault();e.stopPropagation();dismiss();return;}
    if(e.key==='Tab')return;
    const buttons=[...list.querySelectorAll('button:enabled')],i=buttons.indexOf(document.activeElement);
    if(e.key==='ArrowDown'||e.key==='ArrowUp'){
      e.preventDefault();buttons[e.key==='ArrowDown'?Math.min(i+1,buttons.length-1):Math.max(0,i-1)]?.focus();
    }else if(e.key==='Enter'&&e.target===search){e.preventDefault();buttons[0]?.click();}
  };
  menu.onfocusout=e=>{if(e.relatedTarget && !menu.contains(e.relatedTarget) && valid())closeGraphMenu();};
  place();search.focus({preventScroll:true});
  try{all=await destinationParameters(node,!!modSource);if(modSource)all=all.filter(p=>p.automatable!==false);if(valid())fill();}
  catch(error){if(valid()){list.replaceChildren(el('p',error.message,'meta'));place();}}
}
