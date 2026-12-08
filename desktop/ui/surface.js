'use strict';

const presetDragType='application/x-snapshot-panel-preset';
const surfacePresets=[];
function panelDefaultValue(c){return c.type==='button'?c.min:bounded(0,c.min,c.max);}
for(const [kind,analyzer] of Object.entries(analyzerTypes)){
  const preset={key:'analyzer-'+kind,type:'analyzer',kind,title:analyzer.name};
  surfacePresets.push(preset);
  if(!analyzer.plot&&!analyzer.horizontalOnly)surfacePresets.push({...preset,key:preset.key+'-vertical',orientation:'vertical',title:'Vertical '+analyzer.name});
}
for(const [kind,widget] of Object.entries(panelWidgetTypes))
  surfacePresets.push({key:kind,type:'panelWidget',kind,title:widget.title});
for(const [type,orientation,prefix] of [
  ['slider','vertical','Vertical'],['slider','horizontal','Horizontal'],['knob','vertical','']
]){
  surfacePresets.push({key:type+'-'+orientation+'-uni',type,orientation,min:0,max:100,bipolar:false,
    title:prefix?prefix+' '+names[type]:names[type],value:0});
}
for(const buttonMode of ['toggle','trigger']){
  surfacePresets.push({key:'button-'+buttonMode,type:'button',buttonMode,min:0,max:100,value:0,
    title:buttonMode==='toggle'?'Toggle Button':'Trigger Button'});
}
for(const [type,name] of [['knob','Knob'],['button','Button'],['slider','Slider']]){
  for(const channels of [2,4])surfacePresets.push({key:type+'-'+channels,type,channels,title:name+'-'+channels,
    min:0,max:100,value:0,...(type==='button'?{buttonMode:'toggle'}:{orientation:'vertical',bipolar:false})});
}
for(const mode of ['xy','4','8']){
  surfacePresets.push({key:'vector-'+mode,type:'vector',vectorMode:mode,title:'Vector-'+mode.toUpperCase(),
    value:0,y:0,min:-100,max:100});
}
const sharinganPreset={key:'sharingan',type:'sharingan',title:'Sharingan'};
surfacePresets.push(sharinganPreset);
surfacePresets.push({key:'region',type:'region',title:'Region'});

for(const [kind,title] of [['label','Label'],['comment','Comment']])
  surfacePresets.push({key:kind,type:'text',kind,title});

function isPanelText(item){return item?.kind==='label'||item?.kind==='comment';}
function panelTextName(item){return item.kind==='label'?'Label':'Comment';}
function panelTextField(item){
  const field=el(item.kind==='label'?'input':'textarea');
  if(item.kind==='label')field.type='text';else field.rows=4;
  field.value=item.text;field.setAttribute('aria-label',panelTextName(item)+' text');
  const current=()=>panelItem(state.patch,item.id)?.text??'';
  liveField(field,()=>field.value,value=>editInspector(p=>{
    const target=panelItem(p,item.id);
    if(!target||target.text===value)return false;
    target.text=value;
  },{field}),current);
  return field;
}

function panelVisibilityField(parent,item,key='showName'){
  const showValue=key==='showValue',shown=c=>c?.[key]??showValue;
  const label=el('label','','autoName'),check=el('input');
  check.type='checkbox';check.checked=shown(item);
  label.append(check,el('span',showValue?'Show Value':'Show Name'));parent.append(label);
  check.onchange=act(async()=>{
    const checked=check.checked;
    try{
      await editInspector(p=>{
        const current=panelItem(p,item.id);
        if(!current||shown(current)===checked)return false;
        current[key]=checked;
      },{field:check});
    }finally{
      if(check.isConnected&&state.patch)check.checked=shown(panelItem(state.patch,item.id));
    }
  });
  bindParameterReset(check,()=>{if(check.checked!==showValue){check.checked=showValue;return check.onchange();}});
}

