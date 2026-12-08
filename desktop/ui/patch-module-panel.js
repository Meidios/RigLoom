'use strict';

function newCrystalRepeatSeed(previous){
  const values=new Uint32Array(1);
  let seed;
  do{
    crypto.getRandomValues(values);
    seed=(values[0]&0x7fffffff)||1;
  }while(seed===previous);
  return seed;
}

function createPatchModulePanel({initial,element,scope,options,knobs,save,current,choice,beatField,numeric,mirrored,addRateModulation,refreshParameters}){
  const {id,kind}=initial,refresh=[];
  const layoutControls=kind==='loom'||kind==='strata'?new Map():null;
  function place(host,keys,control=true,captions={}){
    for(const key of keys)for(const add of layoutControls.get(key))add(host,control,captions[key]);
  }
  const detail=el('div','','nodeControls nodeActions');
  const groups=new Map();
  function group(style){
    if(!groups.has(style))groups.set(style,el('div','','nodeControls '+style));
    return groups.get(style);
  }
  const bank={
    loom:['String',8,/^loom(?:Tune|Decay|Stiff|Position|Color|Level|On)([1-8])$/],
    harmonicBand:['Band',4,/^band(?:Harmonic|Offset|Level|Enable)([1-4])$/],
    paperTrace:['Lane',4,/^trace(?:Head|Draw|Thick|Stepped|Unipolar|Quantize)([1-4])$/],
    wake:['Cycle',4,/^wake(?:Style|Enable|Division)([1-4])$/]
  }[kind];
  let selector;
  if(bank){
    const [title,count]=bank;
    selector=selectField(group('nodeFields bankSelector'),title);
    for(let n=1;n<=count;n++)selector.append(new Option(title+' '+(kind==='harmonicBand'?'ABCD'[n-1]:n),String(n)));
    selector.onchange=refreshParameters;
  }
  element.classList.add('patchModulePanel');
  scope.classList.add('patchModuleDisplay');
  const arp=kind==='arpeggiator'?arpeggiatorView(element,scope,options,knobs,save,current,addRateModulation):null;
  const effect=effectModulePanel(kind,element,scope,options,knobs,refreshParameters)
    ??classicEffectPanel(kind,element,scope,options,knobs);
  const visible=(key,m)=>{
    if(key==='arpSwing')return m.arpGroove!==0;
    if(key==='arpRate'||key==='arpTime')return !!m.arpSync===(key==='arpRate');
    if(key==='arpDistance'||key==='arpDegrees')return (m.arpScale===11)===(key==='arpDistance');
    if(kind==='crystal'&&key==='crystalSize')return !m.crystalMode;
    if(kind==='crystal'&&key==='crystalTimeMs')return !!m.crystalMode;
    if(kind==='strata'&&key==='strataTable')return !m.strataWave;
    return true;
  };
  const toggleIcons={textureFreeze:'snowflake',amFreeze:'snowflake',roomFreeze:'snowflake',
    el8DetectorHp:'filter-hp',el8DetectorBand:'filter-bp',el8AudioHp:'filter-hp',eqpTube:'audio-waveform',
    limitAuto:'timer',loomOn:'power',
    traceRun:'play',traceReverse:'arrow-up',traceStepped:'stepped',traceUnipolar:'unipolar',
    wakeWrap:'repeat-2',wakeLifetime:'trophy',wakeEnable:'power',strataDrone:'play',strataTimedGlide:'timer'};
  for(const param of builtinControlCatalog[kind]){
    const {key,name,label=name,initial,min,max,scale,unit,names,front,legacy}=param;
    if(legacy||key==='pitchOctave'||key==='pitchCents')continue;
    const index=bank?.[2].exec(key)?.[1];
    const parameterKey=index?key.slice(0,-index.length):key;
    const show=m=>visible(key,m)&&(!index||index===selector.value)&&(effect?.visible(key,m)??true);
    const add=(host,control,caption=label)=>{
      if(key==='arpRate'||key==='arpInterval')return beatField(host,key,caption,initial,show);
      if(key==='arpRepeats')choice(host,key,caption,Array.from({length:max+1},(_,i)=>[i,i?String(i):'Infinite']),initial,Number,show);
      else if(names)choice(host,key,caption,names.map((text,i)=>[i+min,key==='classicMeter'&&i===0?'GR':text]),initial,Number,show);
      else if(scale==='toggle'){
        const glyph=toggleIcons[parameterKey];
        const toggle=()=>save(key,!current()?.[key],b);
        const b=glyph?button(label,glyph,toggle):action(caption,toggle);
        b.dataset.param=key;host.append(b);
        if(caption!==label){b.title=label;b.setAttribute('aria-label',label);}
        bindParameterReset(b,()=>save(key,!!initial,b));
        refresh.push(m=>{
          const pressed=!!m[key];
          b.hidden=!show(m);b.setAttribute('aria-pressed',String(pressed));
          if(glyph==='play')paintIcon(b.firstElementChild,pressed?'pause':'play');
        });
      }else{
        const factor=unit==='%'?100:1;
        numeric(host,{key,label:effect||layoutControls?label:caption,caption,unit,min:min*factor,max:max*factor,initial:initial*factor,scale:factor,
          log:scale==='log',step:scale==='integer'?1:'any'},control,show);
      }
    };
    if(layoutControls){
      if(!layoutControls.has(parameterKey))layoutControls.set(parameterKey,[]);
      layoutControls.get(parameterKey).push(add);
      continue;
    }
    if(arp){arp.control(param,add);continue;}
    if(effect){effect.control(param,add);continue;}
    const discrete=names||scale==='toggle';
    if(front||key==='roomHumidity'||key==='roomMove'){
      add(discrete?options:knobs,true);continue;
    }
    const caption=index?label.replace(/^(Band [A-D]|String \d|Cycle \d|Lane \d) /,''):label;
    const fader=/^(room(SourceLeft|SourceRight|Listener)[XYZ]|crystal[XYZ]|stringOutputDb|bandLevel\d)$/.test(key);
    const number=/Root$|Seed$/.test(key);
    const style=discrete||number?'nodeFields':fader?'nodeFaders':'nodeDials';
    const besideSelector=['traceStepped','traceUnipolar','wakeStyle','wakeDivision','wakeEnable'].includes(parameterKey);
    const host=group(besideSelector?'nodeFields bankSelector':style+(index?' bankControls':''));
    add(host,fader?'fader':!number,caption);
    if(parameterKey==='wakeDivision')host.querySelector('[data-param="wakeEnable'+index+'"]').before(host.lastElementChild);
  }
  for(const banked of [false,true])for(const [style,host] of groups){
    if(style.includes('bank')===banked)element.append(host);
  }
  const strike=(trig,velocity=1)=>request('strikePatchModule',{id,port:trig,velocity});
  const audition=label=>{
    const control=button(label,'play',()=>strike(0));
    control.type='button';
    return control;
  };
  const reset=()=>{
    const control=button('Reset','refresh-cw',()=>strike(1));
    control.type='button';
    options.append(control);
  };
  if(effect?.trigger)options.append(audition(effect.trigger));
  if(kind==='ametista')options.append(options.querySelector('[data-param=amFreeze]'));
  const display=effect?.display??{
    arpeggiator:()=>arp,
    harmonicBand:()=>harmonicBandView(scope,save),
    crystal:()=>{
      const pitch=options.querySelector('select[data-param=crystalRepeatPitch]').parentElement;
      const row=el('div','','crystalPitchRow');
      const reroll=button('Re-roll Repeat Pitches','dice-5',()=>save('crystalRepeatSeed',
        newCrystalRepeatSeed(current()?.crystalRepeatSeed),reroll));
      reroll.type='button';
      pitch.replaceWith(row);row.append(pitch,reroll,audition('Ping'));
      refresh.push(m=>{reroll.hidden=m.crystalRepeatPitch!==8;});
      return crystalModuleView(scope,id);
    },
    cistern:()=>roomModuleView(scope,id),
    loom:()=>{
      arrangeLoomPanel(element,scope,options,knobs,group('nodeFields bankSelector'),place,audition('Strum'));
      return stringModuleView(scope,strike,false,save,current);
    },
    slide:()=>{options.append(audition('Pick'));return stringModuleView(scope,strike,true,save,current);},
    paperTrace:()=>{reset();return traceModuleView(scope,options,id,mirrored,selector);},
    wake:()=>{reset();return wakeModuleView(scope,strike);},
    strata:()=>{
      arrangeStrataPanel(element,scope,options,knobs,detail,place);
      return strataModuleView(scope,options,detail,id);
    }
  }[kind]();
  if(detail.childElementCount&&!detail.parentElement)element.append(detail);
  return {
    update(m){for(const set of refresh)set(m);display.update?.(m);},
    showActivity(m,status){if(status.patchModule)display.paint(m,status.patchModule);}
  };
}

