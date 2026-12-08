'use strict';

// Numeric specifications use display units. scale converts the stored value to display units.
const modNumbers={
  imageRateX:{label:'X Rate',unit:'Hz',min:0,max:2000,initial:1,log:true},
  imageRateY:{label:'Y Rate',unit:'Hz',min:0,max:2000,initial:.2,log:true},
  imageColorMix:{label:'Color Mix',unit:'%',min:0,max:100,scale:100,initial:50,hint:'Color Mix. 0% Brightness, 100% Color.'},
  imageStartX:{label:'X Start',unit:'%',min:0,max:100,scale:100,initial:0},
  imageStartY:{label:'Y Start',unit:'%',min:0,max:100,scale:100,initial:0},
  imageHue:{label:'Hue Focus',unit:'°',min:0,max:360,initial:0},
  imageOutputDb:{label:'Output',unit:'dB',min:-60,max:0,initial:-12},
  satDrive:{key:'driveDb',label:'Drive',unit:'dB',min:0,max:24,initial:0},
  satFocus:{key:'focus',label:'Focus',unit:'%',min:-100,max:100,scale:100,initial:0,hint:'Low · Wide · High'},
  satMix:{key:'wetMix',label:'Mix',unit:'%',min:0,max:100,scale:100,initial:100},
  satOutput:{key:'outputDb',label:'Output',unit:'dB',min:-24,max:12,initial:0},
  warpAmount:{label:'Amount',unit:'%',min:0,max:100,scale:100,initial:50},
  windowMs:{label:'Window',unit:'ms',min:2,max:32,initial:10,log:true,hint:'Warp Window · Processing cycle for external audio'},
  eqFreq:{key:'freqHz',label:'Freq',unit:'Hz',min:20,max:20000,initial:1000,log:true},
  eqGain:{key:'gainDb',label:'Gain',unit:'dB',min:-18,max:18,initial:0},
  eqQ:{key:'q',label:'Q',min:.2,max:12,initial:1,log:true},
  eqBoost:{key:'boostDb',label:'Boost',unit:'dB',min:0,max:18,initial:0},
  eqAtten:{key:'attenDb',label:'Atten',unit:'dB',min:0,max:18,initial:0},
  preDelayMs:{label:'Pre-Delay',unit:'ms',min:0,max:250,initial:15},
  decaySec:{label:'Decay',unit:'ms',scale:1000,min:200,max:12000,initial:1800,log:true},
  bloom:{label:'Bloom',unit:'%',scale:100,min:0,max:100,initial:20,hint:'How quickly the late reverb builds'},
  roomSize:{label:'Size',unit:'%',scale:100,min:0,max:100,initial:50},
  damping:{label:'Damping',unit:'%',scale:100,min:0,max:100,initial:35},
  modDepth:{label:'Mod Depth',unit:'%',scale:100,min:0,max:100,initial:15},
  timeMs:{label:'Time',unit:'ms',min:1,max:3000,initial:250,log:true},
  feedback:{label:'Feedback',unit:'%',min:0,max:90,scale:100,initial:25},
  wetMix:{label:'Mix',unit:'%',min:0,max:100,scale:100,initial:20},
  age:{label:'Age',unit:'%',min:0,max:100,scale:100,initial:25},
  bandwidthHz:{label:'Bandwidth',unit:'Hz',min:1000,max:20000,initial:11000,log:true},
  cutoffHz:{label:'Cutoff',unit:'Hz',min:20,max:20000,initial:1000,log:true},
  dispersionHz:{label:'Frequency',unit:'Hz',min:20,max:20000,initial:3000,log:true},
  dispersionAmount:{label:'Amount',unit:'%',min:0,max:100,scale:100,initial:50,hint:'Increases the number of cascaded all-pass stages'},
  pinch:{label:'Pinch',unit:'%',min:0,max:100,scale:100,initial:5,hint:'Raises Q to concentrate group delay near Frequency'},
  resonance:{label:'Resonance',unit:'%',min:0,max:100,scale:100,initial:20},
  inputGainDb:{label:'Gain',unit:'dB',min:-24,max:24,initial:0,hint:'Input Gain · Drive the input harder for more saturation'},
  sampleGain:{key:'gainDb',label:'Gain',unit:'dB',min:-60,max:24,initial:0},
  tune:{label:'Tune',unit:'st',min:-48,max:48,initial:0},
  detune:{label:'Detune',unit:'ct',min:0,max:20,initial:4,hint:'Detunes the second oscillator relative to the main oscillator'},
  pulseWidth:{label:'Pulse Width',unit:'%',min:5,max:95,scale:100,initial:42,hint:'Sets the pulse duty cycle. Map an LFO to Pulse Width for PWM.'},
  sub:{label:'Sub',unit:'%',min:0,max:100,scale:100,initial:22,hint:'Level of the triangle sub-oscillator one octave down'},
  warmth:{label:'Warmth',unit:'%',min:0,max:100,scale:100,initial:65,hint:'Adds soft saturation and tames upper harmonics'},
  oscOutput:{key:'outputDb',label:'Output',unit:'dB',min:-60,max:0,initial:-6},
  brightness:{label:'Brightness',unit:'%',min:-100,max:100,scale:100,initial:0,hint:'Scales the output of the modulators'},
  feedbackOffset:{label:'Feedback',min:-7,max:7,initial:0,step:1,hint:'Offsets feedback in the selected voice'},
  triggerVelocity:{label:'Trigger Velocity',unit:'%',min:0,max:100,scale:100,initial:100},
  operatorOutput:{key:'outputDb',label:'Output',unit:'dB',min:-60,max:0,initial:0},
  macroRoot:{key:'rootNote',label:'Root',caption:'',min:0,max:120,initial:60,step:1},
  harmonics:{label:'Harmonics',unit:'%',min:0,max:100,scale:100,initial:50},
  timbre:{label:'Timbre',unit:'%',min:0,max:100,scale:100,initial:50},
  morph:{label:'Morph',unit:'%',min:0,max:100,scale:100,initial:50},
  macroLevel:{label:'Level',unit:'%',min:0,max:100,scale:100,initial:100},
  macroDecay:{label:'Decay',unit:'%',min:0,max:100,scale:100,initial:50},
  lpgColour:{label:'LPG Color',unit:'%',min:0,max:100,scale:100,initial:50,hint:'Blends from low-pass gating to VCA'},
  pitchEnvelope:{label:'Pitch Envelope',unit:'%',min:-100,max:100,scale:100,initial:0},
  timbreEnvelope:{label:'Timbre Envelope',unit:'%',min:-100,max:100,scale:100,initial:0},
  morphEnvelope:{label:'Morph Envelope',unit:'%',min:-100,max:100,scale:100,initial:0},
  rootNote:{label:'Root',min:0,max:127,initial:60,step:1},
  keyTrack:{label:'Key Track',unit:'%',min:0,max:100,scale:100,initial:100},
  velocityAmount:{label:'Velocity',unit:'%',min:0,max:100,scale:100,initial:100,hint:'Velocity to Gain'},
  loopCrossfade:{label:'Crossfade',unit:'%',min:0,max:50,scale:100,initial:0,hint:'Overlap at the loop seam, as a percentage of the Loop range'},
  start:{label:'Start',unit:'%',min:0,max:100,scale:100,initial:0},
  end:{label:'End',unit:'%',min:0,max:100,scale:100,initial:100},
  loopIn:{label:'Loop Start',unit:'%',min:0,max:100,scale:100,initial:0},
  loopOut:{label:'Loop End',unit:'%',min:0,max:100,scale:100,initial:100},
  sampleAttack:{key:'attack',label:'Attack',unit:'ms',min:0,max:60000,initial:0,log:true},
  sampleDecay:{key:'decay',label:'Decay',unit:'ms',min:0,max:60000,initial:0,log:true},
  sampleSustain:{key:'sustain',label:'Sustain',unit:'%',min:0,max:100,scale:100,initial:100},
  sampleRelease:{key:'release',label:'Release',unit:'ms',min:0,max:60000,initial:50,log:true},
  order:{label:'Order',min:1,max:32,initial:1},
  drive:{key:'driveDb',label:'Drive',unit:'dB',min:0,max:40,initial:0},
  transferDrive:{key:'driveDb',label:'Drive',unit:'dB',min:-24,max:24,initial:0},
  stepDb:{label:'Step',unit:'dB',min:-60,max:0,initial:-60},
  gainDb:{label:'Gain',unit:'dB',min:-60,max:24,initial:0,hint:'Input gain'},
  volumeDb:{label:'Volume',unit:'dB',min:-60,max:12,initial:0,hint:'Output level after stereo processing'},
  pan:{label:'Pan',unit:'%',min:-100,max:100,initial:0,hint:'Stereo balance from full left (−100%) to full right (+100%)'},
  stereoWidth:{label:'Width',unit:'%',min:0,max:200,initial:100,hint:'100% preserves the input width. Mono overrides this setting.'},
  bassHz:{label:'Crossover',unit:'Hz',min:20,max:500,initial:120,log:true,hint:'Bass Mono crossover frequency'},
  attack:{label:'Attack',unit:'ms',min:0,max:60000,initial:10,log:true},
  decay:{label:'Decay',unit:'ms',min:0,max:60000,initial:160,log:true},
  sustain:{label:'Sustain',unit:'%',min:0,max:100,initial:65,scale:100},
  lowHz:{label:'Low',unit:'Hz',min:20,max:20000,initial:45,log:true},
  highHz:{label:'High',unit:'Hz',min:20,max:20000,initial:120,log:true},
  floorDb:{label:'Floor',unit:'dBFS',min:-96,max:0,initial:-48},
  ceilingDb:{label:'Ceiling',unit:'dBFS',min:-96,max:0,initial:-12},
  spectrumRelease:{key:'release',label:'Release',unit:'ms',min:0,max:60000,initial:160,log:true},
  release:{label:'Release',unit:'ms',min:0,max:60000,initial:200,log:true},
  duration:{label:'Duration',unit:'ms',min:1,max:60000,initial:1000,log:true},
  followerSmooth:{key:'smooth',label:'Smoothing',unit:'ms',min:0,max:2000,initial:12,log:true},
  threshold:{label:'Threshold',unit:'dBFS',min:-96,max:0,initial:-24},
  hysteresis:{label:'Hysteresis',unit:'dB',min:.1,max:48,initial:6},
  hold:{label:'Hold',unit:'ms',min:0,max:2000,initial:35,log:true},
  rate:{label:'Rate',unit:'Hz',min:.01,max:50,initial:1,log:true},
  phase:{label:'Phase',unit:'°',min:0,max:360,initial:0,scale:360},
  index:{label:'Position',unit:'%',min:0,max:100,initial:0,scale:100},
  smooth:{label:'Smoothing',unit:'ms',min:0,max:2000,initial:0,log:true},
  chaos:{label:'Chaos',unit:'%',min:0,max:100,initial:0,scale:100,hint:'Increases amplitude variation each cycle. Above 50%, some characters vary again within a step.'},
  glide:{label:'Glide',unit:'%',min:0,max:100,initial:0,scale:100},
  randomSlew:{key:'slew',label:'Smoothing',unit:'%',min:0,max:100,initial:0,scale:100},
  randomRate:{key:'rate',label:'Rate',unit:'Hz',min:.02,max:50,initial:1,log:true},
  correlation:{label:'Correlation',unit:'%',min:-100,max:100,initial:0,scale:100,hint:'Feedback / Correlation: negative values favour opposite levels; +100% holds the last value.'},
  amount:{label:'Amount',unit:'%',min:0,max:100,initial:100,scale:100},
  seed:{label:'Seed',min:0,max:2147483647,initial:1,step:1},
  width:{label:'Gate Length',unit:'%',min:1,max:99,initial:50,scale:100}
};
// The native catalog owns durations, modifier availability and persistent ARP IDs.
function beatOptions(key){
  const grid=builtinControlCatalog.beatGrid,code=key==='arpRate'||key==='arpInterval'?key:'value';
  const bases=grid.filter(row=>!row.modifier);
  const lookup=value=>grid.find(row=>Math.abs(row[code]-value)<1e-7);
  const variant=(base,modifier)=>grid.find(row=>row.label===base?.label&&row.modifier===modifier);
  const baseOf=row=>variant(row,'');
  const describe=row=>row.label+(row.modifier?' '+row.modifier:'');
  return {bases,lookup,variant,baseOf,describe,code};
}
function syncModOptions(select,choices){
  const signature=JSON.stringify(choices);if(select.dataset.choices===signature)return;
  select.replaceChildren(...choices.map(([value,label])=>new Option(label,String(value))));
  select.dataset.choices=signature;
}
const textSeedHistoryLimit=64;
function textSeedStack(mod,key){
  if(!Array.isArray(mod[key]))return [];
  const seeds=mod[key].slice(-textSeedHistoryLimit).filter(seed=>
    Number.isInteger(seed) && seed>=0 && seed<=2147483647);
  // A typed or mapped Seed may already match the last auditioned value.
  while(seeds.length && seeds[seeds.length-1]===(mod.seed??1))seeds.pop();
  return seeds;
}
function pushCurrentTextSeed(mod,key){
  const seeds=textSeedStack(mod,key);
  seeds.push(mod.seed??1);
  mod[key]=seeds.slice(-textSeedHistoryLimit);
}
function createTextPanel(scope,options,save,current){
  const field=el('textarea');
  field.rows=2;field.placeholder='Enter text, numbers, or punctuation';field.spellcheck=false;field.dataset.param='text';
  field.setAttribute('aria-label','Modulation text');options.append(field);
  scope.title='Connect Trigger to Gate / Reset. Each character takes one step. Digits 0–9 set the intensity. Commas pause for one step, and periods and line breaks pause for two.';
  const strip=el('div','','textPlayback'),left=el('span'),mark=el('mark'),right=el('span');
  strip.append(left,mark,right);scope.append(strip);
  let text,glide,chaos,seed,cycleStart=0,score,cursor,index=-1,composing=false,pending=0,lastRender=-Infinity;
  function paint(next,amount,variation,nextSeed,start){
    if(text===next && glide===amount && chaos===variation && seed===nextSeed && cycleStart===start)return;
    if(text!==next)score=textScore(next);
    text=next;glide=amount;chaos=variation;seed=nextSeed;cycleStart=start;
    const svg=modTrace({kind:'textModulator',textValues:score.values,textRests:score.rests,glide,chaos,seed,textCycleStart:start});
    cursor=facePart(svg,'path',{class:'textCursor',visibility:'hidden'});
    scope.querySelector('svg')?.remove();scope.prepend(svg);
    strip.hidden=true;index=-1;
  }
  function update(m){
    if(!pending&&!composing && field.value!==m.text)field.value=m.text??'';
    if(!composing)paint(field.value,m.glide??0,m.chaos??0,m.seed??1,field.value===text && m.chaos?cycleStart:0);
  }
  async function submit(){
    if(composing)return;
    const next=field.value;
    paint(next,current()?.glide??0,current()?.chaos??0,current()?.seed??1,0);
    ++pending;
    try{await save('text',next,field);}
    finally{--pending;if(current())update(current());}
  }
  field.addEventListener('compositionstart',()=>{composing=true;});
  field.addEventListener('compositionend',act(async()=>{composing=false;await submit();}));
  field.oninput=act(e=>{if(!e.isComposing)return submit();});
  field.onkeydown=e=>e.stopPropagation();
  return {update,showActivity(m,reading,rendered,now){
    if(!cursor)return;
    if(rendered)lastRender=now;
    else if(now-lastRender<160)return;
    const visible=rendered && !pending && !m.bypass && reading.position>=0 && score.values.length>0;
    if(visible && chaos && reading.textCycleStart!==undefined)paint(text,glide,chaos,seed,reading.textCycleStart);
    cursor.setAttribute('visibility',visible?'visible':'hidden');
    strip.hidden=!visible;
    if(!visible)return;
    const x=2+102*reading.position;cursor.setAttribute('d','M'+x+' 1V31');
    const step=Math.min(score.glyphs.length-1,Math.floor(reading.position*score.glyphs.length+1e-9));
    if(index===step)return;
    index=step;
    left.textContent=score.glyphs.slice(Math.max(0,index-4),index).join('');
    mark.textContent=score.glyphs[index];
    right.textContent=score.glyphs.slice(index+1,index+5).join('');
  }};
}