let refreshPanelColorTheme=null;
function panelColorField(parent,item){
  const field=el('fieldset','','panelColors'),row=el('div','','colorSwatches'),custom=el('div','','customColor');
  field.append(el('legend','Color'),row,custom);parent.append(field);
  const picker=el('input'),hex=el('input');
  picker.type='color';picker.title='Custom color';picker.setAttribute('aria-label',picker.title);
  hex.type='text';hex.maxLength=7;hex.spellcheck=false;hex.placeholder='Follow theme';hex.setAttribute('aria-label','Hex color');
  custom.append(picker,hex);
  const isMeter=!!analyzerTypes[item.kind]||item.kind==='modulationScope';
  const defaultToken=isPanelText(item)?'--ink':isMeter?'--wireMod':item.type==='vector'?'--wireAudio':'--link';
  const presets=[[isPanelText(item)?'Default text color':isMeter?'Default teal':item.type==='vector'?'Default amber':'Default blue',''],['Green','#3CA678'],['Amber','#C68B37'],['Purple','#A77AD1'],['Coral','#CF746B'],['Cyan','#339CA8']];
  const graphitePresets=[['Follow theme','sectionPlate'],['Orange','routingAudio'],['Cyan','routingMidi'],
    ['Blue','routingGate'],['Acid green','routingMod'],['Magenta','routingControl']];
  let colorEdit=0;
  function select(color,fromHex=false){
    if(!fromHex)hex.value=color;
    const token=item.type==='vector'&&document.body.dataset.skin==='graphite'?'--buttonActive':defaultToken;
    picker.value=color||getComputedStyle(document.body).getPropertyValue(token).trim()||'#A8DDFD';
    for(const b of row.children)b.setAttribute('aria-pressed',String(b.dataset.color===color));
  }
  function change(color,fromHex=false){
    const edit=++colorEdit;
    select(color,fromHex);
    return editInspector(p=>{
      const target=panelItem(p,item.id);
      if((target.color??'').toUpperCase()===color)return false;
      if(color)target.color=color;else delete target.color;
    },{field,applied:()=>{
      if(edit===colorEdit&&field.isConnected)selectCurrent(fromHex||document.activeElement===hex);
    }});
  }
  function selectCurrent(fromHex){
    const current=panelItem(state.patch,item.id)??item;
    select((current.color??'').toUpperCase(),fromHex);
  }
  const buttons=presets.map(()=>{
    const button=el('button');button.type='button';
    button.onclick=act(()=>change(button.dataset.color));row.append(button);
    return button;
  });
  refreshPanelColorTheme=()=>{
    const graphite=document.body.dataset.skin==='graphite', theme=getComputedStyle(document.body);
    buttons.forEach((button,index)=>{
      const [name,value]=(graphite?graphitePresets:presets)[index];
      const swatch=graphite?theme.getPropertyValue('--'+value).trim().toUpperCase():value;
      button.title=name;button.setAttribute('aria-label',name);
      button.dataset.color=index===0?'':swatch;
      button.style.setProperty('--swatch',swatch||'var('+defaultToken+')');
    });
    selectCurrent(document.activeElement===hex);
  };
  picker.oninput=picker.onchange=act(()=>change(picker.value.toUpperCase()));
  liveField(hex,()=>{
    const color=hex.value.trim().toUpperCase();
    return !color||/^#[0-9A-F]{6}$/.test(color)?color:null;
  },color=>change(color,true),()=>(panelItem(state.patch,item.id)?.color??'').toUpperCase(),'Enter a six-digit hex color such as #3CA678.');
  refreshPanelColorTheme();
}