function arrangeLoomPanel(element,scope,options,knobs,selector,place,strum){
  const layout=el('div','','loomLayout');
  const global=el('div','','loomColumn'),local=el('div','','loomColumn');
  const singleString=el('div','','loomStringControls');
  const stringKnobs=el('div','','nodeDials loomStringKnobs');
  const level=el('div');
  const pickup=el('div','','nodeControls nodeDials loomPickup');
  const output=el('div','','nodeControls loomOutput');
  place(knobs,['stringDecay','stringDamp','loomBody','stringCouple','loomExcite']);
  place(options,['stringRoot'],false);
  place(options,['loomTuning','stringScale','loomPattern','stringAuto']);
  options.append(strum);
  place(selector,['loomOn']);
  place(stringKnobs,['loomTune','loomDecay','loomStiff','loomPosition','loomColor'],true,
    {loomTune:'Tune',loomDecay:'Decay',loomStiff:'Stiffness',loomPosition:'Position',loomColor:'Offset'});
  place(level,['loomLevel'],'fader',{loomLevel:'Level'});
  place(pickup,['stringPick','stringWidth','stringRate','stringDensity','loomSpread','loomOctave'],true,{loomOctave:'Register'});
  place(output,['stringOutputDb'],'fader');
  knobs.classList.add('loomTone');
  options.classList.add('nodeControls','loomTuning');
  selector.classList.add('loomStringPicker');
  singleString.append(selector,stringKnobs,level);
  global.append(scope,knobs,options);
  local.append(singleString,pickup,output);
  layout.append(global,local);element.append(layout);
}

function arrangeStrataPanel(element,scope,options,knobs,detail,place){
  const layout=el('div','','strataLayout');
  const table=el('div','','strataColumn'),voice=el('div','','strataColumn');
  const position=el('div','','strataPositions');
  const path=el('div','','strataPathOptions');
  const wrap=el('div','','strataWrap');
  wrap.append(el('span','Wrap'));
  const shape=el('div','','nodeControls strataShape');
  const playback=el('div','','nodeControls strataPlayback');
  const output=el('div','','nodeControls strataOutput');
  place(options,['strataTable','strataDrone']);
  place(position,['strataX','strataY','strataZ']);
  place(path,['strataGridPath']);
  place(wrap,['strataWrapX','strataWrapY','strataWrapZ'],true,{strataWrapX:'X',strataWrapY:'Y',strataWrapZ:'Z'});
  path.append(wrap);
  place(knobs,['strataFM']);
  place(knobs,['strataRoot'],false);
  place(shape,['strataWarp','strataFold','strataTilt','strataSync','strataCrush','strataShuffle']);
  place(playback,['strataGlide','strataTimedGlide','strataReadRate','strataStart','strataWidth'],true,{strataWidth:'Width'});
  place(output,['strataOutputDb'],'fader');
  knobs.classList.add('strataPitch');
  detail.classList.add('strataImport');
  table.append(options,scope,position,path,detail);
  voice.append(knobs,shape,playback,output);
  layout.append(table,voice);element.append(layout);
}

function classicEffectPanel(kind,element,scope,options,knobs){
  const ott=kind==='ott',eq=kind==='eqp1a',limiter=kind==='limiter';
  if(!ott&&!eq&&!limiter&&!['fet76','opto2a','gBus','el8'].includes(kind))return null;
  element.classList.add('effectModulePanel','classicEffectPanel');
  let detector,audio;
  const bandRows=new Map();
  if(ott){
    const bands=el('div','','nodeControls ottBands');
    const headings=el('div','','ottBandHeadings');
    headings.append(el('span','Band'),el('span','Threshold'));
    bands.append(headings);
    for(const band of ['High','Mid','Low']){
      const row=el('div','','ottBandRow');
      row.append(el('span',band));
      bands.append(row);
      bandRows.set('ott'+band+'Gain',row);
      bandRows.set('ott'+band+'Threshold',row);
    }
    knobs.after(bands);
  }
  if(kind==='el8'){
    const row=el('div','','nodeControls classicDetail');
    const switches=label=>{
      const host=el('div','','classicSwitches');
      host.append(el('span',label));row.append(host);return host;
    };
    detector=switches('Detector');audio=switches('Audio');
    knobs.after(row);
  }
  function control({key,scale,names,label},add){
    const bandRow=bandRows.get(key);
    if(bandRow)add(bandRow,key.endsWith('Gain')?'fader':true,'');
    else if(/^el8Detector/.test(key))add(detector,true);
    else if(key==='el8AudioHp')add(audio,true);
    else if(names||scale==='toggle')add(options,true);
    else add(knobs,true,({optoEmphasis:'Emphasis',optoPeak:'Peak Red.',busSideHp:'SC HP'})[key]??label);
  }
  return {control,visible:(key,m)=>!limiter||key!=='limitRelease'||!m.limitAuto,
    display:ott?ottGainDisplay(scope):eq?passiveResponseDisplay(scope):classicMeterDisplay(scope,limiter)};
}

function classicMeterDisplay(scope,limiter=false){
  const svg=moduleGraph(scope,limiter?'Limiter gain reduction and output peak':'Compressor gain reduction and levels',limiter?90:68);
  facePart(svg,'rect',{x:13,y:33,width:254,height:8,rx:2,class:'classicMeterLane'});
  const fill=facePart(svg,'rect',{x:13,y:33,width:0,height:8,rx:2,class:'classicMeterFill'});
  const name=graphText(svg,13,19,'Gain Reduction','graphKey');
  const reading=graphText(svg,267,19,'0.0 dB','graphReading','end');
  const marks=Array.from({length:5},(_,i)=>{
    const at=13+254*i/4;
    faceLine(svg,at,43,at,48,'graphGrid');
    return graphText(svg,at,60,'','graphLabel',i===0?'start':i===4?'end':'middle');
  });
  const output=limiter?graphText(svg,267,81,'','graphReading','end'):null;
  if(limiter)graphText(svg,13,81,'Output Peak','graphKey');
  let latest;
  function draw(mode){
    const value=latest?.[mode]??(mode?-96:0);
    const ratio=bounded(mode?(value+48)/48:value/28,0,1);
    fill.setAttribute('width',254*ratio);
    name.textContent=['Gain Reduction','Input','Output'][mode];
    reading.textContent=mode&&value<=-96?'':currentText(mode?value:-value)+(mode?' dBFS':' dB');
    const scale=mode?['−48','−36','−24','−12','0']:['0','−7','−14','−21','−28'];
    marks.forEach((mark,i)=>mark.textContent=scale[i]);
    if(output)output.textContent=latest?.[2]>-96?currentText(latest[2])+' dBFS':'';
  }
  draw(0);
  return {update(m){draw(m.classicMeter??0);},paint(m,r){latest=r.data;draw(m.classicMeter??0);}};
}