function createMidiPanel(id,element){
  const rows=el('div','','midiOutputs'),controls=el('div','','midiAdd');
  element.replaceChildren(rows,controls);
  const number=inputField(controls,'CC','number',74);
  number.min=0;number.max=127;number.step=1;number.setAttribute('aria-label','CC Number');
  const add=action('Add CC',()=>{
    const cc=number.valueAsNumber;
    if(!Number.isInteger(cc)||cc<0||cc>127)throw Error('Enter a CC number from 0 to 127.');
    return commit(p=>{
      const m=modById(id,p);
      if(!m)return false;
      if(cc===1)throw Error('CC 1 is already available as Modwheel.');
      if(m.ccs.includes(cc))throw Error('CC '+cc+' already has an output.');
      m.ccs.push(cc);
    });
  });
  controls.append(add);
  function remove(cc,port){
    return commit(p=>{
      const m=modById(id,p);
      if(!m?.ccs.includes(cc))return false;
      m.ccs=m.ccs.filter(n=>n!==cc);
      if(p.modRoutes)p.modRoutes=p.modRoutes.filter(r=>r.from!==id||r.fromPort!==port);
      for(const w of p.panelWidgets??[])if(w.kind==='modulationScope'&&w.source===id&&w.sourcePort===port)
        setAudioSource(w,'source','');
    });
  }
  function row(label,signal,value){
    const line=el('div','','midiRow'),meter=el('span','','midiMeter'),output=el('output',value);
    line.dataset.signal=signal;
    output.setAttribute('aria-label',label);
    line.append(el('span',label),meter,output);rows.append(line);
    return {line,meter,output};
  }
  const bus=row('MIDI Out','midi','All channels'),gate=row('Gate','gate','Off');
  const outputs=new Map();
  let signature,lastMidi=-Infinity;
  function update(m){
    const next=JSON.stringify(m.ccs);
    if(signature===next)return;
    signature=next;
    rows.replaceChildren(bus.line,gate.line);outputs.clear();
    for(const [port,label] of midiValueOutputs(m)){
      const entry=row(label,'mod','0');outputs.set(port,entry);
      if(port===0)entry.output.textContent='None';
      if(port===2)entry.line.title='Modwheel · CC 1';
      if(port===3)entry.meter.classList.add('bipolar');
      if(port>=midiDefaults.length){
        const cc=port-midiDefaults.length;
        const trash=button('Remove '+label,'trash-2',()=>remove(cc,port));
        entry.line.firstChild.append(trash);
      }
    }
    const used=new Set([1,...m.ccs]);
    add.disabled=number.disabled=used.size===128;
    if(used.has(number.valueAsNumber)){
      const free=Array.from({length:128},(_,i)=>(i+2)%128).find(cc=>!used.has(cc));
      number.value=free??'';
    }
  }
  function showActivity(m,reading,rendered,now,ports){
    if(rendered&&ports?.midi)lastMidi=now;
    bus.meter.classList.toggle('lit',now-lastMidi<160);
    const high=!!reading.gate;
    gate.meter.classList.toggle('lit',high);
    gate.output.textContent=high?'On':'Off';
    for(const [port,{meter,output}] of outputs){
      const raw=reading.midiValues?.[port]?.value??0,bend=port===3;
      const value=bend?raw/(raw<0?8192:8191):raw/127;
      const center=bend?.5:0,width=Math.abs(value)*(bend?.5:1);
      meter.style.setProperty('--start',100*(value<0?center-width:center)+'%');
      meter.style.setProperty('--width',100*width+'%');
      let text=String(raw);
      if(port===0)text=reading.midiValues?.[1]?.value
        ?['C','C♯','D','D♯','E','F','F♯','G','G♯','A','A♯','B'][raw%12]+(Math.floor(raw/12)-1)+' · '+raw:'None';
      if(output.textContent!==text)output.textContent=text;
    }
  }
  return {update,showActivity};
}
function createModPanel(initial,port,mirrored=false){
  const {id,kind}=initial,spec=modKinds[kind],lfo=spec.group==='LFO',updates=[];
  const controlMeters=new Map(),faces=[],modulationHandles=[];
  function addModulationHandle(face,key,label,range){
    if(!mirrored)modulationHandles.push(modulationHandle(face,()=>key,label,range));
  }
  function refreshModulation(){
    if(!modulationHandles.length)return;
    const routes=modRoutesTo(id);
    for(const refresh of modulationHandles)refresh(routes);
  }
  const element=el('div','','modPanel'),scope=el('div','','modWave'),options=el('div','','modOptions');
  scope.classList.toggle('largeModScope',spec.sampler||['Envelopes','LFO','Shaper'].includes(spec.group)||
    ['trigger','invert','textModulator','osc'].includes(kind));
  const knobs=el('div','','modKnobs');
  element.dataset.kind=kind;element.append(scope,options,knobs);
  const current=()=>modById(id);
  let loadDroppedAsset;
  function showPolarityIcon(button,label,channel=''){
    button.replaceChildren(icon('polarity-invert'),channel);
    button.classList.add('polarityToggle');
    button.setAttribute('aria-label',label);
  }
  let selectedBand=initial.bands?.[0]?.id;
  const activeBand=m=>m?.bands?.find(b=>b.id===selectedBand)??m?.bands?.[0];
  const parameterModel=m=>kind==='eq'?activeBand(m):m;
  function save(key,value,field,numeric=false){
    const bandId=kind==='eq'?activeBand(current())?.id:null;
    return editInspector(p=>{
      const node=modById(id,p),m=kind==='eq'?node?.bands.find(b=>b.id===bandId):node;
      if(!m||m[key]===value)return false;
      if(kind==='textModulator' && key==='seed')delete m.seedForward;
      if(key==='mode'&&kind==='segments'&&value!=='once'){
        if(m.points.length<3)return false;
        m.loopEnd=bounded(m.loopEnd,1,m.points.length-2);
        m.loopStart=bounded(m.loopStart,0,m.loopEnd-1);
      }
      if(kind==='spectrumFollower'){
        if(key==='lowHz')value=Math.min(value,(m.highHz??120)-.1);
        if(key==='highHz')value=Math.max(value,(m.lowHz??45)+.1);
        if(key==='floorDb')value=Math.min(value,(m.ceilingDb??-12)-.1);
        if(key==='ceilingDb')value=Math.max(value,(m.floorDb??-48)+.1);
      }
      if(kind==='sampler'&&['start','end','loopIn','loopOut'].includes(key)){
        setSampleMarker(m,key,value);return;
      }
      if(kind==='operatorFm' && key==='operatorBank')m.operatorVoice=0;
      if(kind==='crystal' && key==='crystalRepeatPitch' && value===8)
        m.crystalRepeatSeed=newCrystalRepeatSeed(m.crystalRepeatSeed);
      m[key]=value;
    },{field,parameterNode:numeric?id:undefined});
  }
  function choice(parent,key,label,choices,initialValue,convert=v=>v,visible=()=>true,division=null){
    const select=selectField(parent,label);select.dataset.param=key;
    const parameter=builtinControlCatalog[kind]?.find(parameter=>parameter.key===key),scale=parameter?.scale;
    if(scale==='toggle'||scale==='choice'||parameter?.names||key==='operatorBank'||key==='operatorVoice'){
      const field=select.parentElement;
      field.classList.add('modChoiceField');
      const track=facePart(field,'svg',{class:'modChoiceMeter',viewBox:'0 0 5 26','aria-hidden':'true',hidden:''});
      facePart(track,'line',{x1:2.5,y1:3,x2:2.5,y2:23,stroke:'var(--modRange)','stroke-width':1,'stroke-linecap':'round'});
      const dot=facePart(track,'circle',{class:'modDot',cx:2.5,r:2,'stroke-width':.8});
      controlMeters.set(key,reading=>{
        const position=reading?.value,active=Number.isFinite(position);
        track.toggleAttribute('hidden',!active);
        if(active)dot.setAttribute('cy',23-20*bounded(position,0,1));
        const value=reading?.effectiveChoice;
        let text='';
        if(Number.isFinite(value)){
          const option=[...select.options].find(item=>scale==='toggle'?item.value===String(value!==0):Math.abs(Number(item.value)-value)<1e-6);
          const row=division?.lookup(value);
          const name=row?division.describe(row):option?.text??(key==='beats'?roundTenth(value)+' beats':'');
          if(name)text='Live: '+name;
        }
        if(text)select.setAttribute('aria-description',text);
        else select.removeAttribute('aria-description');
      });
    }
    let pending=0;
    function refresh(m){
      select.parentElement.hidden=!visible(m);
      let items=typeof choices==='function'?choices(m):choices;
      let value=parameterModel(m)?.[key]??initialValue;
      if(kind==='operatorFm' && (key==='operatorBank'||key==='operatorVoice'))
        value=bounded(value,0,items.length-1);
      if(division)value=division.baseOf(division.lookup(value))?.[division.code]??'';
      syncModOptions(select,items);
      if(!pending){
        const match=items.find(([n])=>typeof n==='number'&&Math.abs(n-value)<1e-6);
        select.value=String(match?match[0]:value);
      }
    }
    updates.push(refresh);
    select.onchange=act(async()=>{
      ++pending;try{await save(key,convert(select.value),select);}
      finally{--pending;if(current())refresh(current());}
    });
    bindOptionReset(select,modDefaults(kind)[key]??initialValue);
    return select;
  }
  function beatField(parent,key,label,initialValue,visible=()=>true){
    const grid=beatOptions(key),{bases,lookup,variant,baseOf,code}=grid;
    const wrap=el('div','','beatField');parent.append(wrap);
    const value=m=>m?.[key]??initialValue;
    const resolve=base=>variant(base,lookup(value(current()))?.modifier)??base;
    const select=choice(wrap,key,label,bases.map(row=>[row[code],row.label]),initialValue,
      raw=>resolve(lookup(Number(raw)))[code],visible,grid);
    const switches=el('div','','beatModifiers');wrap.append(switches);
    const buttons=['T','D'].map((modifier,i)=>{
      const title=i?'Dotted':'Triplet';
      const b=action(modifier,()=>{
        const row=lookup(value(current()));
        if(row)return save(key,(row.modifier===modifier?baseOf(row):variant(row,modifier))[code],b);
      });
      b.title=title;b.setAttribute('aria-label',label+' · '+title);switches.append(b);
      bindParameterReset(b,()=>{if(b.getAttribute('aria-pressed')==='true')return b.onclick();});
      return b;
    });
    const index=m=>bases.indexOf(baseOf(lookup(value(m))));
    const text=m=>{
      const row=lookup(value(m));
      if(row)return grid.describe(row);
      if(key==='arpInterval')return [6,8,16][value(m)-10]+' Bars';
      return currentText(key==='arpRate'?8:value(m))+' beats';
    };
    updates.push(m=>{
      wrap.hidden=!visible(m);
      const row=lookup(value(m)),locked=key==='arpInterval'&&m.arpRetrigger!==2&&element.contains(wrap);
      select.disabled=locked;
      // Preserve off-grid legacy timings until the user explicitly selects a new base.
      const legacy=select.querySelector('option[hidden]');
      if(row)legacy?.remove();
      else{
        const option=legacy??new Option('','');option.hidden=true;option.text=text(m);
        if(!legacy)select.add(option);select.value='';
      }
      select.title=text(m);
      for(const b of buttons){
        b.setAttribute('aria-pressed',String(row?.modifier===b.textContent));
        b.disabled=locked||!variant(row,b.textContent);
      }
    });
    bindParameterReset(select,()=>save(key,initialValue,select));
    return {wrap,select,index,text,count:bases.length,step:(i,field)=>save(key,resolve(bases[i])[code],field)};
  }
  function numeric(parent,name,dial,visible=()=>true){
    const number=typeof name==='string'?modNumbers[name]:name;
    const {key=name,label,caption=label,unit='',min,max,initial,scale=1,log,step='any',hint}=number;
    const peakFader=dial==='peakFader',vertical=peakFader||dial==='verticalFader',fader=vertical||dial==='fader';
    const wrap=el('div','',vertical?'nodeFader verticalFader':fader?'nodeFader':dial?'modDial':'modNumber');
    const entry=el('label','','modValue'),input=el('input');input.type='number';input.step=step;input.min=min;input.max=max;input.dataset.param=key;
    wrap.mappingKey=()=>kind==='eq'?eqParameterKey(activeBand(current())?.id,key):key;
    const accessible=label+(unit?' ('+unit+')':'');input.setAttribute('aria-label',accessible);wrap.title=hint??accessible;
    const suffix=unit?el('span',unit):null;
    entry.append(input);if(suffix)entry.append(suffix);
    if(!peakFader&&caption)wrap.append(el('span',caption,'modCaption'));
    parent.append(wrap);
    const noteName=['rootNote','stringRoot','wakeRoot','strataRoot'].includes(key)?el('span','','sampleNoteName'):null;
    if(noteName){
      noteName.setAttribute('aria-hidden','true');
      entry.append(noteName);
      entry.classList.add('noteValue');
    }
    const pan=name==='pan';
    const panReadout=pan?el('span','','panReadout'):null;
    if(panReadout){
      entry.classList.add('panValue');panReadout.setAttribute('aria-hidden','true');entry.append(panReadout);
    }
    const start=log?Math.log(min||1):min,end=log?Math.log(max+(min===0?1:0)):max;
    const signed=fader||pan||['correlation','satFocus','brightness','feedbackOffset'].includes(name)
      || typeof name==='object'&&min===-max;
    const position=v=>signed?v:log?(Math.log(v+(min===0?1:0))-start)/(end-start):(v-min)/(max-min);
    const physical=t=>log?Math.exp(start+t*(end-start))-(min===0?1:0):min+t*(max-min);
    const model={type:fader?'slider':'knob',orientation:vertical?'vertical':fader?'horizontal':undefined,
      audioMeter:peakFader,name:accessible,min:signed?min:0,max:signed?max:1,value:position(initial)};
    if(number.knobStep!==undefined){model.step=number.knobStep;model.fineStep=number.fineStep;model.continuousDrag=step===1;}
    if(name==='feedbackOffset'){model.step=1;model.fineStep=1;}
    let face,slider,pending=0,lastShown,lastUnit;
    const read=m=>(parameterModel(m)?.[key]??initial/scale)*scale;
    const envelopeTime=(spec.group==='Envelopes'||spec.sampler||kind==='delay'||kind==='reverb'||patchModuleSpec(kind))&&unit==='ms';
    const seconds=v=>envelopeTime&&v>=1000;
    const randomRate=name==='randomRate';
    const frequency=unit==='Hz';
    const shownUnit=v=>randomRate&&current()?.unit==='bar'?(v<.1?'% bar':'bar'):
      frequency?((key==='rate'||kind==='imageScanner'&&v>0)&&v<.1?'mHz':frequencyReading(v).unit):seconds(v)?'s':unit;
    const divisor=u=>(u==='s'&&envelopeTime)||u==='kHz'?1000:u==='mHz'?.001:u==='% bar'?.01:1;
    const format=v=>{
      const u=shownUnit(v);
      if(u==='Hz'||u==='kHz')return frequencyReading(v).text;
      return step===1?String(Math.trunc(v)):currentText(v/divisor(u));
    };
    function fieldText(v){
      if(envelopeTime||frequency){
        const u=shownUnit(v);
        if(suffix.textContent!==u){
          suffix.textContent=u;input.min=min/divisor(u);input.max=max/divisor(u);
          wrap.title=label+' ('+u+')';input.setAttribute('aria-label',wrap.title);
        }
      }
      const text=format(v);
      if(frequency){
        wrap.title=label+' · '+text+' '+shownUnit(v)+(hint?' · '+hint:'');
        if(slider)slider.setAttribute('aria-label',label);
      }
      return text;
    }
    function readField(){
      if(typeof name==='object'){
        const value=validNumber(input);
        return value===null?null:value*divisor(shownUnit(read(current()??initial)));
      }
      if(spec.sampler || (kind==='delay'||kind==='reverb')&&!frequency){
        const value=validNumber(input);
        return value===null?null:value*(envelopeTime&&suffix.textContent==='s'?1000:1);
      }
      if(frequency){
        const value=validNumber(input);return value===null?null:value*divisor(suffix.textContent);
      }
      if(!envelopeTime)return step===1||['osc','macroOscillator','operatorFm','imageScanner','filter','eq','saturator','altWarper','phaseDispersion'].includes(kind)?validNumber(input):decimalValue(input);
      const value=validNumber(input);
      return value===null?null:roundTenth(value*(suffix.textContent==='s'?1000:1));
    }
    function display(v){
      if(noteName){
        noteName.textContent=['C','C♯','D','D♯','E','F','F♯','G','G♯','A','A♯','B'][v%12]+(Math.floor(v/12)-1);
        input.setAttribute('aria-valuetext',noteName.textContent+' · MIDI '+v);
      }
      if(face&&(v!==lastShown||shownUnit(v)!==lastUnit)){
        model.value=position(v);face.display(model.value);
        lastUnit=shownUnit(v);
        let valueText=format(v)+' '+lastUnit;
        if(panReadout){
          const balance=roundTenth(v);
          valueText=balance===0?'Center':Math.abs(balance)+' % '+(balance<0?'L':'R');
          panReadout.textContent=valueText;
        }
        slider.setAttribute('aria-valuenow',typeof name==='object'?format(v):peakFader||['osc','macroOscillator','operatorFm','imageScanner','delay','reverb','eq','saturator','altWarper','phaseDispersion'].includes(kind)?roundTenth(v):v);slider.setAttribute('aria-valuetext',valueText);lastShown=v;
      }
      if(document.activeElement!==input)input.value=fieldText(v);
    }
    function refresh(m){wrap.hidden=!visible(m);if(!pending)display(read(m));}
    const write=async v=>{
      display(v);++pending;
      try{await save(key,v/scale,input,true);}
      finally{--pending;if(current())refresh(current());}
    };
    const fromDial=t=>{
      const value=signed?t:physical(bounded(t,0,1));
      return bounded(step===1?Math.round(value):value,min,max);
    };
    if(dial){
      face=makeSurfaceFace(model,t=>act(()=>write(fromDial(t)))(),'map');
      controlMeters.set(key,face.meter);
      if(!mirrored)modulationHandles.push(modulationHandle(face.element,wrap.mappingKey,label,(route,depth,polarity)=>{
        const parameter=builtinControlCatalog[kind]?.find(p=>p.key===key);
        if(!parameter||!['linear','log','integer'].includes(parameter.scale))return '';
        const lo=parameter.min*scale,hi=parameter.max*scale,v=read(current());
        const offset=lo===0?1:0,logarithmic=parameter.scale==='log';
        const ratio=logarithmic?(hi+offset)/(lo+offset):1;
        const base=logarithmic?Math.log((v+offset)/(lo+offset))/Math.log(ratio):(v-lo)/(hi-lo);
        return lfoMappingRange(route,depth,polarity,base,t=>{
          const value=logarithmic?(lo+offset)*Math.pow(ratio,t)-offset:lo+t*(hi-lo);
          const parsed=step===1?Math.round(value):value;
          return [format(parsed),shownUnit(parsed)].filter(Boolean).join(' ');
        });
      }));
      slider=face.element.querySelector('.faceInput');slider.setAttribute('aria-valuemin',min);slider.setAttribute('aria-valuemax',max);
      if(envelopeTime)slider.setAttribute('aria-label',label);
      if(peakFader){
        slider.setAttribute('aria-description','The slot shows the output peak.');
        let lastAudio=-Infinity;
        bandView={showActivity(_mod,_reading,rendered,now,ports){
          if(rendered)lastAudio=now;
          else if(now-lastAudio<120)return;
          face.peak(rendered?(ports?.peak??0):0);
        }};
      }
      if(fader)faces.push(face);else face.element.querySelector('svg').setAttribute('viewBox','22 8 68 64');
      wrap.append(face.element);
    }
    wrap.append(entry);updates.push(refresh);
    const limits=frequency?(min<.1?roundTenth(min*1000)+' mHz':frequencyText(min))+' and '+frequencyText(max):min+' and '+max;
    liveField(input,readField,write,()=>fieldText(current()?read(current()):initial),randomRate?'Rate is outside the selected time base range.':accessible+' must be between '+limits+'.',
      {defaultValue:initial,face:slider,format:fieldText,...(dial?{range:()=>model,convert:fromDial}:
        frequency?{range:()=>({min,max,value:read(current()),step:model.step,fineStep:model.fineStep})}:{value:()=>read(current())})});
    // Keep the unit stable while typing. Enter or blur commits the completed number.
    if(envelopeTime||frequency)input.addEventListener('change',()=>{
      const value=readField();if(value!==null)input.value=fieldText(value);
    });
    return display;
  }
  let bandView,triggerSettings;
  function controls(style='nodeDials'){
    const group=el('div','','nodeControls '+style);
    element.append(group);return group;
  }
  const clocked=m=>kind==='random'?!!m.gates?.length:!!triggerSource(m);
  if(kind==='trigger'){
    function switches(parent,key,label,items){
      const group=el('div','','triggerSwitches');group.setAttribute('role','group');group.setAttribute('aria-label',label);
      for(const [value,text,hint] of items){
        const b=action(text,()=>save(key,value,b));b.title=hint;
        bindParameterReset(b,()=>save(key,items[0][0],b));
        updates.push(m=>b.setAttribute('aria-pressed',String((m[key]??items[0][0])===value)));group.append(b);
      }
      parent.append(group);
    }
    const output=action('',()=>editInspector(p=>{
      const m=modById(id,p);if(!m)return false;
      m.outputMode=m.outputMode==='trigger'?'gate':'trigger';
    },{field:output}));
    output.type='button';output.className='triggerOutput';output.dataset.param='outputMode';
    const outputLabel=el('span');output.append(outputLabel,icon('repeat-2'));
    bindParameterReset(output,()=>save('outputMode','gate',output));
    updates.push(m=>{
      const pulse=m.outputMode==='trigger',label=pulse?'Trigger':'Gate';
      outputLabel.textContent=label;
      output.setAttribute('aria-label',label+' output');
      output.title=pulse?'Switch to Gate (held high)':'Switch to Trigger (single-sample pulse)';
    });
    options.append(el('span','Mode','triggerCaption'),output);
    switches(options,'mode','Mode',[['free','Free','Follow the host timeline.'],
      ['retrig','Retrig','Restart when DAW playback starts, then repeat.'],
      ['envelope','Envelope','Run one cycle when DAW playback starts and hold the endpoint.']]);
    knobs.append(el('span','Rate','triggerCaption'));
    switches(knobs,'unit','Time Base',[['beat','BPM','Sync to the host tempo.'],['hz','Hz','Cycles per second.']]);
    beatField(knobs,'beats','Beat Division',1,m=>m.unit!=='hz');
    numeric(knobs,'rate',true,m=>m.unit==='hz');
  }
  if(spec.group==='Shaper' && kind!=='curve'){
    const dc=kind==='chebyshev',key=dc?'dcBlock':'aa',initial=!dc;
    const toggle=el('button',dc?'−DC':'AA','shaperToggle');toggle.type='button';
    toggle.title=dc?'DC Block (2 Hz)':'Anti-aliasing';toggle.setAttribute('aria-label',toggle.title);
    toggle.onclick=act(()=>save(key,!(current()[key]??initial),toggle));
    bindParameterReset(toggle,()=>save(key,initial,toggle));
    knobs.append(toggle);updates.push(m=>toggle.setAttribute('aria-pressed',String(m[key]??initial)));
  }
  if(kind==='lfo')choice(options,'wave','Waveform',[['sine','Sine'],['triangle','Triangle'],['saw','Sawtooth'],['square','Square']],'sine');
  if(spec.audioTap)updates.push(audioSourceField(options,'Audio Source','listen',p=>modById(id,p),'IN'));
  if(kind==='segments')choice(options,'mode','Mode',m=>m.points.length<3?[['once','One-Shot']]:
    [['once','One-Shot'],['hold','Hold'],['loop','Loop'],['pingpong','Ping-Pong']],'once');
  if(lfo){
    const bases=[['hz','Hz'],['beat','Beats']];
    const timeBases=m=>kind==='random'&&m.unit==='bar'?[...bases,['bar','Bars']]:bases;
    choice(options,'unit','Time Base',timeBases,'hz',v=>v,m=>!clocked(m));
    choice(options,'bipolar','Polarity',[[true,'Bipolar'],[false,'Unipolar']],kind!=='random',v=>v==='true');
    beatField(options,'beats','Beat Division',1,m=>!clocked(m)&&m.unit==='beat');
  }
  if(kind==='random')numeric(knobs,'randomRate',true,m=>!clocked(m)&&m.unit!=='beat');
  const knobVisible=(name,m)=>{
    if(kind==='delay'){
      if(name==='timeMs')return m.timeBase==='free';
      if(name==='age')return m.mode==='tape';
      if(name==='bandwidthHz')return m.mode==='digital';
    }
    return name!=='rate'||(!clocked(m)&&m.unit!=='beat');
  };
  for(const {key,name,unit,min,max,initial} of builtinControlCatalog[kind]??[]){
    if(key==='pitchOctave'||key==='pitchCents'){
      const octave=key==='pitchOctave';
      numeric(knobs,{key,label:name,unit,min,max,initial,step:octave?1:'any',knobStep:1,fineStep:octave?1:.1,
        hint:octave?'Transposes the oscillator in octave steps.':'Adjusts pitch in cents. Hold Shift for 0.1 ct steps.'},true);
    }
  }
  for(const name of spec.knobs)numeric(knobs,name,kind==='gain'?'peakFader':true,m=>knobVisible(name,m));
  if(kind==='transfer')choice(knobs,'inputRange','Range',[['bipolar','Bipolar'],['clip','Unipolar Clip'],['reflect','Unipolar Reflect']],'bipolar');
  if(kind==='sh')numeric(knobs,'seed',false);
  if(kind==='invert'){
    scope.title='Invert modulation polarity';options.remove();knobs.remove();
  }
  if(kind==='midi'){
    bandView=createMidiPanel(id,element);updates.push(bandView.update);
  }else if(patchModuleSpec(kind)){
    bandView=createPatchModulePanel({initial,element,scope,options,knobs,save,current,choice,beatField,numeric,mirrored,
      addRateModulation:(face,key)=>{controlMeters.set(key,face.meter);addModulationHandle(face.element,key,'Rate');},
      refreshParameters:()=>{const m=current();if(m)for(const update of updates)update(m);}});
    updates.push(bandView.update);
  }else if(spec.sampler){
    function toggle(parent,key,label,hint){
      const b=action(label,()=>save(key,!current()?.[key],b));b.title=hint;b.dataset.param=key;
      bindParameterReset(b,()=>save(key,false,b));parent.append(b);
      updates.push(m=>b.setAttribute('aria-pressed',String(!!m[key])));return b;
    }
    async function loadSample(source){
      if(load.disabled)return;
      const session=state;
      load.disabled=true;
      try{
        const sample=source?await request('importDroppedSample',{filename:source.name},[source]):await request('chooseSample');
        if(sample&&state===session&&current())await save('sample',sample,source?undefined:load);
      }finally{load.disabled=false;}
    }
    const load=button('Load Sample','folder-open',()=>loadSample());
    loadDroppedAsset=source=>{
      if(!/\.(wav|aiff?|flac|ogg)$/i.test(source.name))throw Error('Drop a WAV, AIFF, FLAC or Ogg audio file.');
      return loadSample(source);
    };
    const trial=el('button');trial.type='button';trial.append(icon('play'));
    trial.title='Audition';trial.setAttribute('aria-label','Audition');
    bindTrigger(trial,{min:0,max:1},v=>request('modGate',{id,high:!!v}).catch(ex=>notice(ex.message,true)));
    const stop=button('Stop','square',()=>request('stopSample',{id}));
    const filename=el('span','','sampleFilename'),format=el('small','','sampleFormat');
    const info=el('span','','sampleFileInfo'),bar=el('div','','sampleFileBar');
    const transport=el('div','','sampleTransport');transport.append(trial,stop);
    info.append(filename,format);load.append(info);load.classList.add('sampleFile');
    bar.append(load,transport);scope.before(bar);
    updates.push(m=>{
      const s=m.sample;
      filename.textContent=s?.name??'Load Sample';load.title=s?'Replace Sample · '+s.name:'Load Sample';
      format.textContent=s?.rate?[s.channels===1?'Mono':'Stereo',frequencyText(s.rate),sampleTimeText(s.frames/s.rate)].join(' · '):'';
      format.hidden=!format.textContent;
      trial.disabled=stop.disabled=!m.sample||m.bypass;
    });
    bandView=createSampleWave(scope,kind==='sampler',save);
    updates.push(bandView.update);
    if(kind==='sampler'){
      const playback=el('div','','sampleModes');playback.setAttribute('role','group');playback.setAttribute('aria-label','Playback');options.append(playback);
      for(const [value,label] of [['gate','Gate'],['once','One-Shot'],['loop','Loop']]){
        const b=action(label,()=>save('playback',value,b));b.dataset.mode=value;playback.append(b);
        bindParameterReset(b,()=>save('playback','gate',b));
        updates.push(m=>b.setAttribute('aria-pressed',String((m.playback??'gate')===value)));
      }
      toggle(options,'reverse','Reverse','Reverse playback');
      const snap=toggle(options,'snapZero','','Snap edited markers to the nearest left-channel zero crossing');
      snap.append(icon('magnet'));snap.setAttribute('aria-label','Snap to Zero');
      const loop=m=>m.playback==='loop';
      const crossfade=m=>loop(m)&&m.loopStyle!=='pingpong';
      numeric(knobs,'loopCrossfade',true,crossfade);
      const bounds=controls('sampleFields sampleBounds');
      numeric(bounds,'start',false);numeric(bounds,'end',false);
      numeric(bounds,'rootNote',false);numeric(bounds,'keyTrack',true);
      const loopRow=controls('sampleFields sampleLoopOptions');
      numeric(loopRow,'loopIn',false);numeric(loopRow,'loopOut',false);
      choice(loopRow,'loopStyle','Direction',[['wrap','Wrap'],['pingpong','Ping-Pong']],'wrap')
        .setAttribute('aria-label','Loop Direction');
      const seam=el('span'),duration=el('div','','sampleSeam');
      duration.append(el('span','Fade Time'),seam);loopRow.append(duration);
      updates.push(m=>{
        loopRow.hidden=!loop(m);
        const s=m.sample;
        duration.hidden=!s?.rate||!crossfade(m);
        if(duration.hidden)return;
        const range=sampleRange(m);
        const frames=Math.round(range.loopOut*s.frames)-Math.round(range.loopIn*s.frames);
        seam.textContent=sampleTimeText(frames>1?frames*(m.loopCrossfade??0)/s.rate:0);
      });
      const envelope=controls('sampleEnvelope');
      for(const name of ['sampleAttack','sampleDecay','sampleSustain','sampleRelease'])
        numeric(envelope,name,true,m=>name!=='sampleRelease'||m.playback!=='once');
    }else{
      options.remove();
      const invert=toggle(knobs,'invertPolarity','','Invert polarity on both channels');
      showPolarityIcon(invert,'Invert Polarity');
    }
  }else if(kind==='eq'){
    const selectBand=slot=>{
      selectedBand=slot;
      const m=current();if(m)for(const refresh of updates)refresh(m);
      refreshModulation();
    };
    const select=selectField(options,'Band');
    select.setAttribute('aria-label','Band');select.onchange=()=>selectBand(Number(select.value));
    const hasBand=m=>!!activeBand(m);
    choice(options,'type','Type',eqTypes,'bell',String,hasBand);
    choice(options,'slope','Slope',[[12,'12 dB/oct'],[24,'24 dB/oct']],12,Number,m=>eqParameterVisible(activeBand(m),'slope'));
    bandView=createEQPlot(scope,current,activeBand,selectBand,(change,after,field)=>editInspector(p=>change(modById(id,p)),{field,applied:after}));
    for(const name of ['eqFreq','eqGain','eqQ','eqBoost','eqAtten']){
      const visible=m=>eqParameterVisible(activeBand(m),modNumbers[name].key);
      numeric(knobs,name,true,visible);
    }
    let lastBand;
    updates.push(m=>{
      const band=activeBand(m);
      if(band?.id!==lastBand){
        lastBand=band?.id;
        for(const meter of controlMeters.values())meter(null);
      }
      syncModOptions(select,m.bands.map(b=>[b.id,'Band '+b.id]));select.disabled=!band;
      if(band)select.value=String(band.id);
      bandView.update(m);
    });
  }else if(kind==='reverb'||kind==='saturator'){
    options.remove();bandView=kind==='saturator'?createSaturatorPlot(scope):createReverbPlot(scope);
    if(kind==='reverb'){
      const extra=controls();
      for(const name of ['roomSize','damping','modDepth'])numeric(extra,name,true);
      choice(controls('nodeFields'),'mixCurve','Mix Curve',[['linear','Linear'],['equalPower','Equal Power']],'linear');
    }
  }else if(kind==='delay'){
    choice(options,'mode','Mode',[['clean','Clean'],['digital','Digital'],['tape','Tape']],'clean');
    choice(options,'timeBase','Time Base',[['sync','Sync'],['free','Free']],'sync');
    beatField(options,'division','Beat Division',.5,m=>m.timeBase!=='free');
    choice(options,'bits','Resolution',[[8,'8 bit'],[12,'12 bit'],[16,'16 bit']],12,Number,m=>m.mode==='digital');
    options.after(scope);scope.classList.add('delayHeads');
    scope.setAttribute('role','group');scope.setAttribute('aria-label','Delay taps');
    const heads=[0,1,2].map(i=>{
      const bit=1<<i,b=action('',()=>editInspector(p=>{
        const m=modById(id,p);if(!m||m.mode!=='tape')return false;
        const mask=(m.heads??1)^bit;if(!mask)return false;m.heads=mask;
      },{field:b}));
      b.dataset.head=String(i+1);
      const svg=document.createElementNS(svgNS,'svg');
      faceAttrs(svg,{viewBox:'0 0 80 20',preserveAspectRatio:'none','aria-hidden':'true'});
      facePart(svg,'path',{d:'M0 17H80',class:'delayAxis'});facePart(svg,'path',{d:'M40 17V3',class:'delayTap'});
      const label=el('span');b.append(svg,label);scope.append(b);return {b,label};
    });
    function displayHeads(m,ms){
      const tape=m.mode==='tape',mask=tape?(m.heads??1):1;
      heads.forEach(({b,label},i)=>{
        b.hidden=!tape&&i>0;b.disabled=!tape;
        const active=!!(mask&(1<<i)),time=sampleTimeText(ms*(i+1)/1000);
        const text=(tape?'H'+(i+1)+' · ':'')+time;
        if(label.textContent!==text)label.textContent=text;
        const title=(tape?'Head '+(i+1):'Tap')+' · '+time;
        b.title=title;b.setAttribute('aria-label',title);b.setAttribute('aria-pressed',String(active));
      });
    }
    updates.push(m=>displayHeads(m,m.timeBase==='free'?(m.timeMs??250):60000*(m.division<0?-4*m.division:m.division??.5)/(state.patch.bpm??120)));
    bandView={showActivity(m,reading){if(m&&reading.delayMs>0)displayHeads(m,reading.delayMs);}};
    choice(options,'mixCurve','Mix Curve',[['linear','Linear'],['equalPower','Equal Power']],'linear');
  }else if(kind==='phaseDispersion'){
    options.remove();
    const plot=createPhaseDispersionPlot(scope,current,(hz,field)=>save('dispersionHz',hz,field));
    numeric(plot.controls,'dispersionHz',false);
    updates.push(plot.update);
    bandView={disconnect:plot.disconnect,showActivity(m,reading,rendered){
      const base=reading.phaseDispersionBase;
      if(m&&reading.phaseDispersionPlot&&base?.[0]===m.dispersionHz&&base[1]===m.dispersionAmount&&base[2]===m.pinch)
        plot.draw(m,reading.phaseDispersionPlot,rendered&&!!reading.parameterMeters?.dispersionHz);
    }};
  }else if(kind==='filter'){
    choice(options,'style','Style',[['ladder','Ladder'],['ms20','MS-20'],['ripples','Ripples']],'ladder');
    choice(options,'slope','Slope',[[12,'12 dB/oct'],[24,'24 dB/oct']],24,Number);
    const modes=el('div','','filterModes');modes.setAttribute('role','group');modes.setAttribute('aria-label','Mode');options.append(modes);
    for(const [mode,label] of [['lp','LP · Low-pass'],['bp','BP · Band-pass'],['hp','HP · High-pass'],
      ['ap','AP · All-pass'],['notch','Notch · Band-stop']]){
      const b=button(label,'filter-'+mode,()=>save('mode',mode,b));b.dataset.mode=mode;b.dataset.param='mode';
      bindParameterReset(b,()=>save('mode','lp',b));modes.append(b);
      updates.push(m=>b.setAttribute('aria-pressed',String((m.mode??'lp')===mode)));
    }
    options.after(scope);
    const plot=createFilterPlot(scope,current,(hz,res)=>editInspector(p=>{
      const m=modById(id,p);if(!m || (m.cutoffHz===hz && m.resonance===res))return false;
      m.cutoffHz=hz;m.resonance=res;
    },{field:scope}));
    const output=el('div','','filterOutput'),meter=el('span','','spectrumMeter'),fill=el('i');
    meter.setAttribute('aria-hidden','true');meter.append(fill);output.append(el('span','Out'),meter);element.append(output);
    bandView={showActivity(m,reading,rendered){
      if(m && reading.filterPlot)plot(m,reading.filterPlot);
      const peak=rendered?Math.max(0,reading.value||0):0;
      fill.style.transform='scaleX('+Math.max(0,Math.min(1,1+20*Math.log10(peak)/60))+')';
    }};
  }else if(kind==='textModulator'){
    const seedRow=el('div','','textSeedRow');
    knobs.after(seedRow);
    numeric(seedRow,'seed',false);
    function historyButton(label,iconName,from,to){
      const control=button(label,iconName,()=>editInspector(p=>{
        const mod=modById(id,p);
        if(!mod)return false;
        const seeds=textSeedStack(mod,from);
        if(!seeds.length)return false;
        pushCurrentTextSeed(mod,to);
        mod.seed=seeds.pop();
        if(seeds.length)mod[from]=seeds;else delete mod[from];
      }));
      control.type='button';
      updates.push(m=>{control.disabled=textSeedStack(m,from).length===0;});
      return control;
    }
    const previous=historyButton('Previous Seed','undo-2','seedHistory','seedForward');
    const next=historyButton('Next Seed','redo-2','seedForward','seedHistory');
    const shuffle=button('Randomize Seed','dice-5',()=>editInspector(p=>{
      const mod=modById(id,p);
      if(!mod)return false;
      const draw=new Uint32Array(1);
      do{crypto.getRandomValues(draw);}while((draw[0]&0x7fffffff)===(mod.seed??1));
      pushCurrentTextSeed(mod,'seedHistory');
      delete mod.seedForward;
      mod.seed=draw[0]&0x7fffffff;
    }));
    shuffle.type='button';
    seedRow.append(previous,next,shuffle);
    bandView=createTextPanel(scope,options,save,current);
    updates.push(bandView.update);
  }else if(kind==='spectrumFollower'){
    choice(options,'mode','Mode',[['level','Band Level'],['share','Band Share']],'level');
    const cuts=el('div','','spectrumCuts');options.after(cuts);
    const showLow=numeric(cuts,'lowHz',false),showHigh=numeric(cuts,'highHz',false);
    const range=controls('nodeFields');
    numeric(range,'floorDb',false);numeric(range,'ceilingDb',false);
    updates.push(m=>range.hidden=m.mode==='share');
    bandView=createSpectrumBand(scope,id,(lo,hi)=>{showLow(lo);showHigh(hi);});
    updates.push(bandView.update);
  }else if(spec.curve){
    updates.push(createModCurve(scope,controls('pointSettings'),initial));
    if(kind==='segments'){
      const points=m=>m.points.map((_,i)=>[i,String(i+1)]);
      choice(options,'loopStart','Loop Start',m=>points(m).slice(0,m.loopEnd),0,Number,m=>['loop','pingpong'].includes(m.mode));
      choice(options,'loopEnd','Release Start',m=>points(m).slice(m.loopStart+1,-1),1,Number,m=>!!m.mode&&m.mode!=='once');
    }
  }else if(spec.mixer){
    scope.remove();options.className='mixerOutput';knobs.className='mixerChannels';
    const audio=kind==='audioMixer';
    outputFader(options,'Output',audio?'outputGainDb':'outputDepth',audio);
    updates.push(createMixerChannels(knobs,id,audio));
  }else if(kind==='osc'){
    choice(options,'oscWave','Waveform',[['triSaw','Tri-Saw'],['saw','Saw'],['pulse','Pulse'],['triangle','Triangle']],'triSaw');
    numeric(options,'pulseWidth',true);
    const svg=facePart(scope,'svg',{viewBox:'0 0 256 46',preserveAspectRatio:'none',role:'img','aria-label':'OSC waveform preview'});
    faceLine(svg,2,23,254,23,'traceAxis');
    const trace=facePart(svg,'path',{class:'traceLine',fill:'none'});
    const pitch=el('output','MIDI','oscPitch');options.append(pitch);
    bandView={showActivity(m,reading){
      const plot=reading?.oscPlot;if(!plot)return;
      const path=plot.points.map((v,i)=>(i?'L':'M')+(2+252*i/(plot.points.length-1)).toFixed(1)+' '+(23-21*v).toFixed(2)).join(' ');
      if(trace.getAttribute('d')!==path)trace.setAttribute('d',path);
      const text=plot.note?plot.note+' · '+frequencyText(plot.hz):'MIDI';
      if(pitch.textContent!==text)pitch.textContent=text;
    }};
  }else if(kind==='macroOscillator'){
    const models=builtinControlCatalog[kind].find(parameter=>parameter.key==='macroModel').choices;
    const modelSelect=choice(options,'macroModel','Model',models.map((name,i)=>[i,name]),8,Number);
    modelSelect.title='24 synthesis models';
    choice(options,'macroMode','Play Mode',[['gate','MIDI Gate'],['strike','Strike'],['drone','Drone']],'gate');
    scope.before(options);scope.classList.add('macroMonitor');
    const header=el('div','','macroStatus'),pitch=el('span','','macroPitch'),effectiveModel=el('span','','macroLiveModel');
    header.append(pitch,effectiveModel);scope.append(header);
    numeric(header,'macroRoot',false,m=>m.macroMode==='drone');
    const meters=outputLabels(initial).map((label,i)=>{
      const row=el('div','','macroLane'),track=el('div','','macroMeter'),fill=el('span','','macroMeterFill');
      track.setAttribute('role','meter');track.setAttribute('aria-label',label+' level');track.setAttribute('aria-valuemin','-72');track.setAttribute('aria-valuemax','0');
      const jack=port(id,'output','audio',String(i));jack.dataset.label=label;
      track.append(fill);row.append(el('span',label),track,jack);scope.append(row);
      return {track,fill};
    });
    function display(model,reading={}){
      const transpose=(model.macroTune??0)+((model.pitchOctave??0)*12+(model.pitchCents??0)/100-(model.pitchReference??0));
      const basePitch=bounded((model.rootNote??60)+transpose,-119,120);
      const nearest=Math.round(basePitch),notes=['C','C♯','D','D♯','E','F','F♯','G','G♯','A','A♯','B'];
      const note=reading.note??notes[(nearest%12+12)%12]+(Math.floor(nearest/12)-1);
      const hz=reading.hz??440*Math.pow(2,(basePitch-69)/12);
      pitch.textContent=note+' · '+frequencyText(hz);
      header.classList.toggle('sounding',!!reading.active);
      effectiveModel.textContent=reading.model!==model.macroModel?reading.modelName??'':'';
      const peaks=[reading.out??0,reading.aux??0];
      meters.forEach(({track,fill},i)=>{
        const db=bounded(20*Math.log10(peaks[i]),-72,0);
        fill.style.transform='scaleX('+((db+72)/72)+')';
        track.setAttribute('aria-valuenow',roundTenth(db));
        track.setAttribute('aria-valuetext',peaks[i]>0?currentText(db)+' dBFS':'Silence');
      });
    }
    updates.push(display);
    bandView={showActivity(m,reading){if(m&&reading.macroOsc)display(m,reading.macroOsc);}};
    const extra=controls();
    for(const name of ['macroLevel','macroDecay','lpgColour','pitchEnvelope','timbreEnvelope','morphEnvelope'])numeric(extra,name,true);
    const output=controls('nodeFields');
    numeric(output,'oscOutput','fader');
  }else if(kind==='imageScanner'){
    bandView=createImageScannerPanel(scope,initial,save,current);
    loadDroppedAsset=bandView.loadImage;
    updates.push(bandView.update);
    choice(options,'imageStep','Pixel Step',[4,8,16,32,64].map(step=>[step,step+' px']),8,Number);
    choice(options,'imageBlend','Blend Mode',[
      ['add','Add'],['multiply','Multiply'],['divide','Divide'],['subtract','Subtract'],['difference','Difference']
    ],'add');
    const detail=controls('nodeFields');
    choice(detail,'imageLoop','Loop Style',[['wrap','Wrap'],['pingPong','Ping-Pong']],'wrap');
    choice(detail,'imageBipolar','Modulation Polarity',[[true,'Bipolar'],[false,'Unipolar']],true,value=>value==='true');
    const extra=controls();
    for(const name of ['imageStartX','imageStartY','imageHue'])numeric(extra,name,true);
    numeric(extra,'imageOutputDb','fader');
  }else if(kind==='operatorFm'){
    bandView=createOperatorPanel(scope,options,initial,port,save,current,choice);
    updates.push(bandView.update);
    const detail=controls('nodeFields');
    numeric(detail,'rootNote',false);numeric(detail,'triggerVelocity',true);numeric(detail,'operatorOutput','fader');
    updates.push(bandView.bankActions(detail));
  }else if(spec.scannerInputs){
    options.remove();knobs.remove();
    bandView=createScannerPanel(scope,initial,save,current);
    if(!mirrored)modulationHandles.push(bandView.modulationHandle);
    updates.push(bandView.update);
  }else if(kind==='altWarper'){
    const modes=[
      ['bendPlus','Bend +'],['bendMinus','Bend -'],['bendBoth','Bend +/-'],['pwm','PWM'],
      ['asymPlus','Asym +'],['asymMinus','Asym -'],['asymBoth','Asym +/-'],['flip','Flip'],
      ['mirror','Mirror'],['remap1','Remap 1'],['remap2','Remap 2'],['remap3','Remap 3'],
      ['remap4','Remap 4'],['quantize','Quantize'],['oddEven','Odd/Even']
    ];
    const mode=choice(options,'warpMode','Mode',modes,'bendPlus');
    const remap=controls('pointSettings warperPoints');
    scope.classList.add('warperScope');
    const preview=facePart(scope,'svg',{viewBox:'0 0 220 80',preserveAspectRatio:'none',
      role:'img','aria-label':'Warp preview on a reference waveform',class:'warperPreview'});
    for(const x of [6,58,110,162,214])faceLine(preview,x,5,x,62,'traceAxis');
    faceLine(preview,6,34,214,34,'traceAxis');
    const input=facePart(preview,'path',{class:'warperReference'}),output=facePart(preview,'path',{class:'traceLine'});
    facePart(preview,'text',{x:6,y:75}).textContent='Preview';
    const liveAmount=facePart(preview,'text',{x:214,y:75,'text-anchor':'end',class:'warperLive'});
    const graph=el('div','','warperCurve');scope.append(graph);
    const refreshCurve=createModCurve(graph,remap,initial);
    bandView={showActivity(m,reading){
      const plot=reading?.altWarperPlot;
      if(!plot||!m)return;
      const path=values=>values.map((v,i)=>(i?'L':'M')+(6+208*i/(values.length-1)).toFixed(2)+' '+(34-28*v).toFixed(2)).join(' ');
      input.setAttribute('d',path(plot.input));output.setAttribute('d',path(plot.output));
      liveAmount.textContent=currentText(100*plot.amount)+'%';
    }};
    updates.push(m=>{
      const isRemap=m.warpMode?.startsWith('remap');
      const centered=['bendBoth','asymBoth','oddEven'].includes(m.warpMode);
      mode.title=centered?'50% · Original waveform':'0% · Original waveform';
      preview.classList.toggle('hidden',!!isRemap);
      graph.hidden=!isRemap;remap.hidden=!isRemap;
      if(isRemap)refreshCurve(m);
    });
  }else if(spec.audio){
    scope.remove();
    if(kind==='utility'){
      const bassRow=el('div','','utilityModes');knobs.after(bassRow);
      for(const [row,key,label,description,channel] of [
        [options,'invertL','Invert L','Invert left input polarity','L'],
        [options,'swapLR','Swap L/R','Swap the left and right channels'],
        [options,'invertR','Invert R','Invert right input polarity','R'],
        [bassRow,'mono','Mono','Sum left and right to mono before Pan'],
        [bassRow,'bassMono','Bass Mono','Narrow low frequencies below the crossover to mono']
      ]){
        const button=el('button',label);button.type='button';button.dataset.param=key;button.title=description;
        if(channel)showPolarityIcon(button,label,channel);
        button.onclick=act(()=>editInspector(p=>{
          const m=modById(id,p);if(!m)return false;m[key]=!m[key];
        },{field:button}));
        bindParameterReset(button,()=>save(key,false,button));
        row.append(button);updates.push(m=>button.setAttribute('aria-pressed',String(!!m[key])));
      }
      numeric(bassRow,'bassHz',false,m=>m.bassMono);
    }else if(spec.split){
      if(kind==='bandSplit'){
        bandView=createBandSplitPanel(options,knobs,id,port);
        updates.push(bandView.update);
      }else{
        options.remove();knobs.className='splitOutputs';
        for(const [i,label] of outputLabels(initial).entries()){
          const row=outputFader(knobs,label,label.toLowerCase()+'GainDb',true);
          row.classList.add('splitOutput');
          const jack=port(id,'output','audio',String(i));jack.dataset.label=jack.title=label;
          row.append(jack);
        }
      }
    }
  }else updates.push(m=>updateNodeTrace(scope,m));
  if(kind==='trigger'||(lfo&&kind!=='random')||(spec.group==='Envelopes'&&!spec.audioTap)){
    triggerSettings=el('section','','configCard');
    triggerSettings.append(el('h3',kind==='trigger'?'Panel Triggers':'Legacy Trigger'));
    const gate=el('div','','modSectionBody');triggerSettings.append(gate);
    const timing=kind==='trigger'?null:controls('nodeFields');
    if(lfo)choice(timing,'phaseMode','Phase Mode',[['free','Free-Running'],['timeline','Transport Sync'],['reset',kind==='sh'?'Sample on Trigger':'Reset on Trigger']],'free');
    const sources=el('div','','modGateSources');gate.append(sources);
    let signature;
    updates.push(m=>{
      const buttons=state.patch.controls.filter(c=>c.type==='button').map(c=>[c.id,c.name]);
      const choices=kind==='trigger'?buttons:[['@play','Transport Start'],['@beat','Beat Pulse'],...buttons,
        ...(state.patch.mods??[]).filter(n=>n.kind==='follower').map(n=>[n.id,n.name+' · Gate'])];
      triggerSettings.hidden=kind==='trigger'?(!buttons.length||m.mode==='free'):clocked(m)||!(m.phaseMode||m.gates.length);
      if(timing)timing.hidden=triggerSettings.hidden||(!lfo&&!m.gates.includes('@beat'));
      const next=JSON.stringify(choices);
      if(next!==signature){
        signature=next;sources.replaceChildren();
        for(const [source,label] of choices){
          const row=el('label','','gateSource'),input=el('input');input.type='checkbox';input.value=source;
          row.append(input,el('span',label));sources.append(row);
          input.onchange=act(async()=>{
            const checked=input.checked;
            try{await editInspector(p=>{
              const mod=modById(id,p);if(!mod)return false;
              mod.gates=mod.gates.filter(s=>s!==source);
              if(checked){mod.gates.push(source);if(lfo)mod.phaseMode='reset';}
            });}finally{input.checked=!!current()?.gates.includes(source);}
          });
          bindParameterReset(input,()=>{
            if(input.checked){input.checked=false;return input.onchange();}
          });
        }
      }
      for(const input of sources.querySelectorAll('input'))input.checked=m.gates.includes(input.value);
    });
    const clock=m=>m.gates.includes('@beat');
    if(kind!=='trigger'){
      beatField(timing,'clockBeats','Trigger Interval',1,clock);
      numeric(timing,'width',true,clock);
    }
  }
  function selectPanel(){
    if(!mirrored&&(!nodeSelection.has(id)||nodeSelection.size>1)){selectNodes([id],id);act(renderParams)();}
  }
  element.addEventListener('pointerdown',e=>{if(e.button===0)selectPanel();},true);
  element.addEventListener('focusin',selectPanel);
  element.oncontextmenu=e=>{if(e.target.closest('input,textarea,select'))e.stopPropagation();};
  const showNodeActivity=bandView?.showActivity??(spec.audio||spec.mixer?null:createLiveScope(scope,initial));
  function showActivity(m,reading,rendered,now,ports){
    const meters=m&&!m.bypass?reading.parameterMeters:null;
    const band=activeBand(m);
    for(const [key,meter] of controlMeters)meter(meters?.[band?eqParameterKey(band.id,key):key]);
    showNodeActivity?.(m,reading,rendered,now,ports);
  }
  return {element,showActivity,refreshModulation,triggerSettings,loadDroppedAsset,
    disconnect(){for(const face of faces)face.disconnect();bandView?.disconnect?.();},
    update(m){for(const refresh of updates)refresh(m);refreshModulation();}};

  function outputFader(host,label,key,audio){
    const scale=audio?1:100,initialValue=audio?0:1;
    const row=createLevelFader(audio,()=>((current()?.[key]??initialValue)*scale),
      (v,field)=>save(key,v/scale,field),!audio);
    if(row.meter){
      controlMeters.set(key,row.meter);
      addModulationHandle(row.track,key,label,(route,depth,polarity)=>
        lfoMappingRange(route,depth,polarity,((current()?.[key]??1)+1)/2,t=>currentText((2*t-1)*100)+'%'));
    }
    row.root.dataset.param=key;host.append(row.root);
    updates.push(()=>row.update(label));
    return row.root;
  }
}

