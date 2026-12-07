'use strict';

const panelWidgetTypes={
  snapshotBar:{title:'Snapshot Bar',width:280,height:82,minHeight:64},
  modeSelector:{title:'Mode Selector',width:260,height:82,minHeight:64},
  modulationScope:{title:'Modulation Scope',width:272,height:152,minHeight:74},
  parameterReadout:{title:'Parameter Readout',width:176,height:88,minHeight:64},
  snapshotMorph:{title:'Snapshot Morph',width:240,height:104,minHeight:78}
};

function modulationScopePlot(){
  const svg=document.createElementNS(svgNS,'svg');
  faceAttrs(svg,{viewBox:'0 0 192 100',preserveAspectRatio:'none','aria-hidden':'true'});
  facePart(svg,'path',{class:'modulationScopeGrid',d:'M0 50H192 M48 0V100 M96 0V100 M144 0V100'});
  const ribbon=facePart(svg,'path',{class:'modulationScopeTrace'});
  return {svg,ribbon};
}

function modulationScopePath(low,high){
  const n=low.length,start=192-n;
  if(!n)return '';
  const y=v=>50-48*Math.max(-1,Math.min(1,v));
  const path=high.map((v,i)=>(i?'L':'M')+(start+i)+' '+y(v));
  for(let i=n-1;i>=0;i--)path.push('L'+(start+i)+' '+y(low[i]));
  return path.join(' ')+' Z';
}

function makePanelWidgetPreview(kind){
  const preview=el('span','','panelWidgetPreview');
  preview.setAttribute('aria-hidden','true');
  if(kind==='snapshotBar'||kind==='modeSelector'){
    const snapshots=kind==='snapshotBar',labels=snapshots?['Clean','Drive']:['LP','BP','HP'];
    const strip=el('span','','panelButtonStrip');
    for(const [i,label] of labels.entries()){
      const choice=el('span',label,'panelChoice');
      if(i===(snapshots?0:1))choice.dataset.active='true';
      strip.append(choice);
    }
    preview.append(strip);
  }else if(kind==='modulationScope'){
    const face=el('span','','modulationScopeFace'),{svg,ribbon}=modulationScopePlot();
    const wave=Array.from({length:192},(_,i)=>.66*Math.sin(5*Math.PI*i/191));
    ribbon.setAttribute('d',modulationScopePath(wave.map(v=>v-.035),wave.map(v=>v+.035)));
    face.append(svg);preview.append(face);
  }else if(kind==='parameterReadout'){
    const face=el('span','','panelParameterReadout');
    face.append(el('output','1.7 kHz'),el('small','Base 1.2 kHz'));
    preview.append(face);
  }else if(kind==='snapshotMorph'){
    const face=el('span','','panelMorphPreview'),endpoints=el('span','','morphEndpoints');
    const track=el('span','','panelMorphPreviewTrack'),percent=62;
    track.style.setProperty('--morph-position',percent+'%');
    endpoints.append(el('span','A'),el('span','B'));
    face.append(endpoints,track,el('output',currentText(percent)+'%'));
    preview.append(face);
  }
  return preview;
}

function isModulationScopeSource(mod){
  const module=patchModuleSpec(mod?.kind);
  return module?module.values.length>0:!!mod&&mod.kind!=='trigger'&&(!modKinds[mod.kind].audio||['operatorFm','imageScanner'].includes(mod.kind));
}

async function panelWidgetAction(cmd,args){
  const session=state;
  await edits;
  if(state!==session)return;
  const result=await request(cmd,args);
  if(state===session&&!args.end)modified();
  return result;
}

function panelButtonStrip(id,kind){
  const element=el('div','','panelButtonStrip'),buttons=new Map();
  element.setAttribute('role','group');
  element.setAttribute('aria-label',panelWidgetTypes[kind].title);
  function show(choices,active){
    const order=[];
    for(const {key,name} of choices){
      let button=buttons.get(key);
      if(!button){
        button=el('button','','panelChoice');button.type='button';
        button.onclick=act(()=>kind==='snapshotBar'?panelWidgetAction('panelSnapshotAction',{action:'recall',id:key}):panelWidgetAction('panelMode',{id,value:key}));
        buttons.set(key,button);
      }
      if(button.textContent!==name)button.textContent=button.title=name;
      button.setAttribute('aria-pressed',String(active===key));order.push(button);
    }
    const visible=new Set(choices.map(c=>c.key));
    for(const [key,button] of buttons)if(!visible.has(key)){button.remove();buttons.delete(key);}
    if(order.some((button,i)=>element.children[i]!==button))element.replaceChildren(...order);
    if(!order.length&&!element.firstElementChild)element.append(el('span',kind==='snapshotBar'?'Choose Snapshot':'Choose a discrete parameter','panelWidgetHint'));
  }
  return {element,show};
}

