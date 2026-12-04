'use strict';

// Numeric specifications use display units. scale converts the stored value to display units.
const modNumbers={
  sampleGain:{key:'gainDb',label:'Gain',unit:'dB',min:-60,max:24,initial:0},
  tune:{label:'Tune',unit:'st',min:-48,max:48,initial:0},
  rootNote:{label:'Root Note',min:0,max:127,initial:60,step:1},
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
  chaos:{label:'Chaos',unit:'%',min:0,max:100,initial:0,scale:100,hint:'逐步增加每轮的幅度变化，超过 50% 后部分字符会在步内再次变化。'},
  glide:{label:'Glide',unit:'%',min:0,max:100,initial:0,scale:100},
  randomSlew:{key:'slew',label:'Smoothing',unit:'%',min:0,max:100,initial:0,scale:100},
  randomRate:{key:'rate',label:'Rate',unit:'Hz',min:.02,max:50,initial:1,log:true},
  correlation:{label:'Correlation',unit:'%',min:-100,max:100,initial:0,scale:100,hint:'Feedback / Correlation: negative values favour opposite levels; +100% holds the last value.'},
  amount:{label:'Amount',unit:'%',min:0,max:100,initial:100,scale:100},
  seed:{label:'Seed',min:0,max:2147483647,initial:1,step:1},
  width:{label:'Gate Length',unit:'%',min:1,max:99,initial:50,scale:100}
};
const beatDivisions=[[.0625,'1/64'],[.125,'1/32'],[.25,'1/16'],[1/3,'1/8T'],[.5,'1/8'],[.75,'1/8D'],
  [1,'1/4'],[1.5,'1/4D'],[2,'1/2'],[4,'1/1'],[8,'8 beats'],[16,'16 beats']];

const triggerDivisions=[256,128,64,32,16,8,4,2,1].flatMap(n=>
  [[4/n,'1/'+n],[4/n*2/3,'1/'+n+'T'],[4/n*1.5,'1/'+n+'D']]).concat([[8,'8 beats'],[16,'16 beats']]).sort((a,b)=>a[0]-b[0]);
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
  field.rows=2;field.placeholder='输入文字、数字或标点';field.spellcheck=false;field.dataset.param='text';
  field.setAttribute('aria-label','调制文字');options.append(field);
  scope.title='将 Trigger 接到 Gate / Reset，每个字符一步。数字 0–9 指定强度，逗号停一步，句号和换行停两步。';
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