function createScopeSweep(layer){
  // ScopeWindow supplies a min/max pair per 8 ms of audio. Keep each column at
  // its time position and overwrite it on the next sweep.
  const columns=128,binMs=8;
  const peaks=facePart(layer,'path',{class:'livePeaks'}),line=facePart(layer,'path',{class:'liveLine'});
  const point=facePart(layer,'circle',{r:1.65,class:'livePoint',visibility:'hidden'});
  const points=[],ranges=[],pending=[];
  let head=0,frame=0,clock=0;
  function reset(){
    cancelAnimationFrame(frame);frame=0;head=0;
    points.length=ranges.length=pending.length=0;
    line.setAttribute('d','');peaks.setAttribute('d','');point.setAttribute('visibility','hidden');
  }
  function paint(now){
    frame=0;
    if(document.hidden||!layer.isConnected){reset();return;}
    const available=pending.length/2;
    // Catch up after a delayed host reply without replaying a stale backlog.
    const count=Math.min(available,Math.max(Math.floor((now-clock)/binMs),available-8));
    if(count>0){
      let x,y;
      for(let i=0;i<count;++i){
        x=(2+102*head/(columns-1)).toFixed(2);
        const low=pending[2*i],high=pending[2*i+1];
        y=((low+high)/2).toFixed(2);
        points[head]=x+' '+y;ranges[head]=low===high?'':'M'+x+' '+low.toFixed(2)+'V'+high.toFixed(2);
        head=(head+1)%columns;
      }
      pending.splice(0,count*2);
      // Leave a small gap ahead of the cursor between successive sweeps.
      const fresh=points.slice(0,head).join(' '),previous=points.slice(head+2).join(' ');
      line.setAttribute('d',(fresh?'M'+fresh:'')+(previous?'M'+previous:''));
      peaks.setAttribute('d',ranges.slice(0,head).join('')+ranges.slice(head+2).join(''));
      faceAttrs(point,{cx:x,cy:y,visibility:'visible'});
      clock=Math.min(now,clock+count*binMs);
    }
    if(pending.length)frame=requestAnimationFrame(paint);
  }
  return {reset,append(trace,normalize,now){
    if(!trace.length)return;
    for(const v of trace)pending.push(29-26*normalize(v));
    if(pending.length>2*columns)pending.splice(0,pending.length-2*columns);
    if(!frame){clock=now;frame=requestAnimationFrame(paint);}
  }};
}