function initControlShelf(){
  const groupOf=preset=>{
    if(preset.type==='analyzer')return analyzerTypes[preset.kind].plot?'analyzer':'meter';
    return ['text','sharingan'].includes(preset.type)?'region':preset.type;
  };
  for(const type of ['region','slider','knob','button','vector','panelWidget','meter','analyzer']){
    const group=el('section','','presetGroup'),grid=el('div','','presetGrid');
    group.append(el('h3',type==='region'?'Layout':type==='meter'?'Meters':type==='analyzer'?'Analyzers':type==='slider'?'Slider':type==='panelWidget'?'Panel Components':names[type]),grid);
    for(const preset of surfacePresets.filter(p=>groupOf(p)===type)){
      const tile=el('button','','presetTile');
      tile.type='button';tile.draggable=true;tile.dataset.preset=preset.key;
      if(preset.type==='sharingan'){
        tile.append(icon('square-stack'),el('span',preset.title,'presetCaption'));tile.title='Mirror a Routing component';tile.setAttribute('aria-label','Add Sharingan');
      }else if(preset.type==='text'){
        const preview=el('span',preset.title,'textPreview '+preset.kind+'Preview');
        tile.append(preview);tile.title='Add '+preset.title;tile.setAttribute('aria-label',tile.title);
      }else if(type==='region'){
        const preview=el('span','','regionPreview');preview.setAttribute('aria-hidden','true');
        preview.append(el('span',preset.title,'regionPreviewTitle'));tile.append(preview);
        tile.title='Region · Divide the Panel into sections';tile.setAttribute('aria-label','Add Region');
      }else if(preset.channels){
        const preview=el('div','','channelPreview');
        for(let i=0;i<preset.channels;i++)preview.append(makeSurfaceFace(preset).element);
        tile.append(preview,el('span',preset.title,'vectorPresetName presetCaption'));
        tile.title='Add '+preset.title;tile.setAttribute('aria-label',tile.title);
      }else if(type==='vector'){
        tile.title='Add '+preset.title;tile.setAttribute('aria-label',tile.title);
        const preview={...preset,value:35,y:40};
        tile.append(makeVectorFace(preview).element,el('span',preset.title,'vectorPresetName presetCaption'));
      }else if(preset.type==='panelWidget'){
        tile.classList.add('panelWidgetPreset');tile.append(makePanelWidgetPreview(preset.kind),el('span',preset.title,'presetCaption'));
        tile.title='Add '+preset.title;tile.setAttribute('aria-label',tile.title);
      }else if(preset.type==='analyzer'){
        const face=analysisFace(preset);
        tile.title='Add '+preset.title;tile.setAttribute('aria-label',tile.title);
        face.show(analyzerPreview(preset.kind));
        tile.append(face.element);
      }else{
        const detail=type==='button'?(preset.buttonMode==='trigger'?'Press to trigger, release to reset':'Toggle on or off')
          :preset.min+'% – '+(preset.min<0?'+':'')+preset.max+'%';
        tile.title=preset.title+' · '+detail;tile.setAttribute('aria-label','Add '+tile.title);
        tile.append(makeSurfaceFace(preset).element);
      }
      if(type!=='meter'&&!tile.querySelector('.presetCaption')){
        const caption=el('span',preset.title,'presetCaption graphitePresetCaption');
        caption.setAttribute('aria-hidden','true');tile.append(caption);
      }
      tile.title+=' · Double-click to add';
      bindShelfActivation(tile,()=>addSurfacePreset(preset));
      tile.ondragstart=e=>{e.dataTransfer.setData(presetDragType,preset.key);e.dataTransfer.effectAllowed='copy';};
      tile.ondragend=()=>$('surfaceCanvas').classList.remove('dropActive');
      grid.append(tile);
    }
    $('controlPresets').append(group);
  }
  const box=$('surfaceCanvas');
  box.addEventListener('dragover',e=>{
    if(!panelRenderer||!e.dataTransfer.types.includes(presetDragType))return;
    e.preventDefault();e.dataTransfer.dropEffect='copy';box.classList.add('dropActive');
  });
  box.addEventListener('dragleave',e=>{if(!box.contains(e.relatedTarget))box.classList.remove('dropActive');});
  box.addEventListener('drop',act(async e=>{
    if(!panelRenderer||!e.dataTransfer.types.includes(presetDragType))return;
    e.preventDefault();box.classList.remove('dropActive');
    const preset=surfacePresets.find(p=>p.key===e.dataTransfer.getData(presetDragType));
    if(!preset)return;
    const point=panelRenderer.point(e);
    await activateView('panel');box.focus({preventScroll:true});
    await addSurfacePreset(preset,point);
  }));
  window.addEventListener('blur',releaseSurfaceTriggers);
  window.addEventListener('pagehide',releaseSurfaceTriggers);
  document.addEventListener('visibilitychange',()=>{if(document.hidden)releaseSurfaceTriggers();});
}
function appendSurfacePreset(p,preset,point,source){
  const id=crypto.randomUUID();
  const {key,title,...settings}=preset;
  const bounds=newPanelBounds(settings,p,point,$('surfaceCanvas'),source);
  if(settings.channels){
    const groups=p.controlGroups??=[],members=[];
    let n=1;while(groups.some(g=>g.name===title+' '+n))++n;
    const name=title+' '+n;
    const {channels,...scalar}=settings;
    for(let i=0;i<channels;i++){
      const channelId=crypto.randomUUID(),channelName=name+' · '+'ABCD'[i];
      members.push(channelId);
      p.controls.push({...scalar,id:channelId,name:channelName,defaultName:channelName,autoName:false,maps:[]});
    }
    groups.push({id,name,type:settings.type,members,bounds});
  }else if(settings.type==='sharingan'){
    (p.mirrors??=[]).push({id,kind:'sharingan',source,bounds});
  }else if(settings.type==='text'){
    (p.texts??=[]).push({id,kind:settings.kind,text:title,bounds});
  }else if(settings.type==='panelWidget'){
    const kind=settings.kind,list=p.panelWidgets??=[];
    const initial={
      snapshotBar:{snapshots:[]},modeSelector:{node:'',key:''},modulationScope:{source:''},
      parameterReadout:{node:'',key:'',showBase:false},snapshotMorph:{a:'',b:'',value:0}
    };
    let n=1;while(list.some(item=>item.name===title+' '+n))++n;
    list.push({id,kind,name:title+' '+n,bounds,...initial[kind]});
  }else if(settings.type==='region'){
    const regions=p.regions??=[];
    let n=1;while(regions.some(r=>r.name===title+' '+n))++n;
    regions.push({id,name:title+' '+n,bounds});
  }else if(settings.type==='analyzer'){
    const list=p.analyzers??=[],name=analyzerTypes[settings.kind].name;let n=1;
    while(list.some(m=>m.name===name+' '+n))++n;
    const meter={id,name:name+' '+n,kind:settings.kind,source:'',bounds};
    if(settings.orientation)meter.orientation=settings.orientation;
    list.push(meter);
  }else{
    const name=title+' '+(p.controls.length+1);
    p.controls.push({...settings,id,name,defaultName:name,autoName:settings.type!=='vector',maps:[],bounds});
  }
  return id;
}
async function addSurfacePreset(preset,point,sources=['']){
  let ids=[];
  await commit(p=>{
    ids=sources.map(source=>appendSurfacePreset(p,preset,point,source));
  },'',()=>setPanelSelection(ids,ids[0]));
  $('library').classList.remove('open');
  if(sources[0]&&panelSelection.has(ids[0])){
    const label=sources.length===1?nodeName(sources[0]):sources.length+' components';
    notice(`Added ${label} to the Panel.`);
  }
  if(view==='panel'){
    const title=$('surfaceCanvas').querySelector('.widget.selected .widgetTitle');
    title?.focus({preventScroll:true});title?.scrollIntoView({block:'nearest',inline:'nearest'});
    if(preset.type==='text')panelRenderer?.editText(ids[0]);
  }
}

