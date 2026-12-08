'use strict';

const systemNames={controller:'Controller',analyzer:'Analyzer'};
const signalNames={audio:'Audio',midi:'MIDI',mod:'Modulation',gate:'Gate / Reset',control:'Control Mapping'};
const portSignal={audio:'audio',midi:'midi',tap:'audio',analysis:'audio',scope:'mod',value:'mod',target:'mod',parameter:'mod',gate:'gate',reset:'gate',control:'control',mapping:'control'};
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
function ioItems(kind){return kind==='controller'?controlOutputs():[...(state.patch.analyzers??[]),...(state.patch.panelWidgets??[]).filter(w=>w.kind==='modulationScope')];}
function defaultSystemPosition(kind){
  if(kind==='controller')return {x:24,y:168};
  const first=state.patch.controllerPosition??defaultSystemPosition('controller');
  return {x:24,y:Math.min(nodePositionLimit,Math.max(280,first.x<210?first.y+80+Math.max(1,ioItems('controller').length)*24:280))};
}
function targetForControl(id){return !!id && (state.chain.some(n=>n.id===id)||!!modById(id));}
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
    if(!p){row=el('span','','systemChannel');p=port(node.dataset.node,side,controller?'control':item.kind==='modulationScope'?'scope':'analysis',item.id);}
    ports.delete(item.id);row.textContent=row.title=item.name;
    p.style.setProperty('--port-row',i);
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
  card.append(el('h3',systemNames[kind]),el('p',isOutput?'Drag a control output onto an effect or built-in module to select a parameter.':'Connect audio and modulation outputs to their matching inputs.','meta'));
  for(const item of items)card.append(action(item.name,()=>editIoItem(item.controlId??item.id)));
  card.append(action('Open Panel',()=>activateView('panel')));box.append(card);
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
  if(edge.type==='scope')return sourcePortLabel(edge.from,edge.fromPort)+' → '+(panelItem(state.patch,edge.channel)?.name??'Modulation Scope');
  if(edge.type==='mod')return sourcePortLabel(edge.from,edge.fromPort)+' → '+nodeName(edge.to)+(edge.label?' · '+edge.label:'');
  if(edge.type==='midi')return sourcePortLabel(edge.from,edge.fromPort,'midiOutputs')+' → '+nodeName(edge.to);
  if(edge.type==='gate'){
    const target=gateInputLabel(edge);
    return sourcePortLabel(edge.from,edge.fromPort,'gates')+' → '+nodeName(edge.to)+(target?' · '+target:'');
  }
  return audioOutputName(edge.from,edge.fromPort)+' → '+audioInputName(edge.to,edge.toPort)+(edge.label?' · '+edge.label:'');
}
function gateInputLabel(edge){
  const kind=modById(edge.to)?.kind;
  return patchModuleSpec(kind)?.triggers?.[edge.toPort??0]??(kind==='operatorFm'?'Trigger':null);
}
function pluginConnections(parent,id,namedPorts=false){
  function section(title){
    const card=el('section','','configCard pluginConnections'),list=el('ul');
    card.append(el('h3',title),list);parent.append(card);
    return list;
  }
  const inputs=section('Inputs'),outputs=section('Outputs');
  if(namedPorts){
    const update=()=>{
      const incoming=[],outgoing=[];
      if(modById(id)?.kind==='midi'){
        const row=el('li');row.dataset.signal='midi';
        row.append(el('span','Host','connectionPeer'),el('span','MIDI','connectionType'));
        incoming.push(row);
      }
      for(const edge of graphEdges()){
        if((edge.from!==id && edge.to!==id) || ['control','mod','scope'].includes(edge.type))continue;
        const input=edge.to===id,signal=portSignal[edge.out??'audio'];
        const row=el('li'),label=ioWireName(edge);
        row.dataset.signal=signal;
        const open=action(label,()=>{
          selectNodes([]);selectedWire=edge;renderPatch();return renderParams();
        });
        open.className='connectionPeer';
        open.title=label;
        row.append(open,el('span',signalNames[signal],'connectionType'));
        (input?incoming:outgoing).push(row);
      }
      inputs.replaceChildren(...(incoming.length?incoming:[el('li','No connections','meta')]));
      outputs.replaceChildren(...(outgoing.length?outgoing:[el('li','No connections','meta')]));
    };
    update();return update;
  }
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
      const key=JSON.stringify([peer,signal,edge.channel??'',edge.fromPort??0,edge.toPort??0]);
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
      }else if(!input && signal==='audio'){
        if(modKinds[modById(peer)?.kind]?.scannerInputs)name+=' · Input '+((edge.toPort??0)+1);
        if(['macroOscillator','operatorFm'].includes(modById(id)?.kind))type+=' · '+outputLabels(modById(id))[edge.fromPort??0];
      }
      peers.set(key,{name,signal,type,count:1});
    }
    display(inputs,incoming);display(outputs,outgoing);
  }
  refresh();return refresh;
}
function showIoWire(box,edge){
  const card=el('div','','configCard');box.append(card);
  card.append(el('h3',edge.type==='control'?'Control Mapping':edge.type==='scope'?'Modulation Scope':'Analyzer Tap'),el('p',ioWireName(edge)));
  if(edge.type==='control'){
    const m=state.patch.controls.find(c=>c.id===(edge.controlId??edge.channel))?.maps.find(m=>m.node===edge.to&&m.key===edge.key);
    if(m)card.append(el('p',currentText(m.low*100)+'% → '+currentText(m.high*100)+'%','meta'));
  }
  card.append(action('Edit in Panel',()=>editIoItem(edge.controlId??edge.channel)),action('Disconnect',disconnect));
}
let parameterMenuSerial=0;
function followParameterGesture({node,key,token}){
  if(token&&graphMenu?.parameterWatch===token&&graphMenu.dataset.node===node)graphMenu.revealParameter(key);
}
async function chooseMappedParameter(channel,node,x,y,modSource=null,existing=null,parameterButton=null,fromPort=0){
  clearWireSource();updateWireHint();closeGraphMenu();
  const port=modSource?null:controlOutput(channel);
  const c=modSource?modById(modSource):panelItem(state.patch,port?.controlId);
  if(!c||!targetForControl(node))return;
  const session=state,menu=el('div','','graphMenu parameterMenu');graphMenu=menu;
  if(modSource)menu.dataset.modSource=modSource;else menu.dataset.channel=channel;
  menu.dataset.node=node;menu.tabIndex=-1;
  const plugin=!modById(node);
  if(plugin)menu.parameterWatch=String(++parameterMenuSerial);
  menu.setAttribute('role','dialog');menu.setAttribute('aria-label','Select a Mapping Target');
  const title=el('strong',existing?nodeName(node,' - '):(modSource?sourcePortLabel(modSource,fromPort):port?.name??c.name)+' → '+nodeName(node)),search=el('input','','parameterSearch'),list=el('div','','parameterChoices');
  title.title=title.textContent;search.type='search';search.placeholder='Search parameters';search.setAttribute('aria-label','Search parameters');
  list.append(el('p','Loading parameters…','meta'));menu.append(title,search);
  const hint=el('small',plugin?'Click or move a plug-in control to locate it.':'Click a control on the node to locate it.','parameterHint');
  menu.append(hint);
  if(plugin&&(!nodePanelExpanded(node)||floatingEditors.has(node)||nodeEditorSizes.get(node)?.error))
    menu.append(action('Open Plugin Editor',()=>openFloatingEditor(node)));
  menu.append(list);document.body.append(menu);
  function place(){
    const target=$('chain').querySelector('.patchNode[data-node="'+CSS.escape(node)+'"]')?.getBoundingClientRect();
    const w=menu.offsetWidth,h=menu.offsetHeight;
    let left=bounded(x,4,innerWidth-w-4),top=bounded(y,4,innerHeight-h-4);
    if(target&&left<target.right&&left+w>target.left&&top<target.bottom&&top+h>target.top){
      if(target.right+w+12<=innerWidth)left=target.right+8;
      else if(target.left>=w+12)left=target.left-w-8;
      else if(target.bottom+h+12<=innerHeight)top=target.bottom+8;
      else if(target.top>=h+12)top=target.top-h-8;
    }
    menu.style.left=left+'px';menu.style.top=top+'px';scheduleCanvasEditors();
  }
  const valid=()=>menu===graphMenu&&session===state;
  let all=[],start=0,limit=80,pendingKey,loaded=false;
  const normalHint=hint.textContent;
  const matchesQuery=p=>(p.name+' '+p.key).toLocaleLowerCase().includes(search.value.trim().toLocaleLowerCase());
  menu.revealParameter=key=>{
    if(!valid())return;
    if(!loaded){pendingKey=key;return;}
    const index=all.findIndex(p=>p.key===key);
    const previous=list.querySelector('.locatedParameter');
    if(previous?.dataset.key===key&&(previous.disabled||previous===document.activeElement))return;
    previous?.classList.remove('locatedParameter');
    if(index<0){hint.textContent='This control is not available for mapping.';return;}
    hint.textContent=normalHint;
    if(!matchesQuery(all[index]))search.value='';
    const row=search.value.trim()?all.filter(matchesQuery).findIndex(p=>p.key===key):index;
    if(row<start||row>=limit){start=Math.max(0,row-40);limit=start+80;}
    fill();
    const button=list.querySelector('button[data-key="'+CSS.escape(key)+'"]');
    button.classList.add('locatedParameter');
    if(!button.disabled)button.focus({preventScroll:true});
    else{hint.textContent='This parameter is already mapped.';menu.focus({preventScroll:true});}
    list.scrollTop=button.getBoundingClientRect().top-list.getBoundingClientRect().top+list.scrollTop
      -(list.clientHeight-button.offsetHeight)/2;
  };
  menu.pickControl=e=>{
    if(e.button!==0||e.target.closest('.patchNode')?.dataset.node!==node)return false;
    if(!e.target.closest('.bypass')&&(plugin||!e.target.closest('.modPanel')))return false;
    const control=e.composedPath().find(el=>el.mappingKey);
    const key=control?.mappingKey()??e.target.closest('[data-param]')?.dataset.param;
    if(!key)return false;
    e.preventDefault();e.stopImmediatePropagation();
    if(e.type==='pointerdown'||!e.detail)menu.revealParameter(key);
    return true;
  };
  const samePort=r=>r.from===modSource&&r.to===node&&(r.fromPort??0)===fromPort;
  const used=new Set(modSource?(state.patch.modRoutes??[]).filter(samePort).map(r=>r.key)
    :c.maps.filter(m=>m.node===node).map(m=>m.key));
  function dismiss(){
    closeGraphMenu();
    if(parameterButton){parameterButton(existing.key)?.focus({preventScroll:true});return;}
    const selector=modSource?'[data-node="'+CSS.escape(modSource)+'"] .port.output[data-port=value]':'';
    const src=modSource?($('chain').querySelector(selector+'[data-channel="'+fromPort+'"]')??$('chain').querySelector(selector)):
      $('chain').querySelector('.port.output[data-channel="'+CSS.escape(channel)+'"]');
    (src??$('chain')).focus({preventScroll:true});
  }
  async function bind(param){
    if(!valid()||used.has(param.key))return;
    dismiss();
    if(modSource){
      await editInspector(p=>{
        if(!existing)return addModulationRoute(p,{from:modSource,to:node,key:param.key,label:param.name,fromPort});
        const routes=p.modRoutes??=[];
        if(routes.some(r=>samePort(r)&&r.key===param.key))return false;
        const r=routes.find(r=>samePort(r)&&r.key===existing.key);
        if(!r)return false;
        if(param.key===powerParameter.key&&r.key!==param.key)r.depth=defaultModDepth(node,param.key);
        r.key=param.key;r.label=param.name;
      });
      if(parameterButton && document.activeElement===document.body)parameterButton(param.key)?.focus({preventScroll:true});
      return;
    }
    await commit(p=>{
      const control=p.controls.find(n=>n.id===c.id);
      if(!control||!targetForControl(node))throw Error('The control or target node has been removed.');
      if(control.maps.some(m=>m.node===node&&m.key===param.key))return false;
      control.maps.push({node,key:param.key,label:param.name,low:0,high:1,...(c.type==='vector'?{output:port.output}:{})});
    });
  }
  function fill(){
    const query=search.value.trim(),matches=all.filter(matchesQuery);
    list.replaceChildren();
    if(start)list.append(action('Show Previous Parameters',()=>{
      start=Math.max(0,start-80);fill();list.querySelector('button[data-key]')?.focus();
    }));
    for(const p of matches.slice(start,limit)){
      const b=action('',()=>bind(p));b.dataset.key=p.key;b.disabled=used.has(p.key);
      b.append(el('span',p.name||p.key));b.title=p.name+' · '+p.key;
      if(b.disabled)b.append(el('small','Mapped'));
      list.append(b);
    }
    if(matches.length>limit)list.append(action('Show More Parameters',()=>{
      const at=limit-start;limit+=80;fill();list.querySelectorAll('button[data-key]')[at]?.focus();
    }));
    if(!matches.length)list.append(el('p',query?'No matching parameters':'This node has no mappable parameters','meta'));
    place();
  }
  search.oninput=()=>{hint.textContent=normalHint;start=0;limit=80;list.scrollTop=0;fill();};
  list.onfocusin=e=>{
    const previous=list.querySelector('.locatedParameter');
    if(previous&&e.target!==previous)previous.classList.remove('locatedParameter');
  };
  menu.onkeydown=e=>{
    if(e.isComposing)return;
    if(e.key==='Escape'){e.preventDefault();e.stopPropagation();dismiss();return;}
    if(e.key==='Tab')return;
    const buttons=[...list.querySelectorAll('button:enabled')],i=buttons.indexOf(document.activeElement);
    if(e.key==='ArrowDown'||e.key==='ArrowUp'){
      e.preventDefault();buttons[e.key==='ArrowDown'?Math.min(i+1,buttons.length-1):Math.max(0,i-1)]?.focus();
    }else if(e.key==='Enter'&&e.target===search){e.preventDefault();buttons[0]?.click();}
  };
  menu.onfocusout=e=>{
    if(e.relatedTarget&&!menu.contains(e.relatedTarget)&&valid()&&
       !(plugin&&e.relatedTarget.closest?.('.patchNode')?.dataset.node===node))closeGraphMenu();
  };
  place();search.focus({preventScroll:true});
  try{
    all=await destinationParameters(node,!!modSource,menu.parameterWatch);
    all=all.filter(p=>!p.globalBypass&&(!p.legacy||p.key===existing?.key)&&(!modSource||p.automatable!==false));
    const kind=modById(node)?.kind;
    if(modSource&&!existing&&sharesModulationInput(kind)){
      const {key,label}=inputMapping(kind);
      all.unshift({key,name:label});
    }
    loaded=true;
    if(valid()){fill();if(pendingKey)menu.revealParameter(pendingKey);}
  }
  catch(error){if(valid()){list.replaceChildren(el('p',error.message,'meta'));place();}}
}