function createLiveScope(host,model){
  const curve=modKinds[model.kind].curve,oscillator=modKinds[model.kind].group==='LFO';
  let svg,layer,line,point,sweep,lastAudio=-Infinity,lastSignal=-Infinity;
  return (m,reading,rendered,now)=>{
    if(rendered)lastAudio=now;
    if(rendered&&(reading.signal||reading.gatePulse||reading.position>=0))lastSignal=now;
    const recent=now-lastAudio<160;
    if(curve&&recent&&!rendered)return;
    const active=recent && (curve?reading.position>=0:oscillator||now-lastSignal<1024);
    if(!active){
      if(layer&&host.classList.contains('liveScope')){
        layer.style.display='none';host.classList.remove('liveScope');sweep?.reset();
      }
      return;
    }
    if(!curve&&!reading.trace.length&&!host.classList.contains('liveScope'))return;
    if(svg!==host.firstElementChild){
      svg=host.firstElementChild;if(!svg)return;
      layer=facePart(svg,'g',{class:'liveScopeLayer','aria-hidden':'true'});
      if(curve){
        line=facePart(layer,'path',{class:'liveLine'});point=facePart(layer,'circle',{r:2.7,class:'livePoint'});
      }else sweep=createScopeSweep(layer);
    }
    layer.style.display='';host.classList.add('liveScope');
    const normalized=v=>{
      if(m.kind==='transfer' && m.inputRange && m.inputRange!=='bipolar')return bounded(m.inputRange==='reflect'?Math.abs(v):v,0,1);
      return bounded(m.kind==='invert'||shaperIds.includes(m.kind)||(oscillator && m.bipolar!==false)?(v+1)/2:v,0,1);
    };
    if(curve){
      const bottom=svg.viewBox.baseVal.height-5;
      const x=6+208*reading.position,y=bottom-(bottom-5)*normalized(reading.positionValue);
      line.setAttribute('d','M'+x+' 5V'+bottom);faceAttrs(point,{cx:x,cy:y});return;
    }
    sweep.append(reading.trace,normalized,now);
  };
}

