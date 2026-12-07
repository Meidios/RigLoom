'use strict';

const svgNS='http://www.w3.org/2000/svg';
const webPanelTheme=Object.fromEntries(['ink','card','pressed','muted','link','border','bg','edge','modRange','canvas','selection',
  'surfaceHighlight','surfaceTop','surfaceBase','surfaceBottom','surfaceShadow','surfaceWell','surfaceLabel'].map(k=>[k,'var(--'+k+')']));

function paintMix(a,b,fraction){
  if(!a.startsWith('#')||!b.startsWith('#'))return 'color-mix(in srgb,'+a+' '+(fraction*100)+'%,'+b+')';
  const channel=(s,i)=>parseInt(s.slice(i,i+2),16);
  return '#'+[1,3,5].map(i=>Math.round(channel(a,i)*fraction+channel(b,i)*(1-fraction)).toString(16).padStart(2,'0')).join('');
}
function surfacePaint(c={},t=webPanelTheme){
  const web=t===webPanelTheme,accent=web?'var(--controlAccent,var(--link))':c.color||t.activity||t.link;
  const darkDot=c.color&&[1,3,5].reduce((v,i,n)=>v+parseInt(c.color.slice(i,i+2),16)*[.299,.587,.114][n],0)>135;
  const outline=web?'var(--meterOutline,var(--canvas))':c.color?(darkDot?'#141416':'#F4F6F9'):t.canvas;
  const line=(stroke,width)=>({stroke,'stroke-width':width,'stroke-linecap':'round'});
  // CSS selects the finish per panel. The DAW renderer resolves the same choices from its palette.
  const finish=(name,dark,base)=>web?'var(--face'+name+','+base+')':t.surfaceBase?dark:base;
  const shade=finish('Shade',t.surfaceShadow,t.border),label=finish('Label',t.surfaceLabel,t.muted);
  const well={fill:finish('Well','url(#surfaceInset)',t.bg),stroke:finish('Lip','url(#surfaceLip)',t.border),'stroke-width':1.3};
  const ring={fill:'none',...line(shade,3)};
  const dial=c.type==='knob'||(c.type==='button'&&c.buttonMode!=='trigger');
  const capBody={fill:t.controlFill??finish('Cap','url(#surfaceCap)','url(#'+(dial?'dialFinish':'faderFinish')+')'),
    stroke:t.controlFill?t.border:c.type==='knob'?finish('DialEdge',t.surfaceBottom,t.muted):finish('Edge','url(#surfaceEdge)',t.muted),'stroke-width':1.1};
  const styles={
    scaleTick:line(label,.9),
    zeroTick:line(accent,1.8),capMark:line(accent,1.8),dialMark:line(accent,2.8),
    faderBed:line(shade,7),faderSlot:line(finish('Slot',t.surfaceWell,t.bg),4.5),faderFill:line(accent,3),
    capBody,capBevel:{...line(finish('Bevel',t.surfaceHighlight,t.muted),.8),opacity:t.controlFill?0:.6},padWell:well,switchWell:well,
    dialRim:{...well,fill:finish('Shade',t.surfaceShadow,t.bg),stroke:finish('DialLip',t.surfaceTop,t.border)},
    dialBed:ring,dialFill:{...ring,stroke:accent},modBand:{fill:'none',...line(t.modRange,3.2)},
    modDot:{fill:accent,stroke:outline,'stroke-width':1.15},padLamp:{fill:t.muted},switchLamp:{fill:t.muted},
    traceAxis:{fill:'none',stroke:t.edge,'stroke-width':1},traceFill:{fill:t.selection,stroke:'none'},
    traceLine:{fill:'none',stroke:t.activity??t.link,'stroke-width':1.7,'stroke-linejoin':'round'},
    tableFrame:{fill:'none',stroke:t.muted,opacity:.55,'stroke-width':.85}
  };
  return {styles,accent,t,relief:finish('Relief',1,0)};
}
const defaultPanelPaint=surfacePaint();
function faceAttrs(node,attributes){for(const [key,value] of Object.entries(attributes))node.setAttribute(key,value);}
function addSurfaceMaterials(svg,t=webPanelTheme){
  const defs=facePart(svg,'defs',{});
  const top=paintMix(t.ink,t.card,.32),mid=paintMix(t.ink,t.card,.1);
  const fader=facePart(defs,'linearGradient',{id:'faderFinish',x2:'0%',y2:'100%'});
  const dial=facePart(defs,'radialGradient',{id:'dialFinish',cx:'34%',cy:'23%',r:'88%'});
  for(const [gradient,stops] of [[fader,[[0,top],[.42,mid],[.56,mid],[1,t.pressed]]],[dial,[[0,top],[.72,mid],[1,t.pressed]]]])
    for(const [offset,color] of stops)facePart(gradient,'stop',{offset,'stop-color':color});
  if(t.surfaceBase){
    for(const [id,stops] of [
      ['surfaceCap',[[0,t.surfaceHighlight],[.43,t.surfaceTop],[1,t.surfaceBottom]]],
      ['surfaceEdge',[[0,t.surfaceHighlight],[.45,t.surfaceBase],[1,t.surfaceShadow]]],
      ['surfaceInset',[[0,t.surfaceShadow],[.55,t.surfaceWell],[1,t.surfaceBottom]]],
      ['surfaceLip',[[0,t.surfaceShadow],[.55,t.surfaceBottom],[1,t.surfaceHighlight]]]
    ]){
      const gradient=facePart(defs,'linearGradient',{id,x1:'0%',y1:'0%',x2:'80%',y2:'100%'});
      for(const [offset,color] of stops)facePart(gradient,'stop',{offset,'stop-color':color});
    }
  }
}
function roundTenth(value){return Math.sign(value)*Math.round(Math.abs(value)*10)/10;}
function frequencyReading(hz){
  return hz>1000?{text:String(roundTenth(hz/1000)),unit:'kHz'}:{text:String(roundTenth(hz)),unit:'Hz'};
}
function frequencyText(hz){
  const {text,unit}=frequencyReading(hz);return text+' '+unit;
}
function currentText(value){return roundTenth(value).toFixed(1);}
function facePart(parent,tag,attributes){
  const n=document.createElementNS(svgNS,tag);
  n.panelPaint=parent.panelPaint||defaultPanelPaint;
  faceAttrs(n,n.panelPaint.styles[attributes.class]||{});faceAttrs(n,attributes);
  parent.append(n);return n;
}
function faceLine(parent,x1,y1,x2,y2,cls){
  return facePart(parent,'line',{x1,y1,x2,y2,class:cls});
}
function raisedCap(parent,tag,geometry,rotated=false){
  const {t,relief}=parent.panelPaint;
  if(relief){
    const shadow=facePart(parent,'g',{opacity:relief,'pointer-events':'none'});
    for(const [x,y,color,width,opacity] of [[-1,-1,t.surfaceHighlight,1.9,.48],[1.4,2,t.surfaceShadow,3,.34],[1,1.5,t.surfaceShadow,1.4,.75]]){
      const transform='translate('+(rotated?y:x)+' '+(rotated?-x:y)+')';
      facePart(shadow,tag,{...geometry,transform,fill:color,stroke:color,'stroke-width':width,opacity});
    }
  }
  return facePart(parent,tag,{...geometry,class:'capBody'});
}
function scaleText(value,c){
  return (c.min<0&&c.max>0&&roundTenth(value)>0?'+':'')+currentText(value);
}
function faderTrack(vertical,w,h){
  const margin=vertical?Math.min(13,h*.18):Math.min(16,w*.15);
  return vertical?{x:Math.max(14,w/2-13),y:h-margin,length:h-2*margin}:{x:margin,y:h*.41,length:w-2*margin};
}
function meterTrack(svg,pathFor,pointFor){
  let group,band,dot,low,high;
  return reading=>{
    if(!reading){group?.remove();group=null;low=high=undefined;return;}
    if(!group){
      group=facePart(svg,'g',{class:'modIndicator'});
      band=facePart(group,'path',{class:'modBand'});dot=facePart(group,'circle',{class:'modDot',r:3.15});
    }
    if(reading.low!==low || reading.high!==high){
      low=reading.low;high=reading.high;band.setAttribute('d',pathFor(low,high));
    }
    const [x,y]=pointFor(reading.value);dot.setAttribute('cx',x);dot.setAttribute('cy',y);
  };
}
function drawFader(svg,c,w=112,h=78){
  const vertical=c.orientation==='vertical',bipolar=c.min<0&&c.max>0;
  const origin=bipolar?-c.min/(c.max-c.min):0;
  const track=faderTrack(vertical,w,h);
  const pos=t=>vertical?[track.x,track.y-track.length*t]:[track.x+track.length*t,track.y];
  const divisions=c.audioMeter?(c.max-c.min)/6:10,major=c.audioMeter?2:5;
  for(let i=0;i<=divisions;i++){
    const [x,y]=pos(i/divisions),length=i%major===0?7:3;
    if(vertical)faceLine(svg,x+11,y,x+11+length,y,'scaleTick');
    else if(h>42)faceLine(svg,x,y+12,x,y+12+length,'scaleTick');
  }
  if(bipolar){
    const [x,y]=pos(origin);
    if(vertical)faceLine(svg,x-14,y,x-8,y,'zeroTick');
    else faceLine(svg,x,Math.max(1,y-13),x,Math.max(3,y-8),'zeroTick');
  }
  const {relief,t}=svg.panelPaint;
  if(relief){
    const lip=faceLine(svg,...pos(0),...pos(1),'faderBed');
    faceAttrs(lip,{stroke:t.surfaceHighlight,transform:'translate(1 1)',opacity:relief});
  }
  faceLine(svg,...pos(0),...pos(1),'faderBed');
  faceLine(svg,...pos(0),...pos(1),'faderSlot');
  const start=pos(c.audioMeter?0:origin),fill=faceLine(svg,...start,...start,'faderFill');
  if(c.audioMeter)faceAttrs(fill,{class:'faderFill faderAudioLevel',visibility:'hidden'});
  const cap=facePart(svg,'g',{class:'faderCap'});
  raisedCap(cap,'rect',{x:-12,y:-5.5,width:24,height:11,rx:2.5},!vertical);
  faceLine(cap,-8,-3.3,8,-3.3,'capBevel');
  faceLine(cap,-8,0,8,0,'capMark');
  function paint(t){
    const [x,y]=pos(t);
    if(!c.audioMeter){fill.setAttribute('x2',x);fill.setAttribute('y2',y);}
    cap.setAttribute('transform','translate('+x+' '+y+')'+(vertical?'':' rotate(90)'));
  }
  const meterPoint=t=>{const [x,y]=pos(t);return vertical?[Math.max(4,x-13),y]:[x,Math.max(4,y-10)];};
  paint.meter=meterTrack(svg,(a,b)=>'M'+meterPoint(a).join(' ')+' L'+meterPoint(b).join(' '),meterPoint);
  if(c.audioMeter)paint.peak=amplitude=>{
    const level=amplitude>0?Math.max(0,Math.min(1,(20*Math.log10(amplitude)-c.min)/(c.max-c.min))):0;
    const [x,y]=pos(level);
    faceAttrs(fill,{x2:x,y2:y,visibility:level>0?'visible':'hidden'});
  };
  return paint;
}
function drawKnob(svg,c){
  const bipolar=c.min<0&&c.max>0,zero=bipolar?-c.min/(c.max-c.min):0;
  const cx=56,cy=42,r=23;
  const angle=t=>-135+270*t;
  const point=(a,rad)=>[cx+Math.sin(a*Math.PI/180)*rad,cy-Math.cos(a*Math.PI/180)*rad];
  const arc=(a,b,radius=r)=>{
    if(a===b)return '';
    return 'M'+point(a,radius).join(' ')+' A'+radius+' '+radius+' 0 '+(Math.abs(b-a)>180?1:0)+' '+(b>a?1:0)+' '+point(b,radius).join(' ');
  };
  for(let i=0;i<=8;i++){
    const a=angle(i/8);
    faceLine(svg,...point(a,27),...point(a,i%4===0?32:29),'scaleTick');
  }
  if(bipolar){
    const a=angle(zero);faceLine(svg,...point(a,25),...point(a,32),'zeroTick');
  }
  facePart(svg,'path',{d:arc(angle(0),angle(1)),class:'dialBed'});
  const fill=facePart(svg,'path',{class:'dialFill'});
  facePart(svg,'circle',{cx,cy,r:18.3,class:'dialRim'});
  // Keep the gap concentric. Only the cap fill carries directional light.
  facePart(svg,'circle',{cx,cy,r:15.6,class:'capBody'});
  const mark=faceLine(svg,cx,cy-7,cx,cy-14,'dialMark');
  function paint(t){
    const a=angle(t);
    fill.setAttribute('d',arc(angle(zero),a));
    mark.setAttribute('transform','rotate('+a+' '+cx+' '+cy+')');
  }
  paint.meter=meterTrack(svg,(a,b)=>arc(angle(a),angle(b),29),t=>point(angle(t),29));
  return paint;
}
function drawButton(svg,c,w=112,h=78){
  const {accent,t:theme,styles}=svg.panelPaint;
  const activeFill=!c.color&&theme.buttonActive;
  const lampColor=on=>on?(activeFill?theme.canvas:accent):c.color?paintMix(accent,theme.muted,.45):theme.muted;
  if(c.buttonMode==='trigger'){
    const width=w*.46,height=Math.max(13,h*.54),x=(w-width)/2,y=(h-height)/2;
    facePart(svg,'rect',{x,y,width,height,rx:7,class:'padWell'});
    const cap=facePart(svg,'g',{class:'padCap'});
    const pad=raisedCap(cap,'rect',{x:x+3,y:y-1,width:width-6,height:height-5,rx:5});
    faceLine(cap,x+9,y+1,x+width-9,y+1,'capBevel');
    const lamp=facePart(cap,'rect',{x:w/2-8,y:y+4,width:16,height:2.5,rx:1.25,class:'padLamp'});
    return t=>{
      const on=t===1;cap.setAttribute('transform','translate(0 '+(on?4:0)+')');svg.classList.toggle('engaged',on);
      faceAttrs(pad,on?{fill:activeFill||theme.pressed,stroke:activeFill||accent}:styles.capBody);lamp.setAttribute('fill',lampColor(on));
    };
  }
  const width=w*.55,height=Math.min(width*.48,h*.34),x=(w-width)/2,cy=h*.46,r=height/2;
  const well=facePart(svg,'rect',{x,y:cy-r,width,height,rx:r,class:'switchWell'});
  const thumb=facePart(svg,'g',{class:'switchThumb'});
  const cap=raisedCap(thumb,'circle',{cy,r:r*.76});
  const lamp=facePart(thumb,'circle',{cy,r:Math.min(2,r*.25),class:'switchLamp'});
  const off=x+r,on=x+width-r;
  const activeWellFill=theme.sectionPlate??(c.color?paintMix(accent,theme.bg,.18):theme.selection);
  return t=>{
    const engaged=t===1;thumb.setAttribute('transform','translate('+(engaged?on:off)+' 0)');svg.classList.toggle('engaged',engaged);
    faceAttrs(well,engaged?{stroke:accent,fill:activeWellFill}:styles.switchWell);
    if(activeFill)faceAttrs(cap,engaged?{fill:activeFill,stroke:activeFill}:styles.capBody);
    lamp.setAttribute('fill',lampColor(engaged));
  };
}