function ottGainDisplay(scope){
  const svg=moduleGraph(scope,'Low, mid and high band gain change',100);
  const rows=['Low','Mid','High'].map((band,i)=>{
    const at=19+i*29;
    graphText(svg,12,at+3,band,'graphKey');
    facePart(svg,'rect',{x:54,y:at-5,width:162,height:10,rx:2,class:'classicMeterLane'});
    const fill=facePart(svg,'rect',{x:135,y:at-5,width:0,height:10,rx:2,class:'classicMeterFill'});
    faceLine(svg,135,at-7,135,at+7,'graphAxis');
    const readout=graphText(svg,267,at+3,'+0.0 dB','graphReading','end');
    return {fill,readout};
  });
  return {paint(m,r){
    rows.forEach(({fill,readout},i)=>{
      const change=r.data[i]??0,width=81*bounded(Math.abs(change)/24,0,1);
      fill.setAttribute('x',change<0?135-width:135);
      fill.setAttribute('width',width);
      readout.textContent=(roundTenth(change)<0?'':'+')+currentText(change)+' dB';
    });
  }};
}

function passiveResponseDisplay(scope){
  const svg=moduleGraph(scope,'Passive equalizer frequency response',104);
  const y=db=>49-1.8*bounded(db,-22,22);
  for(const level of [18,0,-18]){
    faceLine(svg,35,y(level),268,y(level),level===0?'graphAxis':'graphGrid');
    graphText(svg,29,y(level)+3,String(level),'graphLabel','end');
  }
  for(const [x,label] of [[35,'20 Hz'],[89,'100'],[167,'1k'],[245,'10k']]){
    faceLine(svg,x,14,x,86,'graphGrid');
    graphText(svg,x,99,label,'graphLabel','middle');
  }
  const curve=modulePath(svg,'moduleTrace');
  curve.setAttribute('d','M35 49 H268');
  return {paint(m,r){
    if(r.data.length>1)curve.setAttribute('d',pathPoints(r.data.map((level,i)=>[35+233*i/(r.data.length-1),y(level)])));
  }};
}

function effectModulePanel(kind,element,scope,options,knobs,refresh){
  const texture=['clouds','typhoon','mesoTyphoon','typhoonUnified'].includes(kind);
  const merged=kind==='typhoonUnified',meso=kind==='mesoTyphoon';
  const spectral=kind==='spectralCompressor';
  if(!texture&&!spectral&&kind!=='ametista')return null;
  element.classList.add('effectModulePanel',texture?'textureModulePanel':spectral?'spectralModulePanel':'ametistaModulePanel');
  const details=el('div','','modKnobs effectDetails');
  const faders=el('div','','nodeControls textureFaders');
  const repeatOptions=kind==='typhoon'||merged?el('div','','nodeControls nodeFields textureRepeatOptions'):null;
  let section;
  if(texture){
    knobs.before(faders);
    if(repeatOptions)knobs.after(repeatOptions);
  }
  else{
    const row=el('div','','nodeControls nodeFields effectSections');
    knobs.after(row,details);
    section=selectField(row,'Controls');
    const pages=spectral?['Threshold Curve','Knees & Limits']:['Space','Chimes'];
    for(const page of pages)section.append(new Option(page,page));
    section.onchange=refresh;
  }
  const baseSliders=['texturePosition','textureDensity','textureSize','textureShape'];
  const extraFaders=new Set(['textureOliverbDecay','textureOliverbSize','textureOliverbDamping',
    'textureRepeat','textureRepeatSize','mesoPreDecay','mesoPostDecay',
    'mesoFuzz','mesoTone','mesoAttack','mesoDecay','mesoSustain','mesoRelease']);
  const oliverb=new Set(['texturePosition','texturePitch','textureFeedback','textureReverb']);
  const main=new Set(spectral?['specThreshold','specDown','specUp','specAttack','specRelease','specMix','specGain']
    :['amMix','amShimmer','amSize','amDecay','amPreDelay']);
  function visible(key,m){
    if(spectral){
      if(['specCenter','specSlope','specCurve'].includes(key))return section.value==='Threshold Curve'&&m.specMode!==1;
      if(/^spec(?:DownKnee|UpKnee|RollOff|UpLimit)$/.test(key))return section.value==='Knees & Limits';
      return true;
    }
    if(!texture){
      if(key.startsWith('amChime')||key==='amOctave')return section.value==='Chimes';
      return !['amTone','amSwell','amMotion','amDensity','amWidth'].includes(key)||section.value==='Space';
    }
    const mode=m.textureMode;
    const shoegaze=(merged&&mode===8)||(meso&&mode===6);
    const pendulum=(merged&&mode===9)||(meso&&mode===7);
    const adsr=(merged&&mode===10)||(meso&&mode===8);
    const repeat=(merged||kind==='typhoon')&&mode===6;
    if(['textureMode','textureMix','textureWetGain'].includes(key))return true;
    if(key==='textureQuality'||key==='textureFreeze')return !(shoegaze||pendulum||adsr);
    if(key.startsWith('meso')){
      if(/^meso(?:Pre|Post|Fuzz|Tone|Feedback|ModDepth)/.test(key))return shoegaze;
      if(/^meso(?:Attack|Decay|Sustain|Release)$/.test(key))return pendulum||adsr;
      return pendulum;
    }
    if(key.startsWith('textureOliverb'))return mode===4;
    if(key.startsWith('textureRepeat'))return repeat;
    if(key==='textureResonestorDrive')return mode===5;
    if(key==='texturePitch'&&pendulum)return true;
    if(shoegaze||pendulum||adsr)return false;
    if(mode===4)return oliverb.has(key);
    if(repeat)return key==='texturePitch';
    return true;
  }
  function control({key,label,names,scale},add){
    if(texture){
      if(names&&key.startsWith('textureRepeat'))add(repeatOptions,true);
      else if(names||scale==='toggle')add(options,true);
      else if(baseSliders.includes(key)||extraFaders.has(key))add(faders,'verticalFader');
      else add(knobs,true);
    }else if(key==='amOctave')add(details,true);
    else if(names||scale==='toggle')add(options,true);
    else add(main.has(key)?knobs:details,true,({specDown:'Down',specUp:'Up'})[key]??label);
  }
  const display=spectral?spectralDynamicsView(scope):effectSignalView(scope,kind);
  return {control,visible,display,trigger:texture?'Trigger':null};
}

function effectSignalView(scope,kind){
  const svg=moduleGraph(scope,'Effect output and freeze state',78);
  const trace=modulePath(svg,'moduleTrace');
  for(const y of [24,39,54])faceLine(svg,7,y,273,y,'graphGrid');
  const status=graphText(svg,10,70,'','graphKey');
  const peak=graphText(svg,270,70,'','graphReading','end');
  function update(m){
    const frozen=m.textureFreeze||m.amFreeze;
    status.textContent=frozen?(kind==='ametista'?'Crystallized':'Frozen'):'';
  }
  return {update,paint(m,r){
    const points=r.data.map((v,i)=>[8+264*i/Math.max(1,r.data.length-1),39-28*Math.max(-1,Math.min(1,v))]);
    trace.setAttribute('d',pathPoints(points));
    status.textContent=r.position>.5?(kind==='ametista'?'Crystallized':'Frozen'):'';
    peak.textContent=r.level>0?currentText(Math.max(-96,20*Math.log10(r.level)))+' dBFS':'';
  }};
}