function createLevelFader(audio,read,write,feedback=false){
  const unit=audio?'dB':'%',min=audio?-60:-100,max=audio?12:100;
  const root=el('div','','levelFader'),name=el('span'),fader=el('input'),field=el('input');
  fader.type='range';field.type='number';
  for(const f of [fader,field]){f.min=min;f.max=max;f.step='any';}
  let track=fader,meter;
  if(feedback){
    track=el('div','','levelFaderTrack');track.append(fader);
    const svg=facePart(track,'svg',{class:'levelFaderMeter','aria-hidden':'true',focusable:'false'});
    let paint,width;
    meter=reading=>{
      if(!reading){paint?.(null);return;}
      if(svg.clientWidth!==width){
        width=svg.clientWidth;
        svg.replaceChildren();
        const point=t=>[t*width,5];
        paint=meterTrack(svg,(a,b)=>'M'+point(a).join(' ')+' L'+point(b).join(' '),point);
      }
      paint(reading);
    };
  }
  root.append(name,track,field,el('small',unit));
  let pending=0;
  function refresh(){
    if(pending)return;
    const v=read();fader.value=v;
    if(document.activeElement!==field)field.value=currentText(v);
  }
  async function apply(v,input){
    fader.value=v;if(input===fader)field.value=currentText(v);
    ++pending;
    try{await write(v,input);}finally{--pending;if(root.isConnected)refresh();}
  }
  bindFader(fader,act(v=>apply(v,fader)));
  fader.onkeydown=e=>{
    const direction={ArrowUp:1,ArrowRight:1,ArrowDown:-1,ArrowLeft:-1}[e.key];
    if(!direction)return;
    e.preventDefault();fader.value=bounded(roundTenth(fader.valueAsNumber+direction*.1),min,max);
    fader.dispatchEvent(new Event('input',{bubbles:true}));
  };
  liveField(field,()=>decimalValue(field),v=>apply(v,field),()=>currentText(read()),min+' to '+max+' '+unit,
    {value:read,defaultValue:audio?0:100,face:fader});
  return {root,track,meter,update(label){
    name.textContent=name.title=label;
    for(const input of [fader,field])input.setAttribute('aria-label',label+' ('+unit+')');
    refresh();
  }};
}