function analysisFace({kind,orientation}){
  if(kind==='correlation')return correlationFace();
  if(analyzerTypes[kind].plot)return analysisPlot(kind);
  const peak=kind!=='loudness',element=el('div','','analysisFace');
  const fields=kind==='peak'?[['l','L','Left Channel'],['r','R','Right Channel']]:
    kind==='monoPeak'?[['mono','Mono','Mono Sample Peak']]:loudnessRows;
  const floor=peak?-60:-48;
  const vertical=orientation==='vertical';
  element.classList.toggle('verticalMeter',vertical);
  const channels=fields.map(([key,label,title])=>{
    const row=el('div','','analysisRow'),name=el('span',label,'analysisChannel'),value=el('span','','analysisValue');
    const track=el('span','','analysisTrack'),bar=el('span');track.append(bar);
    row.title=title;row.append(name,value,track);element.append(row);return {key,row,value,bar};
  });
  function show(reading){
    for(const {key,value,bar} of channels){
      const db=reading?.[key],valid=Number.isFinite(db);
      const label=valid?db.toFixed(1):reading?'−∞':'—';
      if(label!==value.textContent)value.textContent=label;
      const amount=valid?bounded((db-floor)/-floor,0,1):0;
      bar.style.transform=(vertical?'scaleY(':'scaleX(')+amount+')';
      bar.classList.toggle('over',peak&&valid&&db>=0);
    }
  }
  function setVisibility(model){
    if(kind==='loudness')for(const {key,row} of channels)row.hidden=model['show'+key.toUpperCase()]===false;
  }
  if(kind==='monoPeak')element.classList.add('monoPeakFace');
  show(null);return {element,show,setVisibility};
}

addSurfaceMaterials(document.querySelector('.faceMaterials'));