function createModPanel(initial,port,mirrored=false){
  const {id,kind}=initial,spec=modKinds[kind],lfo=spec.group==='LFO',updates=[];
  const element=el('div','','modPanel'),scope=el('div','','modWave'),options=el('div','','modOptions');
  const knobs=el('div','','modKnobs');
  element.dataset.kind=kind;element.append(scope,options,knobs);
  const current=()=>modById(id);
  function save(key,value,field){
    return editInspector(p=>{
      const m=modById(id,p);if(!m||m[key]===value)return false;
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
      m[key]=value;
    },{field});
  }
  function choice(parent,key,label,choices,initialValue,convert=v=>v,visible=()=>true){
    const select=selectField(parent,label);select.dataset.param=key;
    let pending=0;
    function refresh(m){
      select.parentElement.hidden=!visible(m);
      let items=typeof choices==='function'?choices(m):choices;
      const value=m[key]??initialValue;
      if(items===beatDivisions&&!items.some(([n])=>Math.abs(n-value)<1e-6))items=[...items,[value,currentText(value)+' beats']];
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
  function numeric(parent,name,dial,visible=()=>true){
    const {key=name,label,unit='',min,max,initial,scale=1,log,step='any'}=modNumbers[name];
    const wrap=el('div','',dial?'modDial':'modNumber'),caption=el('span',label,'modCaption');
    const entry=el('label','','modValue'),input=el('input');input.type='number';input.step=step;input.min=min;input.max=max;input.dataset.param=key;
    const accessible=label+(unit?' ('+unit+')':'');input.setAttribute('aria-label',accessible);wrap.title=modNumbers[name].hint??accessible;
    const suffix=unit?el('span',unit):null;
    entry.append(input);if(suffix)entry.append(suffix);wrap.append(caption);parent.append(wrap);
    const noteName=name==='rootNote'?el('span','','sampleNoteName'):null;
    if(noteName)entry.append(noteName);
    const pan=name==='pan';
    const panReadout=pan?el('span','','panReadout'):null;
    if(panReadout){
      entry.classList.add('panValue');panReadout.setAttribute('aria-hidden','true');entry.append(panReadout);
    }
    const start=log?Math.log(min||1):min,end=log?Math.log(max+(min===0?1:0)):max;
    const signed=pan||name==='correlation';
    const position=v=>signed?v:log?(Math.log(v+(min===0?1:0))-start)/(end-start):(v-min)/(max-min);
    const physical=t=>log?Math.exp(start+t*(end-start))-(min===0?1:0):min+t*(max-min);
    const model={type:'knob',name:accessible,min:signed?min:0,max:signed?max:1,value:position(initial)};
    let face,slider,pending=0,lastShown,lastUnit;
    const read=m=>m[key]===undefined?initial:m[key]*scale;
    const envelopeTime=(spec.group==='Envelopes'||spec.sampler)&&unit==='ms';
    const seconds=v=>envelopeTime&&v>1000;
    const randomRate=name==='randomRate';
    const frequency=unit==='Hz';
    const shownUnit=v=>randomRate&&current()?.unit==='bar'?(v<.1?'% bar':'bar'):
      frequency?(key==='rate'&&v<.1?'mHz':frequencyReading(v).unit):seconds(v)?'s':unit;
    const divisor=u=>u==='s'||u==='kHz'?1000:u==='mHz'?.001:u==='% bar'?.01:1;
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
        wrap.title=label+' · '+text+' '+shownUnit(v)+(modNumbers[name].hint?' — '+modNumbers[name].hint:'');
        if(slider)slider.setAttribute('aria-label',label);
      }
      return text;
    }
    function readField(){
      if(spec.sampler){
        const value=validNumber(input);
        return value===null?null:value*(envelopeTime&&suffix.textContent==='s'?1000:1);
      }
      if(frequency){
        const value=validNumber(input);return value===null?null:value*divisor(suffix.textContent);
      }
      if(!envelopeTime)return step===1?validNumber(input):decimalValue(input);
      const value=validNumber(input);
      return value===null?null:roundTenth(value*(suffix.textContent==='s'?1000:1));
    }
    function display(v){
      if(noteName)noteName.textContent=['C','C♯','D','D♯','E','F','F♯','G','G♯','A','A♯','B'][v%12]+(Math.floor(v/12)-1);
      if(face&&(v!==lastShown||shownUnit(v)!==lastUnit)){
        model.value=position(v);face.display(model.value);
        lastUnit=shownUnit(v);
        let valueText=format(v)+' '+lastUnit;
        if(panReadout){
          const balance=roundTenth(v);
          valueText=balance===0?'Center':Math.abs(balance)+' % '+(balance<0?'L':'R');
          panReadout.textContent=valueText;
        }
        slider.setAttribute('aria-valuenow',v);slider.setAttribute('aria-valuetext',valueText);lastShown=v;
      }
      if(document.activeElement!==input)input.value=fieldText(v);
    }
    function refresh(m){wrap.hidden=!visible(m);if(!pending)display(read(m));}
    const write=async v=>{
      display(v);++pending;
      try{await save(key,v/scale,input);}
      finally{--pending;if(current())refresh(current());}
    };
    const fromDial=t=>bounded(signed?t:physical(bounded(t,0,1)),min,max);
    if(dial){
      face=makeSurfaceFace(model,t=>act(()=>write(fromDial(t)))(),'map');
      slider=face.element.querySelector('button');slider.setAttribute('aria-valuemin',min);slider.setAttribute('aria-valuemax',max);
      if(envelopeTime)slider.setAttribute('aria-label',label);
      face.element.querySelector('svg').setAttribute('viewBox','22 8 68 64');wrap.append(face.element);
    }
    wrap.append(entry);updates.push(refresh);
    const limits=frequency?(min<.1?roundTenth(min*1000)+' mHz':frequencyText(min))+' and '+frequencyText(max):min+' and '+max;
    liveField(input,readField,write,()=>fieldText(current()?read(current()):initial),randomRate?'Rate is outside the selected time base range.':accessible+' must be between '+limits+'.',
      {defaultValue:initial,face:slider,format:fieldText,...(dial?{range:()=>model,convert:fromDial}:
        frequency?{range:()=>({min,max,value:read(current())})}:{value:()=>read(current())})});
    // Keep the unit stable while typing. Enter or blur commits the completed number.
    if(envelopeTime||frequency)input.addEventListener('change',()=>{
      const value=readField();if(value!==null)input.value=fieldText(value);
    });
    return display;
  }
  let bandView,pointSettings,triggerSettings;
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
    options.append(el('span','Mode','triggerCaption'));
    switches(options,'mode','Mode',[['free','Free','Follow the host timeline. MIDI notes are ignored.'],
      ['retrig','Retrig','Restart on each MIDI Note On, then repeat.'],
      ['envelope','Envelope','Run one cycle per MIDI Note On and hold the endpoint.']]);
    knobs.append(el('span','Rate','triggerCaption'));
    switches(knobs,'unit','Time Base',[['beat','BPM','Sync to the host tempo.'],['hz','Hz','Cycles per second.']]);
    choice(knobs,'beats','Beat Division',triggerDivisions,1,Number,m=>m.unit!=='hz');
    numeric(knobs,'rate',true,m=>m.unit==='hz');
    const trial=el('button','Trigger','trialGate');
    trial.type='button';trial.title='Send a Note On';trial.setAttribute('aria-pressed','false');options.append(trial);
    bindTrigger(trial,{min:0,max:1},v=>{
      trial.setAttribute('aria-pressed',String(!!v));request('modGate',{id,high:!!v}).catch(ex=>notice(ex.message,true));
    });
    updates.push(m=>{trial.disabled=(m.mode??'free')==='free';});
  }
  if(spec.group==='Shaper' && kind!=='curve'){
    const dc=kind==='chebyshev',key=dc?'dcBlock':'aa',initial=!dc;
    const toggle=el('button',dc?'−DC':'AA','shaperToggle');toggle.type='button';
    toggle.title=dc?'DC Block (2 Hz)':'Anti-aliasing';toggle.setAttribute('aria-label',toggle.title);
    toggle.onclick=act(()=>save(key,!(current()[key]??initial),toggle));
    bindParameterReset(toggle,()=>save(key,initial,toggle));
    options.append(toggle);updates.push(m=>toggle.setAttribute('aria-pressed',String(m[key]??initial)));
    if(kind==='transfer')choice(options,'inputRange','Range',[['bipolar','Bipolar'],['clip','Unipolar · Clip'],['reflect','Unipolar · Reflect']],'bipolar');
  }
  if(kind==='lfo')choice(options,'wave','Waveform',[['sine','Sine'],['triangle','Triangle'],['saw','Sawtooth'],['square','Square']],'sine');
  if(spec.audioTap)updates.push(audioSourceField(options,'Audio Source','listen',p=>modById(id,p),'IN'));
  if(kind==='segments')choice(options,'mode','Mode',m=>m.points.length<3?[['once','One-Shot']]:
    [['once','One-Shot'],['hold','Hold'],['loop','Loop'],['pingpong','Ping-Pong']],'once');
  if(lfo){
    const bases=[['hz','Hz'],['beat','Beats']];
    if(kind==='random')bases.push(['bar','Bars']);
    choice(options,'unit','Time Base',bases,'hz',v=>v,m=>!clocked(m));
    choice(options,'bipolar','Polarity',[[true,'Bipolar'],[false,'Unipolar']],kind!=='random',v=>v==='true');
    choice(options,'beats','Beat Division',beatDivisions,1,Number,m=>!clocked(m)&&m.unit==='beat');
  }
  if(kind==='random')numeric(knobs,'randomRate',true,m=>!clocked(m)&&m.unit!=='beat');
  for(const name of spec.knobs)numeric(knobs,name,true,m=>name!=='rate'||(!clocked(m)&&m.unit!=='beat'));
  if(kind==='sh')numeric(knobs,'seed',false);
  if(kind==='invert'){
    scope.title='Invert modulation polarity';options.remove();knobs.remove();
  }
  if(spec.sampler){
    function toggle(parent,key,label,hint){
      const b=action(label,()=>save(key,!current()?.[key],b));b.title=hint;b.dataset.param=key;
      bindParameterReset(b,()=>save(key,false,b));parent.append(b);
      updates.push(m=>b.setAttribute('aria-pressed',String(!!m[key])));return b;
    }
    const load=button('加载采样','folder-open',async()=>{
      const sample=await request('chooseSample');
      if(sample)await save('sample',sample,load);
    });
    const trial=el('button');trial.type='button';trial.append(icon('play'));
    trial.title='试听';trial.setAttribute('aria-label','试听');
    bindTrigger(trial,{min:0,max:1},v=>request('modGate',{id,high:!!v}).catch(ex=>notice(ex.message,true)));
    const stop=button('停止','square',()=>request('stopSample',{id}));
    const filename=el('span','','sampleFilename'),format=el('small','','sampleFormat');
    const info=el('span','','sampleFileInfo'),bar=el('div','','sampleFileBar');
    const transport=el('div','','sampleTransport');transport.append(trial,stop);
    info.append(filename,format);load.append(info);load.classList.add('sampleFile');
    bar.append(load,transport);scope.before(bar);
    updates.push(m=>{
      const s=m.sample;
      filename.textContent=s?.name??'加载采样';load.title=s?'更换采样 · '+s.name:'加载采样';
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
      const snap=toggle(options,'snapZero','','编辑标记时贴近左声道最近的零交叉点');
      snap.append(icon('magnet'));snap.setAttribute('aria-label','Snap to Zero');
      const loopRow=el('div','','sampleLoopOptions');options.after(loopRow);
      choice(loopRow,'loopStyle','Loop Direction',[['wrap','Wrap'],['pingpong','Ping-Pong']],'wrap');
      const seam=el('span','','sampleSeam');loopRow.append(seam);
      updates.push(m=>{
        loopRow.hidden=m.playback!=='loop';
        const s=m.sample,range=sampleRange(m);
        if(s?.rate&&m.loopStyle!=='pingpong'){
          const frames=Math.round(range.loopOut*s.frames)-Math.round(range.loopIn*s.frames);
          seam.textContent='Crossfade · '+sampleTimeText(frames>1?frames*(m.loopCrossfade??0)/s.rate:0);
        }else seam.textContent='';
      });
      numeric(knobs,'loopCrossfade',true,m=>m.playback==='loop'&&m.loopStyle!=='pingpong');
      pointSettings=el('section','','configCard sampleSettings');
      for(const [title,fields] of [['Playback',['start','end','loopIn','loopOut']],['Pitch & Velocity',['rootNote','keyTrack','velocityAmount']],['Amp Envelope',['sampleAttack','sampleDecay','sampleSustain','sampleRelease']]]){
        const detail=el('div','','sampleParameters');pointSettings.append(el('h3',title),detail);
        for(const name of fields)numeric(detail,name,false,m=>name.startsWith('loop')?m.playback==='loop':name!=='sampleRelease'||m.playback!=='once');
      }
    }else{
      options.remove();toggle(knobs,'invertPolarity','Invert Polarity','反转左右声道的极性');
    }
  }else if(kind==='textModulator'){
    const seedRow=el('div','','textSeedRow');
    knobs.after(seedRow);
    numeric(seedRow,'seed',false);
    function historyButton(label,from,to){
      const button=action(label,()=>editInspector(p=>{
        const mod=modById(id,p);
        if(!mod)return false;
        const seeds=textSeedStack(mod,from);
        if(!seeds.length)return false;
        pushCurrentTextSeed(mod,to);
        mod.seed=seeds.pop();
        if(seeds.length)mod[from]=seeds;else delete mod[from];
      }));
      button.type='button';button.title=label+' Seed';button.setAttribute('aria-label',button.title);
      updates.push(m=>{button.disabled=textSeedStack(m,from).length===0;});
      return button;
    }
    const previous=historyButton('上一个','seedHistory','seedForward');
    const next=historyButton('下一个','seedForward','seedHistory');
    const shuffle=action('随机',()=>editInspector(p=>{
      const mod=modById(id,p);
      if(!mod)return false;
      const draw=new Uint32Array(1);
      do{crypto.getRandomValues(draw);}while((draw[0]&0x7fffffff)===(mod.seed??1));
      pushCurrentTextSeed(mod,'seedHistory');
      delete mod.seedForward;
      mod.seed=draw[0]&0x7fffffff;
    }));
    shuffle.type='button';shuffle.title='随机换 Seed';shuffle.setAttribute('aria-label',shuffle.title);
    seedRow.append(previous,next,shuffle);
    bandView=createTextPanel(scope,options,save,current);
    updates.push(bandView.update);
  }else if(kind==='spectrumFollower'){
    choice(options,'mode','Mode',[['level','Band Level'],['share','Band Share']],'level');
    const cuts=el('div','','spectrumCuts');options.after(cuts);
    const showLow=numeric(cuts,'lowHz',false),showHigh=numeric(cuts,'highHz',false);
    pointSettings=el('section','','configCard spectrumRange');
    pointSettings.append(el('h3','Band Level Range'));
    const range=el('div','','modSectionBody');pointSettings.append(range);
    numeric(range,'floorDb',false);numeric(range,'ceilingDb',false);
    updates.push(m=>pointSettings.hidden=m.mode==='share');
    bandView=createSpectrumBand(scope,id,(lo,hi)=>{showLow(lo);showHigh(hi);});
    updates.push(bandView.update);
  }else if(spec.curve){
    pointSettings=el('div','','configCard pointSettings');
    updates.push(createModCurve(scope,pointSettings,initial));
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
  }else if(spec.audio){
    scope.remove();
    if(kind==='utility'){
      const bassRow=el('div','','utilityModes');knobs.after(bassRow);
      for(const [row,key,label,description] of [
        [options,'invertL','Invert L','Invert left input polarity'],
        [options,'swapLR','Swap L/R','Swap the left and right channels'],
        [options,'invertR','Invert R','Invert right input polarity'],
        [bassRow,'mono','Mono','Sum left and right to mono before Pan'],
        [bassRow,'bassMono','Bass Mono','Narrow low frequencies below the crossover to mono']
      ]){
        const button=el('button',label);button.type='button';button.dataset.param=key;button.title=description;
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
    if(lfo)choice(gate,'phaseMode','Phase Mode',[['free','Free-Running'],['timeline','Transport Sync'],['reset',kind==='sh'?'Sample on Trigger':'Reset on Trigger']],'free');
    const sources=el('div','','modGateSources');gate.append(sources);
    let signature;
    updates.push(m=>{
      const buttons=state.patch.controls.filter(c=>c.type==='button').map(c=>[c.id,c.name]);
      const choices=kind==='trigger'?buttons:[['@play','Transport Start'],['@beat','Beat Pulse'],...buttons,
        ...(state.patch.mods??[]).filter(n=>n.kind==='follower').map(n=>[n.id,n.name+' · Gate'])];
      triggerSettings.hidden=kind==='trigger'?(!buttons.length||m.mode==='free'):clocked(m)||!(m.phaseMode||m.gates.length);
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
      choice(gate,'clockBeats','Trigger Interval',beatDivisions,1,Number,clock);
      numeric(gate,'width',false,clock);
    }
  }
  function selectPanel(){
    if(!mirrored&&(!nodeSelection.has(id)||nodeSelection.size>1)){selectNodes([id],id);act(renderParams)();}
  }
  element.addEventListener('pointerdown',e=>{if(e.button===0)selectPanel();},true);
  element.addEventListener('focusin',selectPanel);
  element.oncontextmenu=e=>{if(e.target.closest('input,textarea,select'))e.stopPropagation();};
  const showActivity=bandView?.showActivity??(spec.audio||spec.mixer?null:createLiveScope(scope,initial));
  return {element,showActivity,pointSettings,triggerSettings,update(m){for(const refresh of updates)refresh(m);}};

  function outputFader(host,label,key,audio){
    const scale=audio?1:100,initialValue=audio?0:1;
    const row=createLevelFader(audio,()=>((current()?.[key]??initialValue)*scale),
      (v,field)=>save(key,v/scale,field));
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

function createLevelFader(audio,read,write){
  const unit=audio?'dB':'%',min=audio?-60:-100,max=audio?12:100;
  const root=el('div','','levelFader'),name=el('span'),fader=el('input'),field=el('input');
  fader.type='range';field.type='number';
  for(const f of [fader,field]){f.min=min;f.max=max;f.step='any';}
  root.append(name,fader,field,el('small',unit));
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
  return {root,update(label){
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
        row=createLevelFader(audio,read,write);row.root.classList.add('mixerChannel');host.append(row.root);rows.set(key,row);
      }
      row.update(audio?audioOutputName(r.from,r.fromPort):nodeName(r.from));
    }
    for(const [key,row] of rows)if(!active.has(key)){row.root.remove();rows.delete(key);}
  };
}

function createModCurve(scope,body,initial){
  const {id,kind}=initial,remap=kind==='curve',transfer=kind==='transfer',shaper=remap||transfer;
  const bottom=shaper?119:47,span=bottom-5;
  const svg=facePart(scope,'svg',{viewBox:'0 0 220 '+(bottom+5),preserveAspectRatio:'none',class:'curveEditor'});
  const hint='Double-click to add a point or remove an interior point. Alt-drag up or down on a segment to adjust its Curve, or on a point to adjust adjacent segments.';
  scope.title=hint;svg.setAttribute('aria-label',modKinds[kind].name+' curve editor. '+hint);
  for(const x of [6,58,110,162,214])faceLine(svg,x,5,x,bottom,'traceAxis');
  for(const y of [5,5+span/2,bottom])faceLine(svg,6,y,214,y,'traceAxis');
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
      input.disabled=key==='x'?endpoint&&!remap:key==='bend'&&chosen===points.length-1;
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
    liveField(input,()=>decimalValue(input),v=>{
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