function createMixerChannels(host,id,audio){
  const rows=new Map(),empty=el('span',audio?'Connect an audio output':'Connect a modulation output','mixerEmpty');host.append(empty);
  const inputs=p=>audio?p.links:(p.modRoutes??[]).filter(r=>r.key==='mix');
  const value=r=>audio?r.gainDb??0:r.depth*100;
  return ()=>{
    const routes=inputs(state.patch).filter(r=>r.to===id),active=new Set();empty.hidden=!!routes.length;
    for(const r of routes){
      const key=JSON.stringify([r.from,r.fromPort??0]);
      const matches=l=>l.from===r.from&&l.to===id&&(l.fromPort??0)===(r.fromPort??0);
      active.add(key);let row=rows.get(key);
      if(!row){
        const read=()=>{const route=inputs(state.patch).find(matches);return route?value(route):0;};
        const write=(v,input)=>editInspector(p=>{
          const route=inputs(p).find(matches);
          if(!route||value(route)===v)return false;
          if(audio)route.gainDb=v;else route.depth=v/100;
        },{field:input});
        row=createLevelFader(audio,read,write);row.root.classList.add('mixerChannel');
        row.switches=['solo','mute'].map(key=>{
          const button=el('button',key==='solo'?'S':'M','mixerSwitch');
          button.type='button';button.dataset.switch=key;
          button.onclick=act(()=>editInspector(p=>{
            const route=inputs(p).find(matches);
            if(!route)return false;
            if(route[key])delete route[key];else route[key]=true;
          }));
          row.root.append(button);
          return {button,key};
        });
        host.append(row.root);rows.set(key,row);
      }
      const label=audio?audioOutputName(r.from,r.fromPort):sourcePortLabel(r.from,r.fromPort);
      row.update(label);
      for(const {button,key} of row.switches){
        button.title=(key==='solo'?'Solo ':'Mute ')+label;
        button.setAttribute('aria-label',button.title);
        button.setAttribute('aria-pressed',String(!!r[key]));
      }
    }
    for(const [key,row] of rows)if(!active.has(key)){row.root.remove();rows.delete(key);}
  };
}