function makePanelWidgetFace(model){
  const {id,kind}=model;
  if(kind==='snapshotBar' || kind==='modeSelector'){
    const strip=panelButtonStrip(id,kind);
    return {element:strip.element,show(reading,bank){
      if(kind==='snapshotBar'){
        const names=new Map((bank?.rows??[]).map(s=>[s.id,s.name]));
        strip.show(model.snapshots.filter(key=>names.has(key)).map(key=>({key,name:names.get(key)})),bank?.active);
      }else strip.show((reading?.choices??[]).map((name,key)=>({key,name})),reading?.selected);
    }};
  }
  if(kind==='parameterReadout'){
    const element=el('div','','panelParameterReadout'),value=el('output'),base=el('small');element.append(value,base);
    value.setAttribute('aria-live','off');
    return {element,show(reading){
      const text=reading?.value??'—';
      if(value.textContent!==text)value.textContent=text;
      value.setAttribute('aria-label',model.name+' · '+text);
      base.hidden=!model.showBase||!reading;
      const reference=reading?'Base '+reading.base:'';
      if(base.textContent!==reference)base.textContent=reference;
    }};
  }
  if(kind==='modulationScope'){
    const element=el('div','','modulationScopeFace'),axis=el('div','','modulationScopeAxis');
    const {svg,ribbon}=modulationScopePlot();
    axis.append(el('span','−4 beats'),el('span','Now'));element.append(svg,axis);
    let sequence,source;
    return {element,show(reading){
      if(sequence===reading?.sequence&&source===model.source)return;
      sequence=reading?.sequence;source=model.source;
      ribbon.setAttribute('d',modulationScopePath(reading?.low??[],reading?.high??[]));
      svg.setAttribute('aria-label',model.source?'Modulation Scope · 4 beats':'Modulation Scope · Disconnected');
      element.title=model.source?nodeName(model.source)+' · 4 beats':'Choose a modulation source';
    }};
  }
  const element=el('div','','panelSnapshotMorph'),axis=el('div','','morphEndpoints');
  const left=el('span'),right=el('span'),slider=el('input'),readout=el('output');
  readout.setAttribute('aria-live','off');
  slider.type='range';slider.min=0;slider.max=1;slider.step='any';slider.disabled=true;
  axis.append(left,right);element.append(axis,slider,readout);
  let dragging=false,queued=null,sending=false,finishing=false;
  function display(value){
    slider.value=value;readout.textContent=currentText(value*100)+'%';slider.setAttribute('aria-valuetext',readout.textContent);
  }
  async function flush(){
    if(sending)return;
    sending=true;
    try{
      while(queued||finishing){
        if(queued){const next=queued;queued=null;await panelWidgetAction('panelMorph',{id,...next});}
        else{finishing=false;await panelWidgetAction('panelMorph',{id,end:true});}
      }
    }finally{sending=false;}
  }
  const finish=act(()=>{
    if(!dragging)return;
    dragging=false;finishing=true;return flush();
  });
  slider.oninput=act(()=>{
    const value=Number(slider.value),begin=!dragging||queued?.begin;
    dragging=true;finishing=false;queued={value,begin:!!begin};display(value);return flush();
  });
  slider.onchange=slider.onblur=slider.onpointercancel=finish;
  return {element,disconnect:finish,show(reading,bank){
    const names=new Map((bank?.rows??[]).map(s=>[s.id,s.name]));
    left.textContent=left.title=names.get(model.a)??'A';right.textContent=right.title=names.get(model.b)??'B';
    slider.disabled=!reading?.available;
    slider.setAttribute('aria-label',model.name);
    if(!dragging&&!sending)display(reading?.value??model.value);
  }};
}