function spectralDynamicsView(scope){
  const svg=moduleGraph(scope,'Spectral level, threshold and gain change',112);
  const mapDb=db=>42-(Math.max(-96,Math.min(12,db))+42)*.57;
  for(const [db,label] of [[0,'0'],[-36,'−36'],[-72,'−72']]){
    const y=mapDb(db);
    faceLine(svg,32,y,270,y,'graphGrid');
    graphText(svg,26,y+3,label,'graphLabel','end');
  }
  for(const [x,label] of [[32,'20 Hz'],[87,'100'],[166,'1k'],[245,'10k']]){
    faceLine(svg,x,11,x,88,'graphGrid');
    graphText(svg,x,104,label,'graphLabel','middle');
  }
  const input=modulePath(svg,'moduleTrace');
  const threshold=modulePath(svg,'moduleGuide');
  faceLine(svg,32,82,270,82,'graphGrid');
  const gain=modulePath(svg,'moduleTrace dynamicsGain');
  const status=graphText(svg,270,12,'','graphReading','end');
  function update(m){
    if(m.specMode===1){threshold.setAttribute('d','');return;}
    const points=Array.from({length:48},(_,i)=>{
      const x=i/47,octave=Math.log2(20*1000**x/m.specCenter);
      return [32+238*x,mapDb(m.specThreshold+m.specSlope*octave+m.specCurve*octave*octave)];
    });
    threshold.setAttribute('d',pathPoints(points));
  }
  return {update,paint(m,r){
    const count=Math.floor(r.data.length/3);
    if(!count){update(m);return;}
    for(const [index,path] of [input,threshold,gain].entries()){
      const points=r.data.slice(index*count,(index+1)*count)
        .map((db,i)=>[32+238*i/Math.max(1,count-1),index<2?mapDb(db):82-.33*Math.max(-30,Math.min(24,db))]);
      path.setAttribute('d',pathPoints(points));
    }
    status.textContent=r.mode&&!r.position?'Sidechain unconnected':r.level>0?currentText(r.level)+' dB GR':'';
  }};
}

function arpeggiatorView(element,scope,options,knobs,save,current,addRateModulation){
  const left=el('div','','arpPattern'),right=el('div','','arpTiming');
  const tonality=el('div','','arpKey'),velocity=el('div','','arpVelocity'),timing=el('div','','arpFields');
  const dynamics=el('div','','arpFields'),restart=el('div','','arpFields');
  const groups={arpOffset:timing,arpGroove:timing,arpRetrigger:restart,arpInterval:restart,
    arpRoot:tonality,arpScale:tonality,arpRepeats:tonality,arpVelocity:velocity,arpVelRetrig:velocity,
    arpDecay:dynamics,arpTarget:dynamics,arpStyle:options,arpHold:options,arpSync:options};
  left.append(options,scope,knobs,tonality);right.append(timing,restart,velocity,dynamics);element.replaceChildren(left,right);
  const graph=moduleGraph(scope,'Arpeggio pattern',76);
  const grid=facePart(graph,'g',{'aria-hidden':'true'}),notes=facePart(graph,'g',{});
  for(let i=0;i<4;i++)faceLine(grid,8,11+18*i,272,11+18*i,'graphGrid');
  let nameCount=0,rateDial,lastPattern,marks=[];
  const cycle=dir=>{
    const b=button(dir<0?'Previous Style':'Next Style','chevron-right',()=>{
      const m=current();if(m)return save('arpStyle',(m.arpStyle+dir+nameCount)%nameCount,b);
    });
    b.classList.add(dir<0?'arpPrevious':'arpNext');return b;
  };
  function control({key,names,initial,max},add){
    const parent=groups[key]??knobs;
    if(key==='arpStyle'){
      nameCount=names.length;parent.append(cycle(-1));add(parent,false);
      parent.lastElementChild.firstChild.remove();parent.append(cycle(1));
    }else if(key==='arpSwing'){
      add(right,true);
      timing.after(right.lastElementChild);
    }else if(key==='arpRate'){
      const wrap=el('div','','modDial arpRate'),picker=add(wrap,false);
      const model={type:'knob',name:'Rate',min:0,max:picker.count-1,step:1,fineStep:1,value:0};
      const face=makeSurfaceFace(model,v=>act(()=>picker.step(bounded(Math.round(v),0,model.max),input))(),'map');
      addRateModulation(face,key);
      const input=face.element.querySelector('button');
      face.element.querySelector('svg').setAttribute('viewBox','22 8 68 64');
      bindParameterReset(input,()=>save(key,initial,input));
      picker.select.parentElement.firstChild.remove();
      wrap.prepend(el('span','Rate','modCaption'),face.element);parent.append(wrap);
      rateDial=m=>{
        wrap.hidden=!m.arpSync;model.value=Math.max(0,picker.index(m));face.display(model.value);
        input.setAttribute('aria-valuetext',picker.text(m));
      };
    }else{
      const caption={arpDegrees:'Distance',arpTime:'Rate',arpVelRetrig:'Retrig'}[key];
      add(parent,parent===knobs,caption);
    }
  }
  function paint(m,reading){
    const {data,position,mode}=reading;
    if(!data.length)return;
    const signature=mode+'|'+data.join();
    if(lastPattern!==signature){
      lastPattern=signature;marks=[];notes.replaceChildren();
      const low=Math.min(...data),high=Math.max(...data);
      const columns=mode?4:data.length,dx=264/columns,w=Math.min(24,dx*.72);
      const h=mode?Math.max(1,Math.min(8,48/data.length)):8;
      for(let i=0;i<columns;i++){
        const step=facePart(notes,'g',{});marks.push(step);
        for(const value of mode?data:[data[i]]){
          const y=high===low?38:65-54*(value-low)/(high-low);
          facePart(step,'rect',{x:8+dx*(i+.5)-w/2,y:y-h/2,width:w,height:h,rx:Math.min(2,w/3),class:'arpNote'});
        }
      }
    }
    marks.forEach((note,i)=>note.classList.toggle('active',!m?.bypass&&position>=0&&i===position%marks.length));
  }
  function update(m){
    rateDial(m);
    for(const [host,disabled] of [[restart,m.arpRetrigger!==2],[dynamics,!m.arpVelocity],[velocity,!m.arpVelocity]]){
      for(const field of host.querySelectorAll('[data-param]')){
        if(field.dataset.param==='arpRetrigger'||field.dataset.param==='arpVelocity')continue;
        field.disabled=disabled;
      }
    }
    tonality.querySelector('[data-param=arpRoot]').disabled=m.arpScale===11;
  }
  return {control,update,paint};
}

function moduleGraph(scope,label,height){
  return facePart(scope,'svg',{viewBox:'0 0 280 '+height,role:'group','aria-label':label,class:'moduleMonitor'});
}

function modulePath(svg,css){return facePart(svg,'path',{class:css,fill:'none'});}
function graphText(svg,x,y,value='',css='graphLabel',anchor='start'){
  const text=facePart(svg,'text',{x,y,class:css,'text-anchor':anchor});
  text.textContent=value;
  return text;
}
function pathPoints(points){return points.map(([x,y],i)=>(i?'L':'M')+x.toFixed(2)+' '+y.toFixed(2)).join(' ');}
function graphCoords(svg,event){
  const p=new DOMPoint(event.clientX,event.clientY).matrixTransform(svg.getScreenCTM().inverse());
  return {x:p.x,y:p.y};
}
function moduleKeys(target,call,desc){
  target.setAttribute('role','button');target.setAttribute('tabindex','0');target.setAttribute('aria-label',desc);
  target.onclick=act(call);
  target.onkeydown=e=>{
    if(e.key!=='Enter'&&e.key!==' ')return;
    e.preventDefault();e.stopPropagation();act(call)(e);
  };
}