function createModCurve(scope,body,initial){
  const {id,kind}=initial,remap=kind==='curve',transfer=kind==='transfer',warp=kind==='altWarper',shaper=remap||transfer||warp;
  const height=warp?124:shaper?144:104,bottom=height-5,span=bottom-5;
  const svg=facePart(scope,'svg',{viewBox:'0 0 220 '+height,preserveAspectRatio:'none',class:'curveEditor'});
  const hint='Double-click to add a point or remove an interior point. Alt-drag up or down on a segment to adjust its Curve, or on a point to adjust adjacent segments.';
  scope.title=hint;svg.setAttribute('aria-label',modKinds[kind].name+' curve editor. '+hint);
  for(const x of [6,58,110,162,214])faceLine(svg,x,5,x,bottom,'traceAxis');
  for(const y of [5,5+span/2,bottom])faceLine(svg,6,y,214,y,'traceAxis');
  if(warp)faceLine(svg,6,bottom,214,5,'warperReference');
  const path=facePart(svg,'path',{class:'traceLine'}),hitLayer=facePart(svg,'g',{}),segments=[],handles=[];
  const select=selectField(body,'Point'),coords=el('div','','modPointCoords');body.append(coords);
  let points=structuredClone(initial.points),chosen=0,dragging=false,pending=0,signature;
  const coordinateFields={};
  const factory=modDefaults(initial.kind).points;
  function pointDefault(list,i){
    const origin=list[i].origin;
    if(Number.isFinite(origin?.x)&&Number.isFinite(origin?.y))return origin;
    return list.length===factory.length?factory[i]:list[i];
  }
  function rememberPosition(list,i){
    const point=pointDefault(list,i);
    if(point!==list[i].origin)list[i].origin={x:point.x,y:point.y};
  }
  function clampX(index,x){
    if(index===0)return remap?bounded(x,0,points[1].x-Math.min(.00001,points[1].x/2)):0;
    if(index===points.length-1){
      const left=points[index-1].x;
      return remap?bounded(x,left+Math.min(.00001,(1-left)/2),1):1;
    }
    const left=points[index-1].x,right=points[index+1].x,margin=Math.min(.00001,(right-left)/3);
    return bounded(x,left+margin,right-margin);
  }
  function draw(){
    const px=x=>6+208*x,py=y=>bottom-span*y;
    let d='M'+px(0)+' '+py(points[0].y)+' H'+px(points[0].x);
    while(segments.length>=points.length)segments.pop().remove();
    for(let i=1;i<points.length;i++){
      const index=i-1,a=points[index],b=points[i];
      let line='';
      if(a.step)line=' H'+px(b.x)+' V'+py(b.y);
      else for(let step=1;step<=14;step++){
        const x=a.x+(b.x-a.x)*step/14;
        line+=' L'+px(x)+' '+py(curveAt(points,x));
      }
      d+=line;
      if(!segments[index]){
        const hit=facePart(hitLayer,'path',{class:'curveSegmentHit'});
        hit.onpointerdown=e=>{if(e.altKey && e.button===0){chosen=index;dragBend(e,hit,[index]);}};
        bindParameterReset(hit,()=>writePoint(index,{bend:0}));
        segments.push(hit);
      }
      segments[index].setAttribute('d','M'+px(a.x)+' '+py(a.y)+line);
    }
    path.setAttribute('d',d+' H214');
    while(handles.length>points.length)handles.pop().remove();
    points.forEach((point,i)=>{
      if(!handles[i]){
        const handle=facePart(svg,'circle',{r:3.7,class:'curvePoint'});handles.push(handle);
        bindParameterReset(handle,()=>{
          chosen=i;
          const anchor=pointDefault(modById(id).points,i);
          return writePoint(i,{x:clampX(i,anchor.x),y:anchor.y});
        });
        handle.onpointerdown=e=>{
          if(e.button!==0||dragging)return;
          chosen=i;
          if(e.altKey){
            dragBend(e,handle,[i-1,i].filter(index=>index>=0 && index<points.length-1));
            return;
          }
          if(warp&&(i===0||i===points.length-1)){e.stopPropagation();draw();return;}
          e.preventDefault();e.stopPropagation();dragging=true;draw();
          const before={...points[i]};let moved=false;
          trackPointer(handle,e,move=>{
            const at=coordinates(move);points[i].x=clampX(i,at.x);points[i].y=at.y;moved=true;draw();
          },async()=>{
            dragging=false;if(moved)await writePoint(i,{x:points[i].x,y:points[i].y});else refresh(modById(id));
          },()=>{dragging=false;points[i]=before;refresh(modById(id));draw();});
        };
      }
      faceAttrs(handles[i],{cx:px(point.x),cy:py(point.y)});handles[i].classList.toggle('chosen',i===chosen);
    });
    syncModOptions(select,points.map((_,i)=>[i,String(i+1)]));select.value=String(chosen);
    const endpoint=chosen===0||chosen===points.length-1;
    for(const [key,input] of Object.entries(coordinateFields)){
      input.disabled=key==='x'?endpoint&&!remap:key==='y'?warp&&endpoint:chosen===points.length-1;
      if(document.activeElement!==input)input.value=currentText((points[chosen][key]??0)*100);
    }
    remove.disabled=endpoint;add.disabled=points.length>=64;
  }
  async function writePoint(i,values,field){
    ++pending;
    try{await editInspector(p=>{
      const list=modById(id,p)?.points;if(!list?.[i])return false;
      rememberPosition(list,i);Object.assign(list[i],values);
    },{field});}
    finally{if(!--pending)refresh(modById(id),true);}
  }
  function dragBend(e,target,indices){
    if(dragging)return;
    e.preventDefault();e.stopPropagation();dragging=true;
    const startY=e.clientY,original=indices.map(i=>({...points[i]}));
    function preview(event){
      const delta=(startY-event.clientY)/100;
      indices.forEach((i,k)=>{
        points[i].bend=bounded((original[k].bend??0)+delta,-1,1);
        if(original[k].step)points[i].step=delta===0;
      });
      draw();
    }
    trackPointer(target,e,preview,async up=>{
      dragging=false;
      if(up.clientY===startY){refresh(modById(id),true);return;}
      preview(up);
      const bends=indices.map(i=>points[i].bend);
      ++pending;
      try{await editInspector(p=>{
        const list=modById(id,p)?.points;
        if(!list || list.length!==points.length)return false;
        indices.forEach((i,k)=>{list[i].bend=bends[k];if(list[i].step)list[i].step=false;});
      });}finally{if(!--pending)refresh(modById(id),true);}
    },()=>{dragging=false;refresh(modById(id),true);},true);
  }
  function coordinates(e,applySnap=true){
    const p=new DOMPoint(e.clientX,e.clientY).matrixTransform(svg.getScreenCTM().inverse());
    const grid=transfer&&applySnap?Number(body.querySelector('[data-snap-grid]')?.value):0;
    const coord=v=>bounded(grid?Math.round(v*grid)/grid:v,0,1);
    return {x:coord((p.x-6)/208),y:coord((bottom-p.y)/span)};
  }
  function shiftPointMappings(p,index,delta){
    if(kind!=='curve')return;
    function shift(map,target){
      if(target!==id||!/^point\d+$/.test(map.key))return true;
      const i=Number(map.key.slice(5))-1;
      if(delta<0&&i===index)return false;
      if(i>=index){map.key='point'+(i+delta+1);map.label='Point Output '+(i+delta+1);}
      return true;
    }
    for(const control of p.controls)control.maps=control.maps.filter(map=>shift(map,map.node));
    if(p.modRoutes)p.modRoutes=p.modRoutes.filter(map=>shift(map,map.to));
  }
  function insert(pt){
    return editInspector(p=>{
      const m=modById(id,p);if(!m||m.points.length>=64)return false;
      let i=m.points.findIndex(q=>q.x>=pt.x);
      if(i===-1)i=m.points.length;
      if((i===0||i===m.points.length)&&!remap)return false;
      if(m.points.some(q=>Math.abs(q.x-pt.x)<.00002))return false;
      if(kind==='segments'){
        m.loopStart??=0;
        m.loopEnd??=Math.max(1,m.points.length-2);
      }
      m.points.forEach((_,index)=>rememberPosition(m.points,index));
      m.points.splice(i,0,{...pt,bend:0,origin:{x:pt.x,y:pt.y}});chosen=i;
      shiftPointMappings(p,i,1);
      if(i<=m.loopStart)++m.loopStart;if(i<=m.loopEnd)++m.loopEnd;
    });
  }
  select.onchange=()=>{chosen=Number(select.value);draw();};
  for(const [key,label,low] of [['x',shaper?'Input %':'Time %',0],['y',shaper?'Output %':'Level %',0],['bend','Curve %',-100]]){
    const input=inputField(coords,label,'number','');coordinateFields[key]=input;input.min=low;input.max=100;input.dataset.point=key;
    liveField(input,()=>warp?validNumber(input):decimalValue(input),v=>{
      const value=key==='x'?clampX(chosen,v/100):v/100;
      points[chosen][key]=value;draw();return writePoint(chosen,{[key]:value},input);
    },()=>currentText((points[chosen][key]??0)*100),label+' is out of range.',{defaultValue:()=>{
      if(key==='bend')return 0;
      const value=pointDefault(modById(id).points,chosen)[key];
      return (key==='x'?clampX(chosen,value):value)*100;
    }});
  }
  const actions=el('div','','modPointActions');body.append(actions);
  const add=action('Add Point',()=>{
    const i=Math.min(chosen,points.length-2),x=(points[i].x+points[i+1].x)/2;return insert({x,y:curveAt(points,x)});
  });
  function removePoint(i){
    return editInspector(p=>{
      const m=modById(id,p);if(!m||i<=0||i>=m.points.length-1)return false;
      m.points.forEach((_,index)=>rememberPosition(m.points,index));
      m.points.splice(i,1);chosen=i-1;
      shiftPointMappings(p,i,-1);
      if(i<=m.loopStart)m.loopStart=Math.max(0,m.loopStart-1);
      if(i<=m.loopEnd)m.loopEnd=Math.max(1,m.loopEnd-1);
      if(kind==='segments'){
        if(m.points.length===2)m.mode='once';
        const lastRelease=Math.max(1,m.points.length-2);
        m.loopEnd=bounded(m.loopEnd??lastRelease,1,lastRelease);
        m.loopStart=bounded(m.loopStart??0,0,m.loopEnd-1);
      }
    });
  }
  const remove=action('Remove Point',()=>removePoint(chosen));actions.append(add,remove);
  svg.ondblclick=act(e=>{
    if(e.button!==0||e.altKey||e.ctrlKey)return;
    e.preventDefault();e.stopPropagation();
    const i=handles.indexOf(e.target);
    return i===-1?insert(coordinates(e)):removePoint(i);
  });
  if(transfer)setupTransferTools(svg,body,e=>coordinates(e,false),()=>points,next=>{
    dragging=true;points=next;chosen=Math.min(chosen,next.length-1);draw();
  },async next=>{
    dragging=false;
    if(next)await editInspector(p=>{modById(id,p).points=next;});
    refresh(modById(id),true);
  });
  function refresh(m,force=false){
    if(!m||dragging||pending)return;
    const next=JSON.stringify(m.points);if(next===signature&&!force)return;
    signature=next;points=structuredClone(m.points);chosen=Math.min(chosen,points.length-1);draw();
  }
  return refresh;
}