function basicShape(wave,p){
  if(wave==='triangle')return 1-Math.abs(2*p-1);
  if(wave==='saw')return p;
  if(wave==='square')return p<.5?1:0;
  return .5+.5*Math.sin(2*Math.PI*p);
}
function curveAt(points,x){
  let i=1;while(i<points.length-1&&points[i].x<x)i++;
  const a=points[i-1],b=points[i],bend=a.bend||0;
  const t=Math.min(1,Math.max(0,(x-a.x)/(b.x-a.x)));
  if(a.step && x<b.x)return a.y;
  const k=bend>0?t**(1+4*bend):bend<0?1-(1-t)**(1-4*bend):t;
  return a.y+(b.y-a.y)*k;
}
const shaperIds=['chebyshev','distortion','hardClip','quantizer','wavefolder','transfer','curve'];
function shaperResponse(m,x){
  const drive=10**((m.driveDb??0)/20);
  switch(m.kind){
    case 'chebyshev':{
      const order=m.order??1,k=Math.floor(order),angle=Math.acos(x);
      return Math.cos(k*angle)*(1-order+k)+Math.cos((k+1)*angle)*(order-k);
    }
    case 'distortion':return drive*x/(1+(drive-1)*Math.abs(x));
    case 'hardClip':return Math.max(-1,Math.min(1,x*drive));
    case 'quantizer':{
      const step=10**((m.stepDb??-60)/20);return Math.sign(x)*Math.min(1,Math.round(Math.abs(x)/step)*step);
    }
    case 'wavefolder':{
      const p=(drive*x+1)*.25;return 1-Math.abs(4*(p-Math.floor(p))-2);
    }
    case 'transfer':{
      if(m.inputRange==='clip')return curveAt(m.points,Math.min(1,Math.max(0,x*drive)));
      if(m.inputRange==='reflect')return (x<0?-1:1)*curveAt(m.points,Math.min(1,Math.abs(x)*drive));
      return 2*curveAt(m.points,.5+.5*Math.min(1,Math.max(-1,x*drive)))-1;
    }
    case 'curve':return 2*curveAt(m.points,(1+x)*.5)-1;
  }
}
// Algorithm v1 mirrors the native compiler. Hash normalized UTF-16 code units.
function textScore(text){
  const values=[],glyphs=[],rests=[];
  const segmenter=new Intl.Segmenter('und',{granularity:'grapheme'});
  for(const {segment} of segmenter.segment(text)){
    const glyph=segment.normalize('NFC');
    const stop=['.','。','\n','\r','\r\n'].includes(glyph);
    const rest=stop || /^[,，\p{White_Space}]$/u.test(glyph);
    let value=0;
    if(/^[0-9０-９]$/u.test(glyph))value=Number(glyph.normalize('NFKC'))/9;
    else if(!rest){
      let hash=2166136261;
      for(let i=0;i<glyph.length;i++)hash=Math.imul(hash^glyph.charCodeAt(i),16777619);
      hash=Math.imul(hash^(hash>>>16),0x85ebca6b);
      value=((hash^(hash>>>13))>>>0)/4294967295;
    }
    values.push(value);glyphs.push(segment);rests.push(rest);
    if(stop){values.push(0);glyphs.push(segment);rests.push(true);}
  }
  return {values,glyphs,rests};
}
// Keep the 32-bit mix, bit fields and interpolation in sync with TextPattern::stepAt.
function textChaosStep(base,rest,tick,chaos,seed=1){
  if(!chaos || rest)return {first:base,last:base,firstSpan:1};
  let bits=Math.trunc(base*4294967295)^tick^Math.imul(Math.floor(tick/4294967296),0x9e3779b9)^0xa511e9b3;
  bits^=Math.imul(seed^1,0x27d4eb2d);
  bits=Math.imul(bits^(bits>>>16),0x85ebca6b);
  bits=Math.imul(bits^(bits>>>13),0xc2b2ae35);
  bits^=bits>>>16;
  const first=base+chaos*((bits&2047)/2047-base);
  const split=Math.max(0,Math.min(1,(chaos-.5)*4-3*(bits>>>22)/1023));
  return {first,last:first+split*(((bits>>>11)&2047)/2047-first),firstSpan:1-.5*split};
}
function textCurvePath(values,glide,rests,chaos=0,start=0,seed=1){
  const count=values.length;
  if(!count)return 'M2 29 H104';
  const y=v=>(29-v*26).toFixed(2);
  const x=i=>(2+102*i/count).toFixed(2);
  const step=(index,tick)=>textChaosStep(values[index],rests?.[index],tick,chaos,seed);
  const points=['M2 '+y(step(count-1,start-1).last)];
  for(let i=0;i<count;++i){
    const {first,last,firstSpan}=step(i,start+i);
    points.push('L'+x(i+glide*firstSpan)+' '+y(first),'H'+x(i+firstSpan));
    if(firstSpan<1)points.push('L'+x(i+firstSpan+glide*(1-firstSpan))+' '+y(last),'H'+x(i+1));
  }
  return points.join(' ');
}
function traceAt(m,t){
  if(m.kind==='random'){
    const sequence=[.32,.84,.14,.53,.71,.23,.91,.45],feedback=m.correlation??0;
    const position=Math.min(t*sequence.length,sequence.length-.000001),index=Math.floor(position);
    let from=sequence[0],to=from;
    for(let i=1;i<=index;i++){
      from=to;const previous=feedback<0?1-from:from;
      to=sequence[i]+Math.abs(feedback)*(previous-sequence[i]);
    }
    const phase=m.slew?Math.min(1,(position-index)/m.slew):1;
    const value=from+(to-from)*phase*phase*(3-2*phase),amount=m.amount??1;
    return m.bipolar ? .5+(value-.5)*amount : value*amount;
  }
  if(m.kind==='invert')return 1-t;
  if(m.kind==='trigger')return m.mode==='envelope'?(t<.5?1:0):(t*3)%1<.5?1:0;
  if(shaperIds.includes(m.kind))return .5+.5*shaperResponse(m,t*2-1);
  if(m.points)return curveAt(m.points,t);
  const p=t===1?.999999:t;
  if(m.kind==='lfo')return basicShape(m.wave,p);
  if(m.kind==='wavetable'){
    const v=[basicShape('sine',p),basicShape('triangle',p),.65*basicShape('sine',p)+.35*basicShape('sine',(3*p)%1),.55*p+.45*basicShape('square',(2*p)%1)];
    const index=(m.index??0)*3,i=Math.min(2,Math.floor(index));return v[i]+(v[i+1]-v[i])*(index-i);
  }
  if(m.kind==='sh')return [.28,.71,.42,.42,.87,.14,.57,.33][Math.min(7,Math.floor(t*8))];
  if(m.kind==='spectrumFollower')return .12+.7*Math.exp(-9*Math.abs(t-.24))+.38*Math.exp(-11*Math.abs(t-.58))+.1*Math.abs(Math.sin(52*t))*(1-t);
  if(m.kind==='follower')return Math.min(1,.92*Math.exp(-6*Math.abs(t-.2))+.62*Math.exp(-8*Math.abs(t-.64)));
  const a=Math.max(4,m.attack??10),d=Math.max(4,m.decay??160),r=Math.max(4,m.release??200);
  const sus=m.kind==='ar'?1:m.sustain??.65,hold=Math.max(35,(a+d+r)*.35);
  const end=m.kind==='ad'?a+d:m.kind==='ar'?a+hold+r:a+d+hold+r,at=t*end;
  if(at<=a)return at/a;
  if(m.kind==='ad')return 1-(at-a)/d;
  if(m.kind==='adsr'&&at<a+d)return 1-(1-sus)*(at-a)/d;
  return sus*Math.min(1,(end-at)/r);
}
function samplePeakPath(peaks,width,height){
  if(!Array.isArray(peaks))return '';
  const count=Math.min(peaks.length,128),paths=[];
  for(let i=0;i<count;++i){
    const h=(height*.46)*Math.max(0,Math.min(1,Number(peaks[i])||0));
    paths.push('M'+(i+.5)*width/count+' '+(height/2-h)+'v'+(h*2));
  }
  return paths.join(' ');
}
function sampleWavePath(sample,width,height){
  const bins=sample?.extrema;
  if(!Array.isArray(bins)||bins.length<2)return '';
  const count=Math.floor(bins.length/2),top=[],bottom=[];
  for(let i=0;i<count;i++){
    const x=(i+.5)*width/count;
    const y=value=>height*(.5-.46*Math.max(-1,Math.min(1,value/127)));
    top.push(x+' '+y(bins[2*i+1]));bottom.push(x+' '+y(bins[2*i]));
  }
  return 'M'+top.join(' L')+' L'+bottom.reverse().join(' L')+' Z';
}
function modTrace(m,paint=defaultPanelPaint,phase=0){
  const svg=document.createElementNS(svgNS,'svg');svg.setAttribute('viewBox','0 0 106 32');
  svg.panelPaint=paint;svg.setAttribute('aria-hidden','true');svg.setAttribute('preserveAspectRatio','none');
  const at=t=>phase?((t===1?.999999:t)+phase)%1:t;
  facePart(svg,'path',{class:'traceAxis',d:m.kind==='textModulator'?'M2 29 H104':'M2 16 H104'});
  if(m.kind==='sampler'||m.kind==='tinySampler'){
    const ink=paint.t.activity??paint.t.wireAudio??paint.accent,shape=sampleWavePath(m.sample,106,32);
    facePart(svg,'path',{d:shape||samplePeakPath(m.sample?.peaks,106,32),fill:shape?ink:'none',stroke:ink,'stroke-width':.6});
    if(m.kind==='sampler'&&m.sample){
      for(const [key,fallback,loop] of [['start',0,false],['end',1,false],['loopIn',m.start??0,true],['loopOut',m.end??1,true]]){
        if(loop&&m.playback!=='loop')continue;
        const x=.5+105*(m[key]??fallback);
        facePart(svg,'path',{d:'M'+x+' '+(loop?19:0)+'v13',stroke:loop?(paint.t.wireMod??ink):ink,'stroke-width':1.3});
      }
    }
    return svg;
  }
  if(m.kind==='textModulator'){
    const score=m.textValues?{values:m.textValues,rests:m.textRests}:textScore(m.text??'');
    const path=textCurvePath(score.values,m.glide??0,score.rests,m.chaos,m.textCycleStart,m.seed);
    facePart(svg,'path',{class:'traceLine',d:path,fill:'none',stroke:paint.accent});
    return svg;
  }
  if(m.kind==='trigger'&&m.outputMode==='trigger'){
    const pulses=m.mode==='envelope'?[19]:[19,53,87];
    const path='M2 29 '+pulses.map(x=>'H'+x+' V3 V29').join(' ')+' H104';
    facePart(svg,'path',{class:'traceLine',d:path});
    return svg;
  }
  if(m.kind==='wavetable'){
    for(const index of [.38,.72,1]){
      const frame={...m,index},stack=Array.from({length:70},(_,i)=>{
        const t=i/69;return (4+t*97+index*2).toFixed(2)+' '+(24-index*5-traceAt(frame,at(t))*16).toFixed(2);
      });
      facePart(svg,'path',{class:'tableFrame',d:'M'+stack.join(' L')});
    }
  }
  const resolution=shaperIds.includes(m.kind)?384:96;
  const pts=Array.from({length:resolution+1},(_,i)=>{const t=i/resolution;return (2+t*102).toFixed(2)+' '+(29-traceAt(m,at(t))*26).toFixed(2);});
  facePart(svg,'path',{class:'traceFill',d:'M'+pts.join(' L')+' L104 30 H2 Z'});
  facePart(svg,'path',{class:'traceLine',d:'M'+pts.join(' L')});return svg;
}
