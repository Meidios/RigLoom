'use strict';

const analyzerTypes={
  peak:{name:'Stereo Peak Meter',unit:'dBFS',description:'L/R Sample Peak · dBFS'},
  monoPeak:{name:'Mono Peak Meter',unit:'dBFS',description:'Mono Sample Peak · (L + R) / 2 · dBFS'},
  loudness:{name:'Loudness Meter',unit:'LUFS',description:'Gated Integrated · Short-Term (3 s) · Momentary (400 ms)'},
  correlation:{name:'Stereo Correlation Meter',unit:'L/R · 300 ms',description:'Stereo Correlation · 300 ms',horizontalOnly:true},
  oscilloscope:{name:'Oscilloscope',unit:'L / R · 20 ms',description:'Stereo Waveform · 20 ms · Rising Zero Crossing',plot:true},
  spectrum:{name:'Spectrum',unit:'Hz · dBFS',description:'Stereo Peak Spectrum · 4096-point Hann FFT',plot:true}
};
const loudnessRows=[['m','M','Momentary'],['s','S','Short-Term'],['i','I','Integrated']];

function analysisPlot(kind){
  const scope=kind==='oscilloscope';
  const element=el('div','','analysisPlot');
  const svg=document.createElementNS(svgNS,'svg');
  svg.setAttribute('viewBox','0 0 1000 100');svg.setAttribute('preserveAspectRatio','none');
  element.append(svg);
  function path(style){
    const line=document.createElementNS(svgNS,'path');
    line.setAttribute('class',style);line.setAttribute('vector-effect','non-scaling-stroke');
    svg.append(line);return line;
  }
  const grid=path('plotGrid'),fill=scope?null:path('plotFill'),right=scope?path('plotRight'):null,left=path('plotLeft');
  const labels=[];
  let previousMax=0;
  function axes(maxHz){
    if(maxHz===previousMax)return;
    previousMax=maxHz;
    for(const label of labels)label.remove();
    labels.length=0;
    let lines='';
    function label(text,x,y){
      const span=el('span',text,'plotLabel');
      span.style.left=x+'%';span.style.top=y+'%';element.append(span);labels.push(span);
      return span;
    }
    if(scope){
      for(const y of [25,50,75])lines+='M0 '+y+'H1000';
      for(const x of [250,500,750])lines+='M'+x+' 0V100';
    }else{
      for(const db of [-30,-60]){
        const y=-db/90*100;lines+='M0 '+y+'H1000';label(String(db),1,y);
      }
      for(const hz of [100,1000,10000])if(hz<maxHz){
        const x=Math.log(hz/20)/Math.log(maxHz/20);
        lines+='M'+(x*1000)+' 0V100';
        const tick=label(frequencyText(hz),x*100,100);tick.classList.add('plotFrequency');
        tick.style.transform='translate(-'+(100*x)+'%,-100%)';
      }
    }
    grid.setAttribute('d',lines);
  }
  function trace(values){
    if(!values?.length)return '';
    return values.map((value,i)=>{
      const y=bounded(scope ? .5-.5*value : -value/90,0,1);
      return (i?'L':'M')+(1000*i/(values.length-1)).toFixed(1)+' '+(100*y).toFixed(2);
    }).join('');
  }
  function show(frame){
    axes(frame?.maxHz||20000);
    const d=trace(scope?frame?.left:frame?.bands);
    left.setAttribute('d',d);
    if(right)right.setAttribute('d',trace(frame?.right));
    if(fill)fill.setAttribute('d',d?d+'L1000 100H0Z':'');
  }
  show(null);
  return {element,show};
}

// Static thumbnails are separate from live panel readings.
function analyzerPreview(kind){
  if(kind==='correlation')return {correlation:.7};
  if(kind==='peak')return {l:-12,r:-7.5};
  if(kind==='monoPeak')return {mono:-9.3};
  if(kind==='loudness')return {m:-17.2,s:-19.8,i:-20.4};
  const sample=fn=>Array.from({length:96},(_,i)=>fn(i/95));
  if(kind==='oscilloscope'){
    const wave=(x,phase)=>Math.sin(x*Math.PI*6+phase)*.64+Math.sin(x*Math.PI*12+phase)*.15;
    return {left:sample(x=>wave(x,0)),right:sample(x=>wave(x,.65)*.65)};
  }
  return {bands:sample(x=>-83+55*Math.exp(-((x-.28)**2)/.019)+37*Math.exp(-((x-.59)**2)/.045)+5*Math.sin(90*x)),maxHz:20000};
}
function correlationFace(){
  const element=el('div','','correlationFace'),value=el('output'),rail=el('div','','correlationRail');
  value.setAttribute('aria-live','off');
  const bar=el('span','','correlationFill'),scale=el('div','','correlationScale');
  rail.append(bar);scale.append(el('span','−1'),el('span','0'),el('span','+1'));element.append(value,rail,scale);
  return {element,show(reading){
    const v=reading?.correlation,valid=Number.isFinite(v);
    const text=valid?currentText(v):'—';
    if(value.textContent!==text)value.textContent=text;
    value.setAttribute('aria-label','Stereo Correlation · '+text);
    rail.style.setProperty('--correlation-width',valid?Math.abs(v)*50+'%':'0%');
    rail.classList.toggle('negative',valid&&v<0);
  }};
}