function harmonicBandView(scope,save){
  const svg=moduleGraph(scope,'Input spectrum in dBFS and harmonic bands',148);
  const left=35,right=264,top=30,bottom=91,lastHarmonic=47*.75;
  const x=harmonic=>left+(right-left)*Math.log1p(harmonic)/Math.log1p(lastHarmonic);
  const pitch=graphText(svg,right,18,'','graphReading','end');
  graphText(svg,12,18,'Input · dBFS');
  for(const [value,y] of [['0',top],['−36',(top+bottom)/2],['−72',bottom]]){
    faceLine(svg,left,y,right,y,y===bottom?'graphAxis':'graphGrid');
    graphText(svg,left-5,y+3.5,value,'graphLabel','end');
  }
  for(const harmonic of [1,2,4,8,16,32]){
    const at=x(harmonic);
    faceLine(svg,at,top,at,bottom,'graphGrid');
    graphText(svg,at,108,harmonic+'×','graphLabel','middle');
  }
  faceLine(svg,left,top,left,bottom,'graphAxis');
  const area=facePart(svg,'path',{class:'spectrumArea'}),spectrum=modulePath(svg,'moduleTrace');
  faceLine(svg,12,116,268,116,'graphDivider');
  const guides=Array.from({length:4},(_,i)=>{
    const guide=facePart(svg,'g',{'data-lane':i,'aria-hidden':'true'});
    faceLine(guide,0,top,0,bottom,'moduleGuide');
    facePart(guide,'circle',{cy:top,r:2.8,class:'moduleDot'});
    return guide;
  });
  const markers=guides.map((_,i)=>{
    const at=12+i*65,letter='ABCD'[i];
    const group=facePart(svg,'g',{class:'bandMarker','data-lane':i});
    facePart(group,'rect',{x:at,y:122,width:61,height:20,rx:3,class:'graphButton'});
    graphText(group,at+8,136,letter,'graphKey');
    const center=graphText(group,at+54,136,'','graphReading','end');
    return {group,center,letter};
  });
  return {paint(m,r){
    const d=pathPoints(r.data.slice(0,48).map((v,i)=>[x(i*.75),bottom-(bottom-top)*bounded(v,0,1)]));
    spectrum.setAttribute('d',d);
    area.setAttribute('d',d+'V'+bottom+'H'+left+'Z');
    for(const [i,{group,center,letter}] of markers.entries()){
      const harmonic=r.data[48+2*i]??i+1,active=r.data[49+2*i]>0;
      const param='bandEnable'+(i+1),value=roundTenth(harmonic)+'×';
      guides[i].setAttribute('transform','translate('+x(bounded(harmonic,0,lastHarmonic))+' 0)');
      guides[i].setAttribute('visibility',harmonic<=lastHarmonic?'visible':'hidden');
      guides[i].classList.toggle('inactive',!active);
      group.classList.toggle('inactive',!active);
      group.setAttribute('aria-pressed',String(!!m[param]));
      center.textContent=value;
      moduleKeys(group,()=>save(param,!m[param]),'Toggle Band '+letter+' · '+value);
    }
    pitch.textContent=(r.mode?'Following ':'Tune ')+frequencyText(r.level);
  }};
}

function crystalModuleView(scope,id){
  const svg=moduleGraph(scope,'Crystal emitters and early reflections at the first output',150);
  const cx=199,cy=45,left=12,right=268,baseline=126;
  const mode=graphText(svg,left,22,'','graphReading');
  faceLine(svg,130,11,130,79,'graphDivider');
  faceLine(svg,138,cy,260,cy,'graphGrid');
  faceLine(svg,cx,10,cx,80,'graphGrid');
  const shape=modulePath(svg,'moduleRoomOutline');
  const dots=[0,1].map(i=>{
    const key=facePart(svg,'g',{'data-lane':i}),y=45+20*i;
    facePart(key,'circle',{cx:16,cy:y-3.5,r:3.5,class:'moduleDot'});
    graphText(key,26,y,'Source '+(i+1));
    return facePart(svg,'circle',{r:4.3,'data-lane':i,class:'moduleDot'});
  });
  const projection=facePart(svg,'rect',{x:133,y:5,width:132,height:79,fill:'transparent',class:'editableMonitor'});
  facePart(projection,'title',{}).textContent='Set source positions';
  faceLine(svg,left,86,right,86,'graphDivider');
  graphText(svg,left,101,'Early Reflections','graphReading');
  const ticks=[0,.5,1].map((position,i)=>{
    const at=left+position*(right-left);
    faceLine(svg,at,106,at,baseline+3,'graphGrid');
    return graphText(svg,at,142,'','graphLabel',['start','middle','end'][i]);
  });
  faceLine(svg,left,baseline,right,baseline,'graphAxis');
  const reflections=modulePath(svg,'reflectionTaps');
  let scale=58;
  projection.onpointerdown=e=>{
    if(e.button!==0)return;
    e.preventDefault();e.stopPropagation();
    trackPointer(projection,e,()=>{},up=>{
      const {x,y}=graphCoords(svg,up);
      return editInspector(p=>{
        const m=modById(id,p);if(!m)return false;
        m.crystalX=bounded((x-cx)/(scale*.37),-1,1);m.crystalY=bounded((y-cy)/(scale*.37),-1,1);
      });
    },()=>{});
  };
  return {paint(m,r){
    const border=Array.from({length:24},(_,i)=>[r.data[7+2*i]??0,r.data[8+2*i]??0]);
    const extentX=Math.max(.1,...border.map(([x])=>Math.abs(x)));
    const extentY=Math.max(.1,...border.map(([,y])=>Math.abs(y)));
    scale=Math.min(58/extentX,33/extentY);
    shape.setAttribute('d',pathPoints(border.map(([x,y])=>[cx+scale*x,cy+scale*y]))+'Z');
    dots.forEach((dot,i)=>{
      dot.setAttribute('cx',cx+(r.data[1+i*2]??0)*scale);
      dot.setAttribute('cy',cy+(r.data[2+i*2]??0)*scale);
    });
    const pairs=r.data.slice(55),latest=Math.max(.002,...pairs.filter((_,i)=>i%2===0));
    const order=10**Math.floor(Math.log10(latest));
    const end=order*([1,2,5].find(value=>value*order>=latest)??10);
    const peak=Math.max(.001,...pairs.filter((_,i)=>i%2===1));
    ticks.forEach((tick,i)=>{
      const span=end*i/2;
      tick.textContent=end>=1?roundTenth(span)+' s':roundTenth(span*1000)+' ms';
    });
    const paths=[];
    for(let i=0;i+1<pairs.length;i+=2){
      const x=left+(right-left)*pairs[i]/end;
      paths.push('M'+x.toFixed(2)+' '+baseline+'v-'+(19*pairs[i+1]/peak).toFixed(2));
    }
    reflections.setAttribute('d',paths.join(' '));
    mode.textContent=r.mode?'Delay · '+moduleTime(m.crystalTimeMs):'Chamber · '+roundTenth(m.crystalSize)+' m';
  }};
}

