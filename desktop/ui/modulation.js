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
  clouds:{name:'Clouds',group:'Granular',audio:true,knobs:[],legacy:true},
  typhoon:{name:'Typhoon',group:'Granular',audio:true,knobs:[],legacy:true},
  mesoTyphoon:{name:'MesoTyphoon',group:'Granular',audio:true,knobs:[],legacy:true},
  typhoonUnified:{name:'Typhoon',group:'Granular',audio:true,knobs:[],preview:'typhoon'},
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
  scanner:{name:'Scanner-4',group:'Audio Utilities',audio:true,scannerInputs:4,knobs:[]},
  scanner8:{name:'Scanner-8',group:'Audio Utilities',audio:true,scannerInputs:8,knobs:[],preview:'scanner'},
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
const scannerInputNames=Array.from({length:8},(_,i)=>'Input '+(i+1));
function audioInputLabel(mod,port=0){
  return modKinds[mod?.kind]?.scannerInputs>port?scannerInputNames[port]:patchModuleSpec(mod?.kind)?.audioInputs?.[port];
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
  if(modKinds[kind].scannerInputs)Object.assign(m,{scan:0,scanInverted:false});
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
  if(kind==='osc'||kind==='macroOscillator')svg.setAttribute('preserveAspectRatio','none');
  facePart(svg,'use',{href:'icons/module-previews.svg#'+(spec.preview??kind),width:106,height:32});
  return svg;
}
const modGroupAliases={Granular:'颗粒 粒子 冻结 Texture',Dynamics:'压缩 动态 频谱',Oscillators:'音频振荡器 振荡器 合成器 Analog Moog Bass Lead',Samplers:'采样器 音频播放',Filters:'滤波器 Moog Ladder Korg MS-20 Mutable Instruments Ripples Liquid',Saturation:'饱和 染色 Focus Drive',Equalizers:'均衡器 四段 参数 Passive Low',Reverbs:'混响 空间 Bloom Hall Room',Delays:'延迟 回声 Tape Clean Digital PCM',Triggers:'触发',Envelopes:'包络',LFO:'低频振荡器',Shaper:'整形 波形塑形',Mixers:'混音','Audio Utilities':'音频工具','Modulation Utilities':'调制工具 反转 相反','MIDI Effects':'MIDI 效果器'};
function matchingBuiltinModules(term){
  const names={osc:'Pulse Width PWM 脉宽 脉冲宽度调制',macroOscillator:'Plaits Mutable Instruments Eurorack Macro Voice 宏振荡器 合成器',operatorFm:'DX7 FM Six Operator SysEx 调频 六算子',textModulator:'文字 文本',imageScanner:'Picture Photo Pixel Color Brightness PNG JPEG 图片 像素 扫描 颜色 明暗',scanner:'扫描 渐变 交叉淡化',altWarper:'Warp 相位变形 波形 重映射 PWM',phaseDispersion:'Disperser All-Pass Group Delay 相位扩散 群延迟',
    harmonicBand:'Harmonic Bandpass 谐波 带通',crystal:'Chamber Echo 晶体 反射',loom:'Waveguide Strings 耦合弦 扫弦',cistern:'Room Geometry 空间 水库',slide:'Lap Steel Guitar 滑棒 电钢弦',paperTrace:'Drawing Loop 手绘 循环',wake:'Grid Sequencer 赛道 音序器',strata:'Wavetable 波表'};
  names.scanner8=names.scanner;
  names.midi='CC Pitch Velocity Gate Modwheel Pitchwheel MIDI Input 音高 力度 弯音 调制轮';
  names.arpeggiator='Arp Arpeggio Swing Chord 琶音 琶音器 和弦';
  Object.assign(names,{ott:'Xfer Multiband Upward Downward 多段 向上 向下',fet76:'1176 Urei FET',
    opto2a:'LA-2A LA2A Teletronix 光电',gBus:'SSL 4000 G VCA 总线',el8:'Distressor Empirical Labs Nuke',
    eqp1a:'Pultec Passive Tube EQ 被动均衡',limiter:'Limit Peak Ceiling Lookahead 限幅 限制器 峰值'});
  return Object.entries(modKinds).filter(([key,s])=>!s.legacy&&(s.name+' '+s.group+' '+modGroupAliases[s.group]+' '+(names[key]??'')+' '+key+' Built-in Modules 内置组件').toLowerCase().includes(term));
}
function builtinModuleTile(kind,spec,className,activate){
  const tile=el('button','',className);tile.type='button';tile.draggable=true;tile.dataset.kind=kind;
  const midi=kind==='midi'||patchModuleSpec(kind)?.midiEffect;
  tile.dataset.signal=hasAudioPorts(kind)?'audio':midi?'midi':spec.group==='Triggers'?'gate':'mod';
  tile.setAttribute('aria-label','Add '+spec.name);tile.title='Double-click to add '+spec.name;
  tile.append(moduleShelfPreview(kind,spec),el('span',spec.name));bindShelfActivation(tile,activate);
  tile.ondragstart=e=>{
    e.dataTransfer.setData(modDragType,kind);
    if(canInsertMod(kind))e.dataTransfer.setData(audioInsertDragType,'1');
    if(patchModuleSpec(kind)?.midiEffect)e.dataTransfer.setData(midiInsertDragType,'1');
    e.dataTransfer.effectAllowed='copy';
  };
  tile.ondragend=()=>{const canvas=$('chain');canvas.classList.remove('dropActive');clearInsertion(canvas);};
  return tile;
}
function appendModShelf(parent,term){
  const matches=matchingBuiltinModules(term);
  if(!matches.length)return;
  const area=el('details','','builtins');area.open=!!term||modShelfOpen;
  const summary=el('summary');summary.append(icon('chevron-right'),el('strong','Built-in Modules'),el('small',String(matches.length)));
  area.append(summary);area.ontoggle=()=>{if(!term&&area.isConnected)modShelfOpen=area.open;};
  for(const group of Object.keys(modGroupAliases)){
    const items=matches.filter(([,spec])=>spec.group===group);if(!items.length)continue;
    const grid=el('div','','modShelfGrid');area.append(el('h3',group),grid);
    for(const [kind,spec] of items)grid.append(builtinModuleTile(kind,spec,'modTile',()=>addMod(kind)));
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
  if(!Object.hasOwn(modKinds,kind)||modKinds[kind].legacy)return;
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
  const p=state.patch,edges=p.links.map((link,audioIndex)=>({...link,audioIndex}));
  for(const link of p.midiLinks??[])edges.push({...link,type:'midi',out:'midi',input:'midi'});
  for(const m of p.mods??[]){
    if(modKinds[m.kind]?.audioTap&&m.listen!=='')edges.push({from:m.listen??'IN',to:m.id,fromPort:m.listenPort,type:'listen',out:'audio',input:'tap'});
    const driver=patchModuleSpec(m.kind)?null:triggerSource(m,p);
    for(const entry of m.gates??[]){
      const {from,fromPort=0,toPort=0}=gateEdge(entry);
      const source=modById(from,p);
      if(!source||(driver&&from!==driver))continue;
      edges.push({from,fromPort,toPort,to:m.id,type:'gate',out:'gate',input:'reset'});
    }
  }
  for(const r of p.modRoutes??[]){
    const kind=modById(r.to,p)?.kind,fixed=inputMapping(kind);
    const input=fixed&&!sharesModulationInput(kind)&&fixed.key!==r.key?'parameter':'target';
    edges.push({...r,type:'mod',out:'value',input});
  }
  const controller=systemId('controller'),analyzer=systemId('analyzer');
  for(const c of p.controls)for(const m of c.maps)
    edges.push({from:controller,to:m.node,type:'control',out:'control',input:'mapping',controlId:c.id,channel:c.type==='vector'?vectorPortId(c,m.output,p):c.id,
      sourceName:c.type==='vector'?c.name+' · '+vectorChannels(c)[m.output]:c.name,key:m.key,label:m.label||m.key});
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
  if(modKinds[kind]?.scannerInputs)return {key:'scanCv',label:'Scan CV'};
  if(kind==='invert')return {key:'input',label:'Modulation Input'};
  if(kind==='modMixer')return {key:'mix',label:'Mixer Input'};
  if(shaperIds.includes(kind))return {key:'input',label:'Shaper Input'};
  return null;
}
function sharesModulationInput(kind){return kind==='gain'||!!modKinds[kind]?.scannerInputs||kind==='invert'||shaperIds.includes(kind);}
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
const modRouteIdentity=({from,to,key,fromPort=0})=>JSON.stringify([from,to,key,fromPort]);
const routeFromLfo=route=>modKinds[modById(route.from)?.kind]?.group==='LFO';
function effectiveRoutePolarity(route){
  const source=modById(route.from);
  return route.polarity??((source?.bipolar??source?.kind!=='random')?'bipolar':'unipolar');
}
const polarityName={bipolar:'Bipolar',unipolar:'Unipolar'};
const incomingModulation=new WeakMap();
function modRoutesTo(id){
  const routes=state.patch?.modRoutes;
  if(!routes?.length)return [];
  let targets=incomingModulation.get(routes);
  if(!targets){
    targets=new Map();incomingModulation.set(routes,targets);
    routes.forEach(({to},index)=>{
      if(!targets.has(to))targets.set(to,[]);
      targets.get(to).push(index);
    });
  }
  return targets.get(id)?.map(index=>routes[index])??[];
}
function editModRoute(route,settings,field,group=historyGroup()){
  const identity=modRouteIdentity(route);
  return queueGraphEdit(async session=>{
    const routes=state.patch.modRoutes??[],index=routes.findIndex(r=>modRouteIdentity(r)===identity);
    if(index<0)return;
    const current=routes[index],next=typeof settings==='function'?settings(current):settings;
    if(Object.entries(next).every(([key,value])=>(current[key]??null)===value))return;
    const updated=await request('editModRoute',{route,settings:next,historyGroup:group});
    if(state!==session)return;
    routes[index]=updated;
    if(sharinganRuntime){runtimeMirrors?.update();return;}
    modified();
    mapRenderer?.refreshModRoute(updated);
    refreshInspectorValues?.();
  },field);
}
function saveDepth(route,depth,field,group){
  if(!Number.isFinite(depth)||Math.abs(depth)>1)throw Error('Depth must be between −100% and +100%.');
  return editModRoute(route,{depth},field,group);
}
function routePolarityField(route){
  const field=el('select','','mappingPolarity');
  field.setAttribute('aria-label','Mapping Polarity · '+sourcePortLabel(route.from,route.fromPort));
  field.append(new Option('Follow Source',''),...Object.entries(polarityName).map(([value,label])=>new Option(label,value)));
  field.onchange=act(()=>editModRoute(route,{polarity:field.value||null}));
  field.update=current=>{
    field.value=current.polarity??'';
    field.title='Mapping Polarity · '+(current.polarity?polarityName[current.polarity]:'Follow Source ('+polarityName[effectiveRoutePolarity(current)]+')');
  };
  return field;
}
function lfoMappingRange(route,depth,polarity,base,format){
  const source=modById(route.from);
  if(!polarity||source.kind==='random')return '';
  const values=source.kind==='curves'&&source.points?.length?source.points.map(point=>point.y):[0,1];
  const ends=source.bypass?[0,0]:[Math.min(...values),Math.max(...values)].map(v=>(polarity==='bipolar'?2*v-1:v)*depth);
  return [Math.min(...ends),Math.max(...ends)].map(offset=>format(bounded(base+offset,0,1))).join(' – ');
}
function modulationHandle(face,key,label,renderRange){
  let update;
  return routes=>{
    if(!update&&routes.some(route=>route.key===key()))update=createModulationHandle(face,key,label,renderRange);
    update?.(routes);
  };
}
function createModulationHandle(face,key,label,renderRange){
  const handle=el('button','','modulationHandle'),glyph=icon('audio-waveform');
  const readout=el('output','','modulationDragReadout');
  handle.type='button';handle.hidden=readout.hidden=true;
  handle.setAttribute('role','slider');
  handle.setAttribute('aria-orientation','vertical');
  handle.setAttribute('aria-valuemin','-100');handle.setAttribute('aria-valuemax','100');
  readout.setAttribute('aria-hidden','true');
  handle.append(glyph);face.append(handle,readout);
  let routes=[],selected='',preview,usedPointer=false,gesture=0;
  const current=()=>routes.find(r=>modRouteIdentity(r)===selected)??routes[0];
  const depthText=depth=>currentText(depth*100)+'%';
  function display(){
    const route=current();
    handle.hidden=!route;
    if(!route)return;
    const source=sourcePortLabel(route.from,route.fromPort);
    const lfo=routeFromLfo(route),polarity=lfo?effectiveRoutePolarity(route):'';
    const depth=preview??route.depth;
    const range=renderRange?.(route,depth,polarity);
    const value=depthText(depth)+(polarity?' · '+polarityName[polarity]:'')+(range?' · '+range:'');
    const help='Drag up or down to adjust Depth.'+
      (lfo?' Alt+click to switch polarity.':'')+(routes.length>1?' Click to choose a source.':'');
    const name=label+' Modulation Depth · '+source;
    handle.dataset.polarity=polarity;
    paintIcon(glyph,polarity==='unipolar'?'unipolar':'audio-waveform');
    handle.setAttribute('aria-label',name);
    handle.setAttribute('aria-valuenow',currentText(depth*100));
    handle.setAttribute('aria-valuetext',value);
    handle.setAttribute('aria-description',help);
    handle.title=name+' · '+value+'\n'+help;
    readout.value=depthText(depth)+(range?' · '+range:'');
  }
  const flip=route=>{
    if(routeFromLfo(route))return editModRoute(route,current=>({
      polarity:effectiveRoutePolarity(current)==='bipolar'?'unipolar':'bipolar'
    }));
  };
  function chooseSource(){
    if(routes.length<2)return;
    const rect=handle.getBoundingClientRect();
    const labels=routes.map(r=>sourcePortLabel(r.from,r.fromPort));
    const items=routes.map((r,i)=>{
      const base=labels[i],duplicates=labels.filter(label=>label===base);
      const source=duplicates.length===1?base:base+' ('+labels.slice(0,i+1).filter(label=>label===base).length+')';
      return [source,depthText(r.depth),true,()=>{selected=modRouteIdentity(r);display();}];
    });
    const route=current();
    showCanvasMenu({clientX:rect.left,clientY:rect.bottom+4},handle,items,'Modulation Source','modulationSourceMenu');
    const options=[...graphMenu.querySelectorAll('button')];
    options.forEach((item,i)=>{
      item.setAttribute('role','menuitemradio');
      item.setAttribute('aria-checked',String(routes[i]===route));
    });
    options[routes.indexOf(route)]?.focus({preventScroll:true});
  }
  handle.onpointerdown=act(event=>{
    const route=current();
    if(!route||event.button!==0||event.ctrlKey||event.metaKey)return;
    event.stopPropagation();
    usedPointer=event.altKey;
    if(event.altKey){event.preventDefault();return flip(route);}
    const drag=++gesture,field={};
    const group=historyGroup(),startY=event.clientY,startDepth=route.depth;
    const zoom=face.offsetWidth?face.getBoundingClientRect().width/face.offsetWidth:1;
    let last=startDepth,write=Promise.resolve();
    function move(e){
      const pixels=(startY-e.clientY)/Math.max(.1,zoom);
      if(!usedPointer&&Math.abs(e.clientY-startY)<3)return;
      usedPointer=true;
      const next=bounded(startDepth+pixels*(event.shiftKey?.001:.01),-1,1);
      if(last===next)return;
      last=preview=next;readout.hidden=false;display();
      write=act(()=>saveDepth(route,next,field,group))();
    }
    const settle=async()=>{
      readout.hidden=true;
      await write;
      if(drag===gesture){preview=undefined;display();}
    };
    trackPointer(handle,event,move,up=>{move(up);return settle();},settle,true);
  });
  handle.onclick=e=>{
    if(!e.altKey&&(!usedPointer||e.detail===0))chooseSource();
  };
  handle.onkeydown=act(e=>{
    const route=current();
    if(!route)return;
    if(e.key==='Enter'&&e.altKey){e.preventDefault();return flip(route);}
    const step=e.shiftKey?.001:.01;
    const directions={ArrowUp:1,ArrowDown:-1,ArrowRight:1,ArrowLeft:-1};
    const endpoint={Home:-1,End:1}[e.key],direction=directions[e.key];
    if(!direction&&endpoint===undefined)return;
    e.preventDefault();
    return editModRoute(route,current=>({depth:endpoint??bounded(current.depth+direction*step,-1,1)}));
  });
  return incoming=>{
    routes=incoming.filter(route=>route.key===key());
    if(!routes.some(r=>modRouteIdentity(r)===selected))selected=routes.length?modRouteIdentity(routes[0]):'';
    display();
  };
}
function showModWire(box,edge){
  const card=el('div','','configCard');box.append(card);
  const titles={listen:'Audio Tap',gate:'Gate Trigger',mod:'Parameter Modulation'};
  card.append(el('h3',titles[edge.type]),el('p',ioWireName(edge)));
  if(edge.type==='mod'){
    card.append(el('p',edge.label||edge.key,'meta'));
    const identity=modRouteIdentity(edge),route=()=>state.patch.modRoutes.find(r=>modRouteIdentity(r)===identity)??edge;
    const depth=numberField(card,'Depth (%)',()=>100*route().depth,-100,100,
      (v,field)=>saveDepth(edge,v/100,field),()=>100*defaultModDepth(edge.to,edge.key),'%',validNumber);
    const polarity=routeFromLfo(edge)?routePolarityField(edge):null;
    if(polarity)card.append(polarity);
    refreshInspectorValues=()=>{
      const current=route();
      if(document.activeElement!==depth)depth.value=currentText(current.depth*100);
      polarity?.update(current);
    };
    refreshInspectorValues();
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
        newKey=>entries.get(modRouteIdentity({...route,key:newKey}))?.parameter,fromPort);
    });
    parameter.className='mappingParameter';parameter.disabled=!!fixed;
    if(!fixed)parameter.setAttribute('aria-haspopup','dialog');
    row.append(parameter);
    const routeId=modRouteIdentity(route),read=()=>(state.patch.modRoutes??[]).find(r=>modRouteIdentity(r)===routeId);
    const depth=numberField(row,'Depth (%)',()=>100*(read()?.depth??0),-100,100,
      (v,input)=>saveDepth(route,v/100,input),()=>100*defaultModDepth(to,key),'%',validNumber);
    const polarity=routeFromLfo(route)?routePolarityField(route):null;
    if(polarity)row.append(polarity);
    row.append(button('Remove Modulation','trash-2',()=>editInspector(p=>removeGraphEdge(p,{...route,type:'mod'}))));
    return {row,parameter,depth,polarity};
  }
  function refresh(){
    const routes=(state.patch.modRoutes??[]).filter(r=>r.from===id||r.to===id);
    const active=new Set(routes.map(modRouteIdentity));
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
      const routeId=modRouteIdentity(route);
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
      entry.polarity?.update(route);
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