const activeSurfaceTriggers=new Set();
function releaseSurfaceTriggers(){for(const release of activeSurfaceTriggers)release();}
function bindTrigger(b,c,change){
  let source=null,pulseTimer;
  function press(key){
    if(source!==null)return;
    source=key;activeSurfaceTriggers.add(release);change(c.max);
  }
  function release(){
    if(source===null)return;
    source=null;clearTimeout(pulseTimer);activeSurfaceTriggers.delete(release);change(c.min);
  }
  b.onpointerdown=e=>{
    if(e.button!==0||source!==null)return;
    e.preventDefault();b.focus({preventScroll:true});b.setPointerCapture(e.pointerId);press(e.pointerId);
  };
  b.onpointerup=b.onpointercancel=b.onlostpointercapture=e=>{if(source===e.pointerId)release();};
  b.onkeydown=e=>{
    if(e.key!=='Enter'&&e.key!==' ')return;
    e.preventDefault();if(!e.repeat)press(e.key);
  };
  b.onkeyup=e=>{if(e.key===source){e.preventDefault();release();}};
  b.onblur=release;
  // Accessibility clients can activate a button without delivering a down/up pair.
  b.onclick=e=>{if(e.detail===0&&source===null){press('activation');pulseTimer=setTimeout(release,80);}};
}
function dragStepValue(start,raw,min,max){
  if(raw<=min)return min;
  if(raw>=max)return max;
  const range=max-min,delta=(raw-start)*100/range;
  const steps=Math.sign(delta)*Math.round(Math.abs(delta));
  return bounded(start+steps*range/100,min,max);
}
function bindFader(input,change){
  let start=null,last;
  input.addEventListener('pointerdown',e=>{
    if(e.isPrimary&&e.button===0)last=start=input.valueAsNumber;
  });
  const release=()=>{start=null;};
  for(const type of ['pointerup','pointercancel','lostpointercapture','blur','keydown'])input.addEventListener(type,release);
  input.oninput=()=>{
    if(start===null){change(input.valueAsNumber);return;}
    const value=dragStepValue(start,input.valueAsNumber,Number(input.min),Number(input.max));
    input.value=value;
    if(value!==last){last=value;change(value);}
  };
}
// Number boxes keep native click-to-edit and horizontal text selection.
function bindVerticalDrag(target,range,change,mode,settle){
  const textEntry=target.type==='number';
  if(textEntry)target.classList.add('dragNumber');
  target.addEventListener('pointerdown',e=>{
    if(e.button!==0||!e.isPrimary||target.disabled||target.readOnly)return;
    const model=range(),{value:initial,min,max}=model;
    const step=model.continuousDrag?0:e.shiftKey?(model.fineStep??model.step):model.step;
    if(!Number.isFinite(initial)||!(max>min))return;
    if(!textEntry){e.preventDefault();target.focus({preventScroll:true});}
    const canvas=mode??(target.closest('.graphWorld')?'map':null);
    const dragDistance=150*(canvas?canvasViews[canvas].scale:1);
    let last=initial,dragging=!textEntry,selecting=false;
    function move(m){
      const dy=e.clientY-m.clientY;
      if(!dragging){
        const dx=Math.abs(m.clientX-e.clientX);
        if(selecting||Math.max(dx,Math.abs(dy))<3)return;
        if(dx>Math.abs(dy)){selecting=true;return;}
        dragging=true;
      }
      if(textEntry)m.preventDefault();
      const travel=dy/dragDistance;
      const value=step?bounded(initial+Math.sign(travel)*Math.round(Math.abs(travel)*100)*step,min,max)
                      :dragStepValue(initial,initial+travel*(max-min),min,max);
      if(value!==last){last=value;change(value);}
    }
    const end=()=>{if(dragging)settle?.();};
    trackPointer(target,e,move,up=>{move(up);end();},end);
  });
}
function bindKnob(dial,c,change,mode){
  bindVerticalDrag(dial,()=>c,change,mode);
  dial.onkeydown=e=>{
    const step=e.shiftKey?(c.fineStep??(c.max-c.min)/1000):(c.step??(c.max-c.min)/100);
    const keys={ArrowUp:c.value+step,ArrowRight:c.value+step,ArrowDown:c.value-step,ArrowLeft:c.value-step,Home:c.min,End:c.max};
    if(Object.hasOwn(keys,e.key)){e.preventDefault();change(keys[e.key]);}
  };
}
function makeSurfaceFace(c,change,mode='panel'){
  const face=el('div','','controlFace '+c.type+'Face '+(c.orientation||'legacy'));
  const width=112,height=78,sliderPreview=!change&&c.type==='slider';
  let originX=0,originY=0;
  if(sliderPreview){
    const vertical=c.orientation==='vertical',track=faderTrack(vertical,width,height);
    const centerX=track.x+(vertical?0:track.length/2),centerY=track.y-(vertical?track.length/2:0);
    originX=centerX-width/2;originY=centerY-height/2;
  }
  const svg=facePart(face,'svg',{viewBox:[originX,originY,width,height].join(' '),'aria-hidden':'true',focusable:'false'});
  svg.panelPaint=surfacePaint(c);
  if(mode==='map')svg.panelPaint.relief=0;
  const draw=c.type==='slider'?drawFader:c.type==='knob'?drawKnob:drawButton;
  let paint=draw(svg,c),input,observer,lastValue=c.value,lastMeter=null,lastPeak=0;
  if(change){
    input=el(c.type==='slider'?'input':'button','','faceInput');
    input.setAttribute('aria-label',c.name);
    // DAW transport Space still changes Chromium's focus-visible heuristic.
    // Only interaction that reaches this control should clear its pointer focus state.
    const clearPointerFocus=()=>input.classList.remove('pointerFocused');
    input.addEventListener('pointerdown',e=>{if(e.button===0)input.classList.add('pointerFocused');});
    input.addEventListener('keydown',clearPointerFocus);
    input.addEventListener('blur',clearPointerFocus);
    if(c.type==='slider'){
      input.type='range';input.min=c.min;input.max=c.max;input.step='any';
      input.setAttribute('aria-orientation',c.orientation==='vertical'?'vertical':'horizontal');
      bindFader(input,change);
    }else if(c.type==='knob'){
      input.type='button';input.setAttribute('role','slider');
      input.setAttribute('aria-valuemin',c.min);input.setAttribute('aria-valuemax',c.max);
      input.setAttribute('aria-orientation','vertical');
      bindKnob(input,c,change,mode);
    }else{
      input.type='button';
      if(c.buttonMode==='trigger')bindTrigger(input,c,change);
      else input.onclick=()=>change(c.value===c.max?c.min:c.max);
    }
    face.append(input);
    if(mode==='panel')bindParameterReset(input,()=>change(panelDefaultValue(c)));
  }
  function display(v){
    lastValue=v;
    paint((v-c.min)/(c.max-c.min));
    if(!input)return;
    if(c.type==='slider')input.value=v;
    if(c.type==='knob')input.setAttribute('aria-valuenow',v);
    if(c.type!=='button')input.setAttribute('aria-valuetext',currentText(v)+(mode==='panel'?'%':''));
    if(c.type==='button')input.setAttribute('aria-pressed',String(v===c.max));
  }
  if(change&&c.type!=='knob'){
    observer=new ResizeObserver(([entry])=>{
      const {width:w,height:h}=entry.contentRect;
      if(w<1||h<1)return;
      svg.setAttribute('viewBox','0 0 '+w+' '+h);svg.replaceChildren();paint=draw(svg,c,w,h);
      if(c.type==='slider'){
        const vertical=c.orientation==='vertical',t=faderTrack(vertical,w,h);
        Object.assign(input.style,vertical?{left:(t.x-15)+'px',top:(t.y-t.length)+'px',width:'30px',height:t.length+'px'}
          :{left:t.x+'px',top:Math.max(0,t.y-14)+'px',width:t.length+'px',height:Math.min(28,h)+'px'});
      }
      paint((lastValue-c.min)/(c.max-c.min));
      paint.meter?.(lastMeter);
      paint.peak?.(lastPeak);
    });
    observer.observe(face);
  }
  display(sliderPreview?(c.min+c.max)/2:c.value);
  function meter(reading){
    if(reading?.value===lastMeter?.value && reading?.low===lastMeter?.low && reading?.high===lastMeter?.high)return;
    lastMeter=reading;paint.meter?.(reading);
  }
  function peak(value){
    if(value===lastPeak)return;
    lastPeak=value;paint.peak?.(value);
  }
  return {element:face,display,meter,peak,disconnect:()=>observer?.disconnect()};
}