function roomModuleView(scope,id){
  const svg=moduleGraph(scope,'Cistern room plan with left source, right source, and listener',144);
  const floor=facePart(svg,'g',{'aria-hidden':'true'});
  const markers=['Left Source','Right Source','Listener'].map((label,i)=>{
    const g=facePart(svg,'g',{class:'roomPosition','data-lane':i});
    facePart(g,'title',{}).textContent=label;
    facePart(g,'circle',{r:7.5});
    graphText(g,0,3.5,'LRM'[i],'graphMarker','middle');
    g.setAttribute('aria-label',label);
    return g;
  });
  faceLine(svg,12,121,268,121,'graphDivider');
  const info=graphText(svg,12,137,'','graphReading');
  const freeze=graphText(svg,268,137,'','graphKey','end');
  let rectangle=[16,8,248,106],signature='',dragging=-1;
  markers.forEach((marker,i)=>{
    marker.onpointerdown=e=>{
      if(e.button!==0)return;
      e.preventDefault();e.stopPropagation();
      dragging=i;
      const move=event=>{
        const pt=graphCoords(svg,event),[x,y,w,h]=rectangle;
        const nx=bounded((pt.x-x)/w,0,1),ny=bounded((pt.y-y)/h,0,1);
        marker.setAttribute('transform','translate('+(x+nx*w)+' '+(y+ny*h)+')');
        return {x:nx*2-1,y:ny*2-1};
      };
      trackPointer(marker,e,move,async up=>{
        const p=move(up),key=['roomSourceLeft','roomSourceRight','roomListener'][i];
        try{
          await editInspector(patch=>{
            const m=modById(id,patch);if(!m)return false;m[key+'X']=p.x;m[key+'Y']=p.y;
          });
        }finally{dragging=-1;}
      },()=>{dragging=-1;});
    };
  });
  return {paint(m,r){
    const [, , , , , ,width,height]=r.data;
    if(!width||!height)return;
    const scale=Math.min(248/width,104/height),w=width*scale,h=height*scale;
    rectangle=[(280-w)/2,62-h/2,w,h];
    const [x,y]=rectangle;
    const key=JSON.stringify([r.mode,width,height]);
    if(signature!==key){
      signature=key;floor.replaceChildren();
      const cells=r.data.slice(8),dx=w/16,dy=h/16,outline=[];
      cells.forEach((air,i)=>{
        if(air<=0)return;
        const col=i%16,row=Math.floor(i/16),a=x+col*dx,b=y+row*dy;
        facePart(floor,'rect',{x:a,y:b,width:dx,height:dy,class:'roomCell',opacity:air*.68+.32});
        if(!col||!cells[i-1])outline.push('M'+a+' '+b+'v'+dy);
        if(col===15||!cells[i+1])outline.push('M'+(a+dx)+' '+b+'v'+dy);
        if(!cells[i-16])outline.push('M'+a+' '+b+'h'+dx);
        if(!cells[i+16])outline.push('M'+a+' '+(b+dy)+'h'+dx);
      });
      modulePath(floor,'roomBoundary').setAttribute('d',outline.join(' '));
    }
    markers.forEach((marker,i)=>{
      if(i!==dragging)marker.setAttribute('transform','translate('+(x+w*r.data[i*2])+' '+(y+h*r.data[i*2+1])+')');
    });
    info.textContent=roundTenth(width*m.roomScale)+' × '+roundTenth(height*m.roomScale)+' m';
    freeze.textContent=r.position?'Frozen':'';
  }};
}

function stringModuleView(scope,strike,slide,save,current){
  const svg=moduleGraph(scope,'Eight playable strings with pitch and activity',163),strings=[];
  const left=30,right=207,barX=value=>left+(right-left)*(value+12)/36;
  faceLine(svg,12,142,268,142,'graphDivider');
  const tag=graphText(svg,12,156,'','graphReading');
  for(let i=0;i<8;++i){
    const y=13+i*17.5;
    const group=facePart(svg,'g',{class:'moduleString'});
    facePart(group,'rect',{x:8,y:y-8.5,width:264,height:17,rx:2,class:'stringLane'});
    faceLine(group,left,y,right,y,'stringRest');
    const line=modulePath(group,'moduleTrace');
    facePart(group,'circle',{cx:left,cy:y,r:1.8,class:'stringAnchor'});
    facePart(group,'circle',{cx:right,cy:y,r:1.8,class:'stringAnchor'});
    graphText(group,17,y+3.5,String(i+1),'graphReading','middle');
    const pitch=graphText(group,268,y+3.5,'','graphLabel','end');
    moduleKeys(group,e=>{
      const velocity=e?.detail>0?bounded(.36+graphCoords(svg,e).x*240/280/300,.36,1):.85;
      return strike(i+3,velocity);
    },'Play String '+(i+1));
    strings.push({group,line,pitch,y});
  }
  const rod=slide?faceLine(svg,barX(0),8,barX(0),139,'steelBar'):null;
  let highlight,draggingBar=false;
  if(rod){
    rod.setAttribute('role','slider');rod.setAttribute('tabindex','0');rod.setAttribute('aria-label','Slide Position');
    rod.setAttribute('aria-valuemin','-12');rod.setAttribute('aria-valuemax','24');
    highlight=faceLine(svg,barX(0),8,barX(0),139,'steelBarHighlight');
    highlight.setAttribute('aria-hidden','true');
    rod.onpointerdown=e=>{
      if(e.button!==0)return;e.preventDefault();
      const value=event=>bounded((graphCoords(svg,event).x-left)*36/(right-left)-12,-12,24);
      draggingBar=true;
      trackPointer(rod,e,move=>bar(value(move)),async up=>{
        const next=value(up);bar(next);
        try{await save('slidePosition',next,rod);}
        finally{draggingBar=false;}
      },()=>{draggingBar=false;});
    };
    rod.onkeydown=act(e=>{
      if(!['ArrowLeft','ArrowRight'].includes(e.key))return;
      e.preventDefault();e.stopPropagation();
      return save('slidePosition',bounded(current().slidePosition+(e.key==='ArrowLeft'?-1:1)*(e.shiftKey?.1:1),-12,24),rod);
    });
  }
  function bar(value){
    const x=barX(value);
    for(const pointer of [rod,highlight]){
      pointer.setAttribute('x1',x);pointer.setAttribute('x2',x);
    }
    const text=String(roundTenth(value));
    rod.setAttribute('aria-valuenow',text);rod.setAttribute('aria-valuetext',text+' st');
    tag.textContent='Bar '+text+' st';
  }
  let phase=0;
  return {paint(m,r){
    for(const [i,{group,line,pitch,y}] of strings.entries()){
      const energy=Math.sqrt(bounded(r.data[i*2]??0,0,1)),hz=r.data[i*2+1];
      const bend=(y+Math.sin(phase+i*1.8)*energy*9).toFixed(2);
      line.setAttribute('d','M'+left+' '+y+'Q'+(left+right)/2+' '+bend+' '+right+' '+y);
      line.style.opacity=String(energy);
      pitch.textContent=hz?frequencyText(hz):'';
      group.setAttribute('aria-label','Play String '+(i+1)+(hz?' · '+pitch.textContent:''));
      group.classList.toggle('inactive',!slide&&!m['loomOn'+(i+1)]);
    }
    phase+=1.6;
    if(slide){if(!draggingBar)bar(r.position);}
    else tag.textContent=['Hammer','Pluck','Bow','Wind'][r.mode]??'Pluck';
  }};
}

