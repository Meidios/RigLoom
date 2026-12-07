'use strict';

const modKinds={
  osc:{name:'OSC',group:'Oscillators',audio:true,knobs:['detune','sub','warmth','oscOutput']},
  macroOscillator:{name:'Macro Oscillator',group:'Oscillators',audio:true,knobs:['harmonics','timbre','morph']},
  operatorFm:{name:'Operator',group:'Oscillators',audio:true,knobs:['brightness','feedbackOffset']},
  strata:{name:'Strata',group:'Oscillators',audio:true,knobs:[]},
  loom:{name:'Loom',group:'Oscillators',audio:true,knobs:[]},
  slide:{name:'Slide',group:'Oscillators',audio:true,knobs:[]},
  saturator:{name:'Saturator',group:'Saturation',audio:true,knobs:['satDrive','satFocus','satMix','satOutput']},
  eq:{name:'EQ',group:'Equalizers',audio:true,knobs:[]},
  reverb:{name:'Reverb',group:'Reverbs',audio:true,knobs:['preDelayMs','decaySec','bloom','wetMix']},
  cistern:{name:'Cistern',group:'Reverbs',audio:true,knobs:[]},
  clouds:{name:'Clouds',group:'Granular',audio:true,knobs:[]},
  typhoon:{name:'Typhoon',group:'Granular',audio:true,knobs:[]},
  mesoTyphoon:{name:'MesoTyphoon',group:'Granular',audio:true,knobs:[]},
  ametista:{name:'Ametista',group:'Reverbs',audio:true,knobs:[]},
  spectralCompressor:{name:'Spectral Compressor',group:'Dynamics',audio:true,knobs:[]},
  ott:{name:'OTT',group:'Dynamics',audio:true,knobs:[]},
  fet76:{name:'FET 76',group:'Dynamics',audio:true,knobs:[]},
  opto2a:{name:'Opto 2A',group:'Dynamics',audio:true,knobs:[]},
  gBus:{name:'G Bus Compressor',group:'Dynamics',audio:true,knobs:[]},
  limiter:{name:'Limiter',group:'Dynamics',audio:true,knobs:[]},
  el8:{name:'EL8 Dynamics',group:'Dynamics',audio:true,knobs:[]},
  eqp1a:{name:'Passive EQP-1A',group:'Equalizers',audio:true,knobs:[]},
  crystal:{name:'Crystal',group:'Delays',audio:true,knobs:[]},
  delay:{name:'Delay',group:'Delays',audio:true,knobs:['timeMs','feedback','wetMix','age','bandwidthHz']},
  filter:{name:'Filter',group:'Filters',audio:true,knobs:['cutoffHz','resonance','inputGainDb']},
  harmonicBand:{name:'Band',group:'Filters',audio:true,knobs:[]},
  phaseDispersion:{name:'Phase Dispersion',group:'Filters',audio:true,knobs:['dispersionAmount','pinch']},
  sampler:{name:'Sampler',group:'Samplers',audio:true,sampler:true,knobs:['sampleGain','tune','velocityAmount']},
  tinySampler:{name:'Tiny Sampler',group:'Samplers',audio:true,sampler:true,knobs:['sampleGain']},
  textModulator:{name:'Text Modulator',group:'Modulation Utilities',knobs:['glide','chaos']},
  imageScanner:{name:'Image Scanner',group:'Modulation Utilities',audio:true,knobs:['imageRateX','imageRateY','imageColorMix']},
  paperTrace:{name:'Trace',group:'Modulation Utilities',knobs:[]},
  wake:{name:'Wake',group:'Modulation Utilities',knobs:[]},
  invert:{name:'Invert',group:'Modulation Utilities',knobs:[]},
  midi:{name:'MIDI',group:'Triggers',knobs:[]},
  arpeggiator:{name:'Arpeggiator',group:'MIDI Effects',knobs:[]},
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
  scanner:{name:'Scanner',group:'Audio Utilities',audio:true,knobs:[]},
  altWarper:{name:'Alt Warper',group:'Audio Utilities',audio:true,knobs:['warpAmount','windowMs']},
  msSplit:{name:'MS Split',group:'Audio Utilities',audio:true,split:true,knobs:[]},
  lrSplit:{name:'LR Split',group:'Audio Utilities',audio:true,split:true,knobs:[]},
  bandSplit:{name:'Freq Band Split',group:'Audio Utilities',audio:true,split:true,knobs:[]},
  audioMixer:{name:'Audio Mixer',group:'Mixers',audio:true,mixer:true,knobs:[]},modMixer:{name:'Modulation Mixer',group:'Mixers',mixer:true,knobs:[]}
};
const modDragType='application/x-snapshot-modulator';
const audioInsertDragType='application/x-rigloom-audio-insert';
const midiInsertDragType='application/x-rigloom-midi-insert';
const portNames={audio:'Audio',midi:'MIDI',value:'Modulation',target:'Modulation Target',parameter:'Parameter Modulation',mapping:'Control Mapping',tap:'Audio Tap',gate:'Gate',reset:'Gate / Reset'};
let selectedMod=null,sourceKind='audio',modShelfOpen=false;
function hasAudioPorts(kind){return modKinds[kind]?.audio || shaperIds.includes(kind);}
function patchModuleSpec(kind){return builtinControlCatalog.patchModules?.[kind];}
function canInsertMod(kind){return hasAudioPorts(kind)&&!patchModuleSpec(kind)?.instrument&&!modKinds[kind].sampler&&!['osc','macroOscillator','operatorFm','imageScanner'].includes(kind);}
function acceptsParameterModulation(kind){return !!patchModuleSpec(kind)||!modKinds[kind].audio || modKinds[kind].sampler || ['osc','macroOscillator','operatorFm','imageScanner','filter','phaseDispersion','delay','reverb','eq','saturator','altWarper'].includes(kind);}
function outputLabels(m){
  if(patchModuleSpec(m?.kind))return patchModuleSpec(m.kind).audio;
  if(m?.kind==='macroOscillator')return ['OUT','AUX'];
  if(m?.kind==='operatorFm')return ['AUDIO','VCO'];
  if(m?.kind==='msSplit')return ['Mid','Side'];
  if(m?.kind==='lrSplit')return ['Left','Right'];
  if(m?.kind!=='bandSplit')return [];
  const cuts=m.cuts??[250,2500];
  return Array.from({length:cuts.length+1},(_,i)=>i===0?'Below '+frequencyText(cuts[0]):i===cuts.length?'Above '+frequencyText(cuts[i-1]):frequencyText(cuts[i-1])+' – '+frequencyText(cuts[i]));
}
function selectableAudioOutputs(mod){
  const labels=outputLabels(mod);
  return mod?.kind==='loom'?labels.slice(0,1):labels;
}
function audioOutputName(id,port=0){
  const label=outputLabels(modById(id))[port];
  return nodeName(id)+(label?' · '+label:'');
}
function audioInputName(id,port=0){
  const m=modById(id),name=audioInputLabel(m,port);
  return nodeName(id)+(name?' · '+name:'');
}
const scannerInputNames=['Input 1','Input 2','Input 3','Input 4'];
function audioInputLabel(mod,port=0){
  return mod?.kind==='scanner'?scannerInputNames[port]:patchModuleSpec(mod?.kind)?.audioInputs?.[port];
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
    const source=item[key]??fallback,port=item[key+'Port']??0,selected=JSON.stringify([source,port]);
    for(const id of ids){
      const mod=modById(id),n=Math.max(1,selectableAudioOutputs(mod).length);
      for(let i=0;i<n;++i)choices.push([JSON.stringify([id,i]),audioOutputName(id,i)]);
      // A saved tap can still refer to a port that is no longer offered for new connections.
      if(id===source&&port>=n&&outputLabels(mod)[port])choices.push([selected,audioOutputName(id,port)]);
    }
    syncModOptions(select,choices);
    select.value=selected;
  };
}
function modById(id,p=state.patch){return p?.mods?.find(m=>m.id===id);}
function gateEdge(edge){return typeof edge==='string'?{from:edge,fromPort:0,toPort:0}:edge;}
function gateInputLabels(mod){return patchModuleSpec(mod?.kind)?.triggers??[];}
function hasGateConnection(mod,from,fromPort,toPort){
  return !!mod?.gates?.some(entry=>{
    const gate=gateEdge(entry);
    return gate.from===from&&(gate.fromPort??0)===fromPort&&(gate.toPort??0)===toPort;
  });
}
function triggerSource(m,p=state.patch){return m.gates?.map(edge=>gateEdge(edge).from).find(id=>modById(id,p)?.kind==='trigger');}
// Match MidiSource's persistent port IDs, independent of the row order.
const midiDefaults=['Pitch','Velocity','Modwheel','Pitchwheel'];
function midiValueOutputs(mod){
  return [...midiDefaults.entries(),...(mod.ccs??[]).map(cc=>[midiDefaults.length+cc,'CC '+cc])];
}
function sourcePortLabel(id,port=0,signal='values'){
  const mod=modById(id),label=patchModuleSpec(mod?.kind)?.[signal]?.[port]
    ??(mod?.kind==='midi'&&signal==='values'?midiValueOutputs(mod).find(([index])=>index===port)?.[1]:null)
    ??(mod?.kind==='operatorFm'&&signal==='values'?'ENV':null);
  return nodeName(id)+(label?' · '+label:'');
}
function modDefaults(kind){
  const m={kind,name:modKinds[kind].name,gates:[]};
  if(patchModuleSpec(kind))for(const spec of builtinControlCatalog[kind])
    m[spec.key]=spec.scale==='toggle'?!!spec.initial:spec.initial;
  if(shaperIds.includes(kind)){
    if(kind==='curve'||kind==='transfer')m.points=[{x:0,y:0,bend:0},{x:1,y:1,bend:0}];
  }else if(modKinds[kind].curve){
    const pairs=kind==='segments'?[[0,0],[.16,1],[.62,.55],[1,0]]:[[0,0],[.36,.3],[.62,1],[1,0]];
    m.points=pairs.map(([x,y])=>({x,y,bend:0}));m.loopStart=1;m.loopEnd=2;
  }
  if(modKinds[kind].audioTap)m.listen='IN';
  if(kind==='spectrumFollower')Object.assign(m,{lowHz:45,highHz:120,attack:10,release:160,mode:'level',floorDb:-48,ceilingDb:-12});
  if(kind==='random')Object.assign(m,{bipolar:false,slew:0,correlation:0,amount:1});
  if(kind==='textModulator')Object.assign(m,{text:'Rain, wind9.',glide:0,chaos:0,seed:1,algorithmVersion:1});
  if(kind==='trigger')Object.assign(m,{mode:'free',outputMode:'gate',unit:'beat',beats:1,rate:1});
  if(kind==='midi')m.ccs=[];
  if(kind==='bandSplit')m.cuts=[250,2500];
  if(kind==='osc')Object.assign(m,{oscWave:'triSaw',tune:0,fineTune:0,detune:4,pulseWidth:.42,sub:.22,warmth:.65,outputDb:-6});
  if(kind==='macroOscillator')Object.assign(m,{macroModel:8,macroMode:'gate',rootNote:60,macroTune:0,harmonics:.5,timbre:.5,morph:.5,
    macroLevel:1,macroDecay:.5,lpgColour:.5,pitchEnvelope:0,timbreEnvelope:0,morphEnvelope:0,outputDb:-6});
  if(kind==='operatorFm')Object.assign(m,{operatorBank:0,operatorVoice:0,operatorTune:0,brightness:0,feedbackOffset:0,
    rootNote:60,triggerVelocity:1,outputDb:0,muteMask:0});
  if(kind==='imageScanner')Object.assign(m,{imageRateX:1,imageRateY:.2,imageColorMix:.5,imageStep:8,
    imageBlend:'add',imageLoop:'wrap',imageStartX:0,imageStartY:0,imageHue:0,imageBipolar:true,imageOutputDb:-12});
  if(kind==='filter')Object.assign(m,{style:'ladder',mode:'lp',cutoffHz:1000,resonance:.2,inputGainDb:0,slope:24});
  if(kind==='phaseDispersion')Object.assign(m,{dispersionHz:3000,dispersionAmount:.5,pinch:.05});
  if(kind==='saturator')Object.assign(m,{driveDb:0,focus:0,wetMix:1,outputDb:0});
  if(kind==='scanner')Object.assign(m,{scan:0,scanInverted:false});
  if(kind==='altWarper')Object.assign(m,{warpMode:'bendPlus',warpAmount:.5,windowMs:10,
    points:[[0,0],[.35,.13],[.70,.80],[1,1]].map(([x,y])=>({x,y}))});
  if(kind==='eq')m.bands=[90,400,1600,6500].map((freqHz,i)=>({id:i+1,type:'bell',freqHz}));
  if(kind==='reverb')Object.assign(m,{preDelayMs:15,decaySec:1.8,bloom:.2,wetMix:.2,mixCurve:'equalPower',roomSize:.5,damping:.35,modDepth:.15});
  if(kind==='delay')Object.assign(m,{mode:'clean',timeBase:'sync',division:.5,timeMs:250,heads:1,feedback:.25,wetMix:.2,mixCurve:'equalPower',age:.25,bits:12,bandwidthHz:11000});
  return m;
}
function updateNodeTrace(host,m){
  const signature=JSON.stringify([m.kind,m.mode,m.outputMode,m.attack,m.decay,m.sustain,m.release,m.wave,m.index,m.phase,m.bipolar,m.order,m.stepDb,m.driveDb,m.slew,m.correlation,m.amount]);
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
  if(kind!=='midi'&&!spec.audio&&!spec.mixer&&!patchModuleSpec(kind))return modTrace(modDefaults(kind));
  const svg=document.createElementNS(svgNS,'svg');
  faceAttrs(svg,{viewBox:'0 0 106 32',class:'shelfPreview','aria-hidden':'true',fill:'none',
    stroke:'currentColor','stroke-width':1.8,'stroke-linecap':'round','stroke-linejoin':'round'});
  facePart(svg,'use',{href:'icons/module-previews.svg#'+kind,width:106,height:32});
  return svg;
}
function appendModShelf(parent,term){
  const groupAliases={Granular:'颗粒 粒子 冻结 Clouds Texture',Dynamics:'压缩 动态 频谱',Oscillators:'音频振荡器 振荡器 合成器 Analog Moog Bass Lead',Samplers:'采样器 音频播放',Filters:'滤波器 Moog Ladder Korg MS-20 Mutable Instruments Ripples Liquid',Saturation:'饱和 染色 Focus Drive',Equalizers:'均衡器 四段 参数 Passive Low',Reverbs:'混响 空间 Bloom Hall Room',Delays:'延迟 回声 Tape Clean Digital PCM',Triggers:'触发',Envelopes:'包络',LFO:'低频振荡器',Shaper:'整形 波形塑形',Mixers:'混音', 'Audio Utilities':'音频工具','Modulation Utilities':'调制工具 反转 相反'};
  const names={osc:'Pulse Width PWM 脉宽 脉冲宽度调制',macroOscillator:'Plaits Mutable Instruments Eurorack Macro Voice 宏振荡器 合成器',operatorFm:'DX7 FM Six Operator SysEx 调频 六算子',textModulator:'文字 文本',imageScanner:'Picture Photo Pixel Color Brightness PNG JPEG 图片 像素 扫描 颜色 明暗',scanner:'扫描 渐变 交叉淡化',altWarper:'Warp 相位变形 波形 重映射 PWM',phaseDispersion:'Disperser All-Pass Group Delay 相位扩散 群延迟',
    harmonicBand:'Harmonic Bandpass 谐波 带通',crystal:'Chamber Echo 晶体 反射',loom:'Waveguide Strings 耦合弦 扫弦',cistern:'Room Geometry 空间 水库',slide:'Lap Steel Guitar 滑棒 电钢弦',paperTrace:'Drawing Loop 手绘 循环',wake:'Grid Sequencer 赛道 音序器',strata:'Wavetable 波表'};
  groupAliases['MIDI Effects']='MIDI 效果器';
  names.midi='CC Pitch Velocity Gate Modwheel Pitchwheel MIDI Input 音高 力度 弯音 调制轮';
  names.arpeggiator='Arp Arpeggio Swing Chord 琶音 琶音器 和弦';
  Object.assign(names,{ott:'Xfer Multiband Upward Downward 多段 向上 向下',fet76:'1176 Urei FET',
    opto2a:'LA-2A LA2A Teletronix 光电',gBus:'SSL 4000 G VCA 总线',el8:'Distressor Empirical Labs Nuke',
    eqp1a:'Pultec Passive Tube EQ 被动均衡',limiter:'Limit Peak Ceiling Lookahead 限幅 限制器 峰值'});
  const matches=Object.entries(modKinds).filter(([key,s])=>(s.name+' '+s.group+' '+groupAliases[s.group]+' '+(names[key]??'')+' '+key+' Built-in Modules 内置组件').toLowerCase().includes(term));
  if(!matches.length)return;
  const area=el('details','','builtins');area.open=!!term||modShelfOpen;
  const summary=el('summary');summary.append(icon('chevron-right'),el('strong','Built-in Modules'),el('small',String(matches.length)));
  area.append(summary);area.ontoggle=()=>{if(!term&&area.isConnected)modShelfOpen=area.open;};
  for(const group of Object.keys(groupAliases)){
    const items=matches.filter(([,spec])=>spec.group===group);if(!items.length)continue;
    const grid=el('div','','modShelfGrid');area.append(el('h3',group),grid);
    for(const [kind,spec] of items){
      const b=el('button','','modTile');b.draggable=true;b.dataset.kind=kind;
      const midi=kind==='midi'||patchModuleSpec(kind)?.midiEffect;
      b.dataset.signal=hasAudioPorts(kind)?'audio':midi?'midi':group==='Triggers'?'gate':'mod';
      b.setAttribute('aria-label','Add '+spec.name);b.title='Double-click to add '+spec.name;
      b.append(moduleShelfPreview(kind,spec),el('span',spec.name));bindShelfActivation(b,()=>addMod(kind));
      b.ondragstart=e=>{
        e.dataTransfer.setData(modDragType,kind);
        if(canInsertMod(kind))e.dataTransfer.setData(audioInsertDragType,'1');
        if(patchModuleSpec(kind)?.midiEffect)e.dataTransfer.setData(midiInsertDragType,'1');
        e.dataTransfer.effectAllowed='copy';
      };
      b.ondragend=()=>{$('chain').classList.remove('dropActive');clearInsertion($('chain'));};grid.append(b);
    }
  }
  parent.append(area);
}
function openNodePosition({width,height},start={x:camera.x+24,y:camera.y+152},reserved=null){
  const nodes=[...$('chain').querySelectorAll('.graphWorld .patchNode')],gap=16;
  if(reserved)nodes.push(reserved);
  const columns=Math.max(1,Math.floor(($('chain').clientWidth/camera.scale-gap)/(width+gap)));
  const first=nodePlacement(start,width,height);
  for(let y=first.y;;){
    let nextY=y+height+gap;
    for(let col=0;col<columns;col++){
      const cell=nodePlacement({x:first.x+col*(width+gap),y},width,height);
      const hits=nodes.filter(n=>cell.x<n.offsetLeft+n.offsetWidth+gap&&cell.x+width+gap>n.offsetLeft&&
        cell.y<n.offsetTop+n.offsetHeight+gap&&cell.y+height+gap>n.offsetTop);
      if(!hits.length||y>=nodePositionLimit-height)return cell;
      nextY=Math.min(nextY,...hits.map(n=>n.offsetTop+n.offsetHeight+gap+gridStep));
    }
    y=nextY;
  }
}
function placeInstrument(pos,size){
  if(!mapRenderer||!$('chain').clientWidth||!builtinControlCatalog.instrumentHost||state.patch.mods?.some(m=>m.kind==='midi'))
    return {pos};
  const midi=mapRenderer.measureMod({...modDefaults('midi'),id:crypto.randomUUID()});
  const span=midi.width+48;
  if(!pos){
    const midiPosition=openNodePosition({width:span+size.width,height:Math.max(midi.height,size.height)},
      {x:camera.x+216,y:camera.y+152});
    return {midiPosition,pos:nodePlacement({x:midiPosition.x+span,y:midiPosition.y},size.width,size.height)};
  }
  // A dropped instrument stays under the drop point. Find free space upstream for its source.
  const midiPosition=openNodePosition(midi,{x:pos.x-span,y:pos.y},
    {offsetLeft:pos.x,offsetTop:pos.y,offsetWidth:size.width,offsetHeight:size.height});
  return {pos,midiPosition};
}
function revealInstrumentPair(id){
  if(!mapRenderer||view!=='map')return;
  const source=state.patch.midiLinks?.find(edge=>edge.to===id)?.from;
  const box=$('chain'),node=key=>box.querySelector('.patchNode[data-node="'+CSS.escape(key)+'"]');
  const midi=source&&node(source),instrument=node(id);
  if(!midi||!instrument)return;
  mapRenderer.viewport.capture();
  const fit=(origin,space,start,end)=>end-start+36>space?origin:bounded(origin,end-space+18,start-18);
  mapRenderer.viewport.fit({
    x:fit(camera.x,box.clientWidth/camera.scale,Math.min(midi.offsetLeft,instrument.offsetLeft),
      Math.max(midi.offsetLeft+midi.offsetWidth,instrument.offsetLeft+instrument.offsetWidth)),
    y:fit(camera.y,box.clientHeight/camera.scale,Math.min(midi.offsetTop,instrument.offsetTop),
      Math.max(midi.offsetTop+midi.offsetHeight,instrument.offsetTop+instrument.offsetHeight))
  });
}
async function addMod(kind,point,insertEdge=null){
  if(!Object.hasOwn(modKinds,kind))return;
  const id=crypto.randomUUID();mapRenderer?.viewport.capture();
  let createdMidi=false;
  await commit((p,edit)=>{
    const mods=p.mods??=[],mod={...modDefaults(kind),id};let pos=point;
    if(insertEdge){
      insertGraphEffect(p,id,kind,insertEdge);
      if(mapRenderer)pos=insertPosition($('chain').querySelector('.graphWorld'),insertEdge,
        {x:point.x-70,y:point.y-32},null,mapRenderer.measureMod(mod));
    }
    // The graph may have been closed while a previous edit was being saved.
    if(!pos&&(!mapRenderer||!$('chain').clientWidth))pos=nodePlacement({x:camera.x+24,y:camera.y+152});
    const instrument=patchModuleSpec(kind)?.instrument||['osc','macroOscillator','operatorFm'].includes(kind);
    const size=mapRenderer&&(!pos||instrument||modKinds[kind].sampler)?mapRenderer.measureMod(mod):null;
    if(instrument||kind==='sampler'||(kind==='tinySampler'&&builtinControlCatalog.instrumentHost)){
      const placement=placeInstrument(pos,size);
      pos=placement.pos;
      createdMidi=!!placement.midiPosition;
      edit.newInstrument={id,midiPosition:placement.midiPosition};
    }
    mods.push(mod);p.positions[id]=pos??openNodePosition(size);
    if(instrument)p.links.push({from:id,to:'OUT'});
  });
  if(!modById(id))return;
  selectNodes([id],id);renderPatch();await renderParams();$('library').classList.remove('open');
  if(view==='map'){
    $('chain').focus({preventScroll:true});
    $('chain').querySelector('.patchNode.selected')?.scrollIntoView({block:'nearest',inline:'nearest'});
    if(createdMidi)revealInstrumentPair(id);
  }
}
function graphEdges(){
  const p=state.patch,edges=[],outgoing=new Map(),incoming=new Map();
  const parallel=new Map();
  function parallelBend(type,from,to,source=0,target=0){
    const key=JSON.stringify([type,from,to,source,target]),i=parallel.get(key)??0;
    parallel.set(key,i+1);
    return (i%2?1:-1)*Math.ceil(i/2)*18;
  }
  for(const link of p.links){
    const out=outgoing.get(link.from)??0,into=incoming.get(link.to)??0;
    outgoing.set(link.from,out+1);incoming.set(link.to,into+1);
    // Fan parallel branches apart so their individual wires can be selected even on the same grid row.
    const rank=Math.max(out,into),bend=rank?(rank%2?-1:1)*Math.min(104,32*Math.ceil(rank/2)):0;
    edges.push({...link,bend,audioIndex:edges.length});
  }
  for(const link of p.midiLinks??[]){
    const bend=parallelBend('midi',link.from,link.to);
    edges.push({...link,type:'midi',out:'midi',input:'midi',bend});
  }
  for(const m of p.mods??[]){
    if(modKinds[m.kind]?.audioTap&&m.listen!=='')edges.push({from:m.listen??'IN',to:m.id,fromPort:m.listenPort,type:'listen',out:'audio',input:'tap'});
    const driver=patchModuleSpec(m.kind)?null:triggerSource(m,p);
    for(const entry of m.gates??[]){
      const {from,fromPort=0,toPort=0}=gateEdge(entry);
      const source=modById(from,p);
      if(!source||(driver&&from!==driver))continue;
      const sourceJack=patchModuleSpec(source.kind)?.gates.length>1?0:fromPort;
      const targetJack=gateInputLabels(m).length>1?0:toPort;
      const bend=parallelBend('gate',from,m.id,sourceJack,targetJack);
      edges.push({from,fromPort,toPort,to:m.id,type:'gate',out:'gate',input:'reset',bend});
    }
  }
  for(const r of p.modRoutes??[]){
    const kind=modById(r.to,p)?.kind,fixed=inputMapping(kind);
    const input=fixed&&!sharesModulationInput(kind)&&fixed.key!==r.key?'parameter':'target';
    const sourceJack=patchModuleSpec(modById(r.from,p)?.kind)?.values.length>1?0:r.fromPort??0;
    const bend=parallelBend('mod',r.from,r.to,sourceJack,input);
    edges.push({...r,type:'mod',out:'value',input,bend});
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
  for(const w of p.panelWidgets??[])if(w.kind==='modulationScope'&&w.source)edges.push({from:w.source,fromPort:w.sourcePort,to:analyzer,type:'scope',out:'value',input:'scope',channel:w.id});
  return edges;
}
function edgeKey(e){return JSON.stringify([e.from,e.to,e.type??'',e.key??'',e.channel??'',e.fromPort??0,e.toPort??0]);}
function removeGraphEdge(p,e){
  if(!e.type)p.links=p.links.filter(l=>edgeKey(l)!==edgeKey(e));
  else if(e.type==='midi')p.midiLinks=p.midiLinks.filter(l=>l.from!==e.from||l.to!==e.to||(l.fromPort??0)!==(e.fromPort??0));
  else if(e.type==='control'){
    const c=p.controls.find(c=>c.id===(e.controlId??e.channel));if(c)c.maps=c.maps.filter(m=>m.node!==e.to || m.key!==e.key);
  }
  else if(e.type==='analysis'){
    const m=p.analyzers?.find(m=>m.id===e.channel);if(m?.source===e.from)setAudioSource(m,'source','');
  }
  else if(e.type==='scope'){
    const w=panelItem(p,e.channel);if(w?.source===e.from)setAudioSource(w,'source','');
  }
  else if(e.type==='listen')setAudioSource(modById(e.to,p),'listen','');
  else if(e.type==='gate'){const m=modById(e.to,p);m.gates=m.gates.filter(entry=>{
    const {from,fromPort=0,toPort=0}=gateEdge(entry);
    return from!==e.from||fromPort!==(e.fromPort??0)||toPort!==(e.toPort??0);
  });}
  else p.modRoutes=p.modRoutes.filter(r=>edgeKey({...r,type:'mod'})!==edgeKey(e));
}
async function connectModPorts(from,to,out,input,fromPort,toPort=0){
  if(out==='audio'&&input==='tap')return commit(p=>{setAudioSource(modById(to,p),'listen',from,fromPort);});
  if(out==='gate'&&input==='reset')return commit(p=>{
    const m=modById(to,p),source=modById(from,p);
    if(!m||!source)return false;
    const clock=source.kind==='trigger';
    if(!patchModuleSpec(m.kind))m.gates=m.gates.filter(entry=>modById(gateEdge(entry).from,p)?.kind!=='trigger');
    if(!hasGateConnection(m,from,fromPort,toPort))m.gates.push(fromPort||toPort?{from,fromPort,toPort}:from);
    if(!clock && modKinds[m.kind].group==='LFO' && m.kind!=='random')m.phaseMode='reset';
  });
  throw Error('These ports use different signal types.');
}
function inputMapping(kind){
  if(kind==='gain')return {key:'amplitude',label:'Amplitude CV'};
  if(kind==='scanner')return {key:'scanCv',label:'Scan CV'};
  if(kind==='invert')return {key:'input',label:'Modulation Input'};
  if(kind==='modMixer')return {key:'mix',label:'Mixer Input'};
  if(shaperIds.includes(kind))return {key:'input',label:'Shaper Input'};
  return null;
}
function sharesModulationInput(kind){return kind==='gain'||kind==='scanner'||kind==='invert'||shaperIds.includes(kind);}
const powerParameter={key:'@enabled',name:'On/Off',automatable:true};
function defaultModDepth(to,key){return key===powerParameter.key||inputMapping(modById(to)?.kind)?.key===key?1:.25;}
function addModulationRoute(p,{from,to,key,label,fromPort=0}){
  let routes=p.modRoutes??=[];
  if(routes.some(r=>r.from===from&&r.to===to&&r.key===key&&(r.fromPort??0)===fromPort))return false;
  const fixed=inputMapping(modById(to,p)?.kind);
  if(fixed?.key===key&&(key==='input'||key==='scanCv'))routes=p.modRoutes=routes.filter(r=>r.to!==to||r.key!==key);
  routes.push({from,to,key,label,depth:defaultModDepth(to,key),...(fromPort?{fromPort}:{})});
}
function numberField(parent,name,read,min,max,change,defaultValue,unit='',readInput=decimalValue){
  const field=inputField(parent,unit?'':name,'number',currentText(read()));field.min=min;field.max=max;
  if(unit){
    field.setAttribute('aria-label',name);
    const suffix=el('span',unit);suffix.setAttribute('aria-hidden','true');
    field.parentElement.classList.add('unitField');field.parentElement.append(suffix);
  }
  liveField(field,()=>readInput(field),v=>change(v,field),()=>currentText(read()),name+' must be between '+min+' and '+max+'.',{value:read,defaultValue});
  return field;
}
function saveDepth(from,to,key,depth,field,fromPort=0){
  if(!from||!key||!Number.isFinite(depth)||Math.abs(depth)>1)throw Error('Choose a source, a target parameter and a depth between −100% and +100%.');
  return editInspector(p=>{
    const old=p.modRoutes?.find(r=>r.from===from&&r.to===to&&r.key===key&&(r.fromPort??0)===fromPort);
    if(!old||old.depth===depth)return false;old.depth=depth;
  },{field});
}
function showModWire(box,edge){
  const card=el('div','','configCard');box.append(card);
  const titles={listen:'Audio Tap',gate:'Gate Trigger',mod:'Parameter Modulation'};
  card.append(el('h3',titles[edge.type]),el('p',ioWireName(edge)));
  if(edge.type==='mod'){
    card.append(el('p',edge.label||edge.key,'meta'));
    const route=()=>state.patch.modRoutes.find(r=>r.from===edge.from&&r.to===edge.to&&r.key===edge.key&&(r.fromPort??0)===(edge.fromPort??0));
    numberField(card,'Depth (%)',()=>100*(route()?.depth??edge.depth),-100,100,
      (v,field)=>saveDepth(edge.from,edge.to,edge.key,v/100,field,edge.fromPort),()=>100*defaultModDepth(edge.to,edge.key),'%',validNumber);
  }
  card.append(action('Disconnect',disconnect));
}
let builtinControlCatalog={};
function eqParameterKey(band,key){return 'band'+band+'.'+key;}
function builtinParameters(mod){
  return (builtinControlCatalog[mod.kind]??[]).flatMap(spec=>{
    if(mod.kind==='eq')return mod.bands.filter(b=>eqParameterVisible(b,spec.key)).map(b=>({
      ...spec,key:eqParameterKey(b.id,spec.key),name:'Band '+b.id+' '+spec.name,band:b.id,field:spec.key
    }));
    const items=spec.scale==='point'?mod.points:spec.scale==='cut'?mod.cuts:null;
    return items?items.map((_,i)=>({...spec,key:spec.key+(i+1),name:spec.name+' '+(i+1),element:i})):spec;
  });
}
function destinationParameters(id,modulation=false,parameterWatch){
  const mod=modById(id);
  if(mod){
    const params=builtinParameters(mod);
    return Promise.resolve([...(modulation&&!acceptsParameterModulation(mod.kind)?[]:params),powerParameter]);
  }
  return request('parameters',{index:state.chain.findIndex(s=>s.id===id),parameterWatch}).then(params=>[powerParameter,...params]);
}
function existingModEditor(parent,id){
  const card=el('div','','configCard');card.dataset.mapping='';parent.append(card);
  card.append(el('h3','Mappings'));
  const groups=new Map(),entries=new Map(),names=new Map();
  const parameterNames=list=>new Map(list.map(p=>[p.key,p.name]));
  const identity=({from,to,key,fromPort=0})=>JSON.stringify([from,to,key,fromPort]);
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
  function makeEntry(route){
    const {from,to,key,fromPort=0}=route;
    const row=el('div','','modBinding'),fixed=inputMapping(modById(to)?.kind)?.key===key;
    const parameter=action('',()=>{
      const bounds=parameter.getBoundingClientRect();
      return chooseMappedParameter(null,to,bounds.left,bounds.bottom,from,{key},
        newKey=>entries.get(identity({...route,key:newKey}))?.parameter,fromPort);
    });
    parameter.className='mappingParameter';parameter.disabled=!!fixed;
    if(!fixed)parameter.setAttribute('aria-haspopup','dialog');
    row.append(parameter);
    const read=()=>(state.patch.modRoutes??[]).find(r=>identity(r)===identity(route));
    const depth=numberField(row,'Depth (%)',()=>100*(read()?.depth??0),-100,100,
      (v,input)=>saveDepth(from,to,key,v/100,input,fromPort),()=>100*defaultModDepth(to,key),'%',validNumber);
    row.append(button('Remove Modulation','trash-2',()=>editInspector(p=>removeGraphEdge(p,{...route,type:'mod'}))));
    return {row,parameter,depth};
  }
  function refresh(){
    const routes=(state.patch.modRoutes??[]).filter(r=>r.from===id||r.to===id);
    const active=new Set(routes.map(identity));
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
      const routeId=identity(route);
      let entry=entries.get(routeId);
      if(!entry){entry=makeEntry(route);entries.set(routeId,entry);}
      const next=group.rows.children[index];
      if(next!==entry.row)group.rows.insertBefore(entry.row,next??null);
      rowCounts.set(to,index+1);
      const name=displayName(route);
      entry.parameter.textContent=name;
      const source=sourcePortLabel(from,route.fromPort);
      entry.parameter.title=(entry.parameter.disabled?name:'Choose Target Parameter · '+name)+' · '+source;
      entry.parameter.setAttribute('aria-label',name+' · '+source);
      if(document.activeElement!==entry.depth)entry.depth.value=currentText(route.depth*100);
    }
    for(const [to,group] of groups)if(!rowCounts.has(to)){group.section.remove();groups.delete(to);}
  }
  refresh();return refresh;
}
function editMod(box,m){
  const head=el('div','','configCard modHead');box.append(head);
  const name=inputField(head,'Node Name','text',m.name);name.maxLength=64;
  head.append(button('Remove Component','trash-2',()=>deleteGraphNodes([m.id])));
  liveField(name,()=>name.value.trim()||null,v=>editInspector(p=>{
    const item=modById(m.id,p);if(item.name===v)return false;item.name=v;
  },{field:name}),()=>modById(m.id)?.name??'','Enter a node name.');
  const triggers=mapRenderer?.triggerSettings(m.id);
  if(triggers)box.append(triggers);
  const updateMappings=existingModEditor(box,m.id);
  const updateConnections=patchModuleSpec(m.kind)||m.kind==='operatorFm'||m.kind==='midi'?pluginConnections(box,m.id,true):null;
  refreshInspectorValues=()=>{
    updateMappings();
    updateConnections?.();
  };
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