async function showPanelWidgetSettings(box,widget){
  const form=el('div','','configCard'),config=panelWidgetTypes[widget.kind],item=p=>panelItem(p,widget.id);
  form.append(el('h3',config.title));box.append(form);
  const name=inputField(form,'Name','text',widget.name);
  liveField(name,()=>name.value.trim()||null,value=>editInspector(p=>{item(p).name=value;},{field:name}),()=>item(state.patch).name,'Enter a name.');
  panelVisibilityField(form,widget);
  if(widget.kind==='modulationScope'){
    const source=selectField(form,'Modulation Source');source.append(new Option('Choose a component',JSON.stringify(['',0])));
    for(const mod of (state.patch.mods??[]).filter(isModulationScopeSource)){
      const ports=mod.kind==='midi'?midiValueOutputs(mod):(patchModuleSpec(mod.kind)?.values??[null]).entries();
      for(const [i,label] of ports)source.append(new Option(nodeName(mod.id,' - ')+(label?' · '+label:''),JSON.stringify([mod.id,i])));
    }
    source.value=JSON.stringify([widget.source,widget.sourcePort??0]);
    source.onchange=act(()=>editInspector(p=>setAudioSource(item(p),'source',...JSON.parse(source.value)),{field:source}));
  }else if(widget.kind==='modeSelector'||widget.kind==='parameterReadout'){
    const node=selectField(form,'Target Node'),parameter=selectField(form,'Target Parameter');
    node.append(new Option('Choose a component',''));
    for(const target of [...(state.patch.mods??[]),...state.chain])node.append(new Option(nodeName(target.id,' - '),target.id));
    node.value=widget.node;
    const options=async (id,key)=>{
      const list=id?await request('panelParameters',{node:id,modesOnly:widget.kind==='modeSelector'}):[];
      if(!form.isConnected||node.value!==id)return;
      parameter.replaceChildren(new Option('Choose a parameter',''),...list.map(p=>new Option(p.name||p.key,p.key)));
      parameter.value=key??'';parameter.disabled=!list.length;
    };
    node.onchange=act(async()=>{
      const id=node.value;
      await editInspector(p=>{const target=item(p);target.node=id;target.key='';},{field:node});
      await options(id,'');
    });
    parameter.onchange=act(()=>editInspector(p=>{item(p).key=parameter.value;},{field:parameter}));
    await options(node.value,widget.key);
    if(!form.isConnected)return;
    if(widget.kind==='parameterReadout'){
      const label=el('label','','autoName'),check=el('input');check.type='checkbox';check.checked=widget.showBase;
      label.append(check,el('span','Show Base Value'));form.append(label);
      check.onchange=act(()=>editInspector(p=>{item(p).showBase=check.checked;},{field:check}));
    }
  }else{
    const bank=await request('panelSnapshots');
    if(!form.isConnected)return;
    const update=()=>paintInspector();
    const rows=bank?.rows??[];
    if(widget.kind==='snapshotBar'){
      const list=el('fieldset','','panelSnapshotOptions');list.append(el('legend','Snapshots'));form.append(list);
      for(const {id,name} of rows){
        const label=el('label','','autoName'),check=el('input');check.type='checkbox';check.checked=widget.snapshots.includes(id);
        check.disabled=!check.checked&&widget.snapshots.filter(key=>rows.some(s=>s.id===key)).length>=8;
        label.append(check,el('span',name));list.append(label);
        check.onchange=act(async()=>{
          const checked=check.checked;
          await commit(p=>{
            const w=item(p),known=w.snapshots.filter(key=>rows.some(s=>s.id===key)&&key!==id);
            w.snapshots=checked?[...known,id]:known;
          });
        });
      }
    }else for(const [key,title] of [['a','Snapshot A'],['b','Snapshot B']]){
      const select=selectField(form,title);select.append(new Option('Choose Snapshot',''),...rows.map(s=>new Option(s.name,s.id)));
      select.value=widget[key];
      select.onchange=act(()=>editInspector(p=>{item(p)[key]=select.value;},{field:select}));
    }
    if(bank?.supported!==false)form.append(action('New Snapshot',async()=>{await panelWidgetAction('panelSnapshotAction',{action:'create'});await update();}));
  }
  panelColorField(form,widget);panelItemLayout(box,widget,'panelWidgets');
}