function traceModuleView(scope,options,id,mirrored,selector){
  const svg=moduleGraph(scope,'Draw four modulation lanes with the pointer',206),lanes=[];
  const left=30,right=268,top=7,height=44,span=right-left,bottom=top+4*height,range=18;
  for(const amount of [0,.25,.5,.75,1]){
    const x=left+span*amount;
    faceLine(svg,x,top,x,bottom,'graphGrid');
    graphText(svg,x,199,amount*100+'%','graphLabel',amount===0?'start':amount===1?'end':'middle');
  }
  let erasing=false,draft=[],draftLane=-1;
  for(let i=0;i<4;++i){
    const y=top+i*height,origin=y+height/2;
    const cell=facePart(svg,'g',{'data-lane':i});
    faceLine(cell,12,y,268,y,'graphDivider');
    faceLine(cell,left,origin,right,origin,'graphAxis');
    faceLine(cell,13,origin-5,13,origin+5,'paperLaneIndex');
    graphText(cell,22,origin+3.5,String(i+1),'graphKey','middle');
    const ink=facePart(cell,'path',{class:'paperInk'}),line=modulePath(cell,'paperLine');
    const offset=faceLine(cell,left,y+1,left,y+height-1,'paperOffset');
    lanes.push({line,ink,offset,origin});
  }
  faceLine(svg,12,bottom,right,bottom,'graphDivider');
  const playhead=facePart(svg,'g',{class:'paperPlayhead','aria-hidden':'true'});
  faceLine(playhead,0,top,0,bottom,'paperHead');
  facePart(playhead,'path',{d:'M-3 7H3L0 11Z',class:'paperHeadCap'});
  const preview=modulePath(svg,'paperPreview');
  svg.classList.add('editableMonitor');
  const erase=button('Erase','eraser',()=>{erasing=!erasing;erase.setAttribute('aria-pressed',String(erasing));});
  erase.type='button';erase.setAttribute('aria-pressed','false');options.append(erase);
  const clear=button('Clear Lane','trash-2',()=>draw(Number(selector.value)-1,[{x:0,y:0}],-2));
  clear.type='button';selector.closest('.bankSelector').append(clear);
  function draw(index,points,pressure){
    return queueGraphEdit(async session=>{
      const patch=await request('drawPatchModule',{id,lane:index,stroke:points,pressure});
      if(state!==session)return;
      state.patch=patch;
      if(sharinganRuntime){runtimeMirrors?.update();return;}
      if(!mirrored)notice();
      modified();renderPatch();
    });
  }
  svg.onpointerdown=e=>{
    if(e.button!==0||e.ctrlKey)return;
    const {y}=graphCoords(svg,e);
    if(y>bottom)return;
    e.preventDefault();e.stopPropagation();
    const lane=draftLane=bounded(Math.floor((y-top)/height),0,3);
    selector.value=String(lane+1);selector.onchange();
    const {origin}=lanes[lane];
    draft=[];
    const append=event=>{
      const p=graphCoords(svg,event);
      const pt={x:bounded((p.x-left)/span,0,1),y:bounded((origin-p.y)/range,-1,1)};
      const last=draft.at(-1);
      if(last && Math.hypot(last.x-pt.x,last.y-pt.y)<.002)return;
      if(draft.length===256)draft=draft.filter((_,i)=>i%2===0);
      draft.push(pt);
      preview.setAttribute('d',pathPoints(draft.map(q=>[left+q.x*span,origin-q.y*range])));
    };
    append(e);
    function cancel(){draft=[];draftLane=-1;preview.setAttribute('d','');}
    trackPointer(svg,e,append,async up=>{
      append(up);const points=draft,index=draftLane;
      try{await draw(index,points,erasing?-1:currentThickness(index));}
      finally{cancel();}
    },cancel);
  };
  function currentThickness(index){return modById(id)?.['traceThick'+(index+1)]??.75;}
  return {paint(_m,r){
    const x=left+r.position*span;
    playhead.setAttribute('transform','translate('+x+' 0)');
    for(const [i,{line,ink,offset,origin}] of lanes.entries()){
      const lines=[],bands=[];
      let run=[];
      function finishRun(){
        if(!run.length)return;
        lines.push(pathPoints(run)+(run.length===1?'h.25':''));
        if(run.length>1){
          const upper=pathPoints(run.map(([x,y,w])=>[x,y-w]));
          const lower=pathPoints(run.reverse().map(([x,y,w])=>[x,y+w]));
          bands.push(upper+'L'+lower.slice(1)+'Z');
        }
        run=[];
      }
      for(let j=0;j<96;++j){
        const a=(i*96+j)*2,weight=r.data[a+1]??0;
        if(weight>.001)run.push([left+j*span/95,origin-range*(r.data[a]??0),weight*3]);
        else finishRun();
      }
      finishRun();
      line.setAttribute('d',lines.join(' '));ink.setAttribute('d',bands.join(' '));
      const at=left+(r.data[768+i]??0)*span;
      offset.setAttribute('x1',at);offset.setAttribute('x2',at);
      offset.setAttribute('visibility',Math.abs(at-x)<1?'hidden':'visible');
    }
  }};
}

function wakeModuleView(scope,strike){
  const svg=moduleGraph(scope,'Wake trail map and cycle scores',166);
  const side=146,cell=side/24;
  const area=facePart(svg,'g',{transform:'translate(15 10)'});
  const board=facePart(area,'rect',{width:side,height:side,rx:2,class:'wakeGridBase'});
  facePart(board,'title',{}).textContent='24 × 24 trail preview';
  const trails=[],heads=[],scores=[];
  for(let i=1;i<8;++i){
    const at=i*side/8;
    faceLine(area,0,at,side,at,'graphGrid');
    faceLine(area,at,0,at,side,'graphGrid');
  }
  faceLine(svg,174,10,174,156,'graphDivider');
  graphText(svg,184,23,'Score','graphReading');
  const size=graphText(svg,268,154,'','graphLabel','end');
  for(let i=0;i<4;++i){
    trails.push(facePart(area,'path',{class:'wakeTrail','data-lane':i}));
    const y=30+28*i,button=facePart(svg,'g',{class:'wakeScore','data-lane':i});
    facePart(button,'rect',{x:184,y,width:84,height:22,rx:3,class:'graphButton'});
    facePart(button,'circle',{cx:194,cy:y+11,r:3.1,class:'moduleDot'});
    graphText(button,203,y+15,String(i+1),'graphKey');
    const score=graphText(button,260,y+15,'0','graphReading','end');
    moduleKeys(button,()=>strike(i+2),'Turn Cycle '+(i+1));scores.push({button,score});
  }
  // The engine sends a 24 by 24 projection of the grid for every topology.
  const cellPaths=Array.from({length:24*24},(_,i)=>
    'M'+((i%24)*cell).toFixed(2)+' '+(Math.floor(i/24)*cell).toFixed(2)+'h'+cell.toFixed(2)+'v'+cell.toFixed(2)+'h-'+cell.toFixed(2)+'Z');
  for(let i=0;i<4;++i)heads.push(facePart(area,'circle',{r:3.9,class:'wakeHead','data-lane':i}));
  return {paint(_m,r){
    size.textContent=r.level+' × '+r.level+' Grid';
    const paths=Array.from({length:4},()=>[]);
    for(let i=0;i<cellPaths.length;++i){
      const color=(r.data[i]??0)-1;
      if(color>=0&&color<4)paths[color].push(cellPaths[i]);
    }
    for(let i=0;i<4;++i){
      const [x,y,score=0]=r.data.slice(cellPaths.length+i*3,cellPaths.length+i*3+3);
      trails[i].setAttribute('d',paths[i].join(' '));
      heads[i].setAttribute('visibility',x>=0?'visible':'hidden');
      heads[i].setAttribute('cx',side*(x??0));heads[i].setAttribute('cy',side*(y??0));
      scores[i].score.textContent=String(score);
      scores[i].button.setAttribute('aria-label','Turn Cycle '+(i+1)+' · Score '+score);
    }
  }};
}

function strataModuleView(scope,options,detail,id){
  const svg=moduleGraph(scope,'Wavetable position, waypoints, and waveform',181);
  const left=26,top=12,width=191,height=92,right=left+width,bottom=top+height,zAxis=248;
  facePart(svg,'rect',{x:left,y:top,width,height,class:'strataField'});
  const grid=facePart(svg,'g',{});
  faceLine(svg,zAxis,top,zAxis,bottom,'graphAxis');
  faceLine(svg,229,top,229,bottom,'graphDivider');
  graphText(svg,14,(top+bottom)/2+4,'Y','graphLabel','middle');
  graphText(svg,(left+right)/2,118,'X','graphLabel','middle');
  const zReadout=graphText(svg,zAxis,118,'Z','graphLabel','middle');
  const hover=facePart(svg,'g',{class:'strataPosition','aria-hidden':'true'});
  const crossX=faceLine(hover,left,top,left,bottom,'moduleGuide');
  const crossY=faceLine(hover,left,bottom,right,bottom,'moduleGuide');
  const waypoints=facePart(svg,'g',{});
  const dot=facePart(svg,'circle',{class:'strataHead',r:4.2}),depth=facePart(svg,'circle',{class:'strataHead',r:3.8,cx:zAxis});
  const label=graphText(svg,12,132,'','graphReading');
  const routeLabel=graphText(svg,268,132,'','graphReading','end');
  faceLine(svg,12,138,268,138,'graphDivider');
  faceLine(svg,12,159,268,159,'graphAxis');
  const wave=modulePath(svg,'moduleTrace');
  const picker=el('input');picker.type='file';picker.accept='.wav,audio/wav';picker.multiple=true;picker.hidden=true;
  const load=button('Load Wavetable','folder-open',()=>picker.click());
  const tableActions=el('div','','strataTableActions');
  const fileName=el('span','','moduleFile');
  options.append(fileName,tableActions,picker);
  const frameSize=selectField(detail,'WAV Frame Size');
  for(const [v,n] of [[0,'Auto'],...[64,128,256,512,1024,2048,4096,8192].map(n=>[n,String(n)])])frameSize.append(new Option(n,String(v)));
  const square=el('input');square.type='checkbox';
  const squareField=el('label','','gateSource');squareField.title='Square Grid for Plain WAV';
  square.setAttribute('aria-label',squareField.title);
  squareField.append(square,el('span','Square Grid'));detail.append(squareField);
  picker.onchange=act(async()=>{
    const files=[...picker.files].sort((a,b)=>a.name.localeCompare(b.name,undefined,{numeric:true}));picker.value='';
    if(!files.length)return;
    if(files.length>16||files.some(f=>!f.size)||files.reduce((sum,f)=>sum+f.size,0)>16*1024*1024)
      throw Error('Choose up to 16 WAV files totaling at most 16 MB.');
    const slices=[];
    for(const file of files){
      const data=new Uint8Array(await file.arrayBuffer()),chunks=[];
      for(let i=0;i<data.length;i+=49152)chunks.push(btoa(String.fromCharCode(...data.subarray(i,i+49152))));
      slices.push(await request('importStrataWave',{filename:file.name,frameSize:Number(frameSize.value),square:square.checked,data:chunks.join('')}));
    }
    const table=slices[0];
    if(slices.length>1){
      const layers=slices.reduce((sum,s)=>sum+s.layers,0);
      if(layers>16||layers*table.columns*table.rows>1024||slices.some(s=>s.columns!==table.columns||s.rows!==table.rows))
        throw Error('WAV slices must share the same grid size and fit within 16 layers and 1,024 frames.');
      table.names=slices.flatMap(s=>Array.from({length:s.layers},(_,i)=>s.names[i]??s.name));
      table.layers=layers;table.pcm=btoa(slices.map(s=>atob(s.pcm)).join(''));
    }
    return editInspector(p=>{const m=modById(id,p);if(!m)return false;m.strataWave=table;},{field:load});
  });
  const remove=button('Use Factory Table','refresh-cw',()=>editInspector(p=>{delete modById(id,p).strataWave;},{field:remove}));
  const clear=button('Clear Waypoints','trash-2',()=>editInspector(p=>{modById(id,p).strataPath=[];},{field:clear}));
  const add=button('Add Waypoint','plus',()=>editInspector(p=>{
    const m=modById(id,p),points=m.strataPath??=[];
    if(points.length>=16)return false;
    points.push({x:m.strataX,y:m.strataY,z:m.strataZ});
  },{field:add}));
  clear.type=add.type='button';tableActions.append(load,remove,clear,add);
  let dims=[0,0,0],route='';
  svg.classList.add('editableMonitor');
  function value({x,y}){
    return {x:bounded((x-left)/width,0,1),y:bounded(1-(y-top)/height,0,1)};
  }
  svg.onclick=act(e=>{
    if(e.detail!==1||e.target.closest('[data-waypoint]'))return;
    const pt=graphCoords(svg,e);
    if(pt.y>bottom+4)return;
    const coord=value(pt);
    return editInspector(p=>{
      const m=modById(id,p);if(!m)return false;
      if(pt.x>=229)m.strataZ=coord.y;
      else {m.strataX=coord.x;m.strataY=coord.y;}
    });
  });
  svg.ondblclick=act(e=>{
    e.preventDefault();e.stopPropagation();
    const point=e.target.closest('[data-waypoint]'),pt=graphCoords(svg,e);
    if(!point&&pt.y>bottom+4)return;
    const coord=value(pt);
    return editInspector(p=>{
      const m=modById(id,p),points=m.strataPath??=[];
      if(point)points.splice(Number(point.dataset.waypoint),1);
      else if(points.length<16)points.push({...coord,z:m.strataZ});
    });
  });
  return {update(m){
    const imported=m.strataWave;
    fileName.textContent=imported?.name??'';
    fileName.title=imported?imported.name+' · '+imported.columns+' × '+imported.rows+' × '+imported.layers:'';
    remove.hidden=!imported;clear.disabled=!m.strataPath?.length;add.disabled=(m.strataPath?.length??0)>=16;
  },paint(m,r){
    const [x,y,z,columns,rows,layers]=r.data;
    if(!columns||!rows||!layers)return;
    const coordinates=p=>[left+p.x*width,top+(1-p.y)*height];
    if(dims[0]!==columns||dims[1]!==rows||dims[2]!==layers){
      dims=[columns,rows,layers];grid.replaceChildren();
      for(let i=1;i<columns-1;i+=Math.ceil(columns/12)){
        const at=left+i*width/(columns-1);faceLine(grid,at,top,at,bottom,'graphGrid');
      }
      for(let i=1;i<rows-1;i+=Math.ceil(rows/8)){
        const at=top+i*height/(rows-1);faceLine(grid,left,at,right,at,'graphGrid');
      }
      for(let i=0;i<layers;++i){
        const at=top+(layers===1?height/2:i*height/(layers-1));
        faceLine(grid,zAxis-4,at,zAxis+4,at,'graphAxis');
      }
    }
    const key=JSON.stringify(m.strataPath??[]);
    if(key!==route){
      route=key;waypoints.replaceChildren();
      const points=(m.strataPath??[]).map(coordinates);
      modulePath(waypoints,'moduleGuide').setAttribute('d',pathPoints(points));
      points.forEach(([cx,cy],i)=>{
        const point=facePart(waypoints,'circle',{cx,cy,r:4.5,'data-waypoint':i,class:'strataWaypoint'});
        moduleKeys(point,()=>editInspector(p=>{
          const mod=modById(id,p),v=mod?.strataPath?.[i];if(!v)return false;
          Object.assign(mod,{strataX:v.x,strataY:v.y,strataZ:v.z});
        }),'Select Waypoint '+(i+1));
      });
    }
    for(const point of waypoints.querySelectorAll('[data-waypoint]'))point.classList.toggle('active',Number(point.dataset.waypoint)===r.mode);
    const [sx,sy]=coordinates({x,y});
    dot.setAttribute('cx',sx);dot.setAttribute('cy',sy);
    crossX.setAttribute('x1',sx);crossX.setAttribute('x2',sx);
    crossY.setAttribute('y1',sy);crossY.setAttribute('y2',sy);
    depth.setAttribute('cy',top+(1-z)*height);
    zReadout.textContent='Z '+roundTenth(100*z)+'%';
    const count=m.strataPath?.length??0;
    label.textContent=columns+' × '+rows+' × '+layers;
    routeLabel.textContent=r.mode>=0?'Waypoint '+(r.mode+1)+' / '+count:count?count+' Waypoint'+(count===1?'':'s'):'';
    wave.setAttribute('d',pathPoints(r.data.slice(6).map((v,i)=>[12+i*256/95,159-bounded(v,-1,1)*16])));
  }};
}

function moduleTime(ms){return ms>=1000?roundTenth(ms/1000)+' s':roundTenth(ms)+' ms';}
