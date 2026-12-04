'use strict';

function createSpectrumBand(host,id,showCuts){
  host.classList.add('spectrumWave');
  const plot=el('div','','spectrumPlot');
  const svg=document.createElementNS(svgNS,'svg');
  faceAttrs(svg,{viewBox:'0 0 240 74',preserveAspectRatio:'none','aria-hidden':'true'});
  const trace=facePart(svg,'path',{class:'spectrumTrace'});
  const band=el('div','','spectrumSelection');
  const marker=role=>{
    const handle=el('div','','spectrumEdge');handle.dataset.edge=role;
    handle.title=role==='low'?'Drag Low frequency':'Drag High frequency';
    return handle;
  };
  const left=marker('low'),right=marker('high');
  const readouts=el('div','','spectrumReadouts');
  const lowLabel=el('span'),highLabel=el('span');
  readouts.hidden=true;readouts.setAttribute('aria-hidden','true');readouts.append(lowLabel,highLabel);
  band.title='Drag to move the frequency band';
  const axis=el('div','','spectrumAxis'),ticks=[20,100,1000,10000].map(hz=>{
    const tick=el('span',frequencyText(hz));axis.append(tick);return [hz,tick];
  });
  const output=el('div','','spectrumOutput'),bar=el('div','','spectrumMeter'),fill=el('i');
  const value=el('span','0.0 %');bar.append(fill);output.append(el('span','Output'),bar,value);
  plot.append(svg,band,left,right,readouts);host.append(plot,axis,output);
  let maxHz=20000,model,draft;
  const position=hz=>bounded(Math.log(hz/20)/Math.log(maxHz/20),0,1);
  function paint(){
    if(!model)return;
    const [lo,hi]=draft??[model.lowHz??45,model.highHz??120],a=100*position(lo),b=100*position(hi);
    band.style.left=left.style.left=a+'%';right.style.left=b+'%';band.style.width=(b-a)+'%';
    const span=(b-a)*plot.clientWidth/100;
    plot.classList.toggle('narrow',span<20);
    if(!readouts.hidden){
      showCuts(lo,hi);
      // Align the label by the same fraction of its own width to keep both ends inside the plot.
      for(const [label,name,hz,x] of [[lowLabel,'Low',lo,a],[highLabel,'High',hi,b]]){
        label.textContent=name+' '+frequencyText(hz);
        label.style.left=x+'%';label.style.transform='translateX(-'+x+'%)';
      }
      const width=readouts.clientWidth,lowWidth=lowLabel.offsetWidth;
      const lowEnd=(width-lowWidth)*a/100+lowWidth,highStart=(width-highLabel.offsetWidth)*b/100;
      readouts.classList.toggle('staggered',lowEnd+4>highStart);
    }
    for(const [hz,tick] of ticks){
      const x=100*position(hz);
      tick.hidden=hz>maxHz;tick.style.left=x+'%';tick.style.transform='translateX(-'+x+'%)';
    }
  }
  plot.onpointerdown=e=>{
    if(e.button!==0||!e.isPrimary||!model)return;
    const part=e.target.dataset.edge??(e.target===band?'band':null);
    if(!part)return;
    e.preventDefault();e.stopPropagation();
    const active=document.activeElement;
    if(active?.closest('.spectrumCuts')?.parentElement===host.parentElement)active.blur();
    const lo=bounded(model.lowHz??45,20,maxHz-.1),hi=bounded(model.highHz??120,lo+.1,maxHz);
    const width=plot.getBoundingClientRect().width,origin=e.clientX;
    readouts.hidden=false;paint();
    let sent=[lo,hi],busy=false;
    function write(pair){
      if(sent[0]===pair[0]&&sent[1]===pair[1])return;
      sent=pair;
      return editInspector(p=>{
        const m=modById(id,p);if(!m)return false;
        [m.lowHz,m.highHz]=pair;
      });
    }
    function preview(ev){
      if(!draft && ev.clientX===origin)return;
      const factor=Math.pow(maxHz/20,(ev.clientX-origin)/width);
      const shift=bounded(factor,20/lo,maxHz/hi);
      draft=part==='low'?[bounded(roundTenth(lo*factor),20,hi-.1),hi]:
        part==='high'?[lo,bounded(roundTenth(hi*factor),lo+.1,maxHz)]:
        [roundTenth(lo*shift),roundTenth(hi*shift)];
      draft[1]=Math.max(draft[1],roundTenth(draft[0]+.1));
      paint();
    }
    trackPointer(plot,e,ev=>{
      preview(ev);
      if(!busy&&draft){busy=true;act(async()=>{try{await write(draft);}finally{busy=false;}})();}
    },async ev=>{
      preview(ev);
      readouts.hidden=true;
      try{if(draft)await write(draft);}finally{draft=null;paint();}
    },()=>{readouts.hidden=true;draft=null;paint();},true);
  };
  return {
    update(m){model=m;paint();},
    showActivity(m,reading,rendered){
      if(reading.maxHz>20 && reading.maxHz!==maxHz){maxHz=reading.maxHz;paint();}
      const bins=rendered&&!m?.bypass?reading.spectrum:null;
      const line=bins?.map((v,i)=>(240*i/(bins.length-1)).toFixed(1)+' '+(74*(1-v)).toFixed(1)).join(' L');
      trace.setAttribute('d',line?'M0 74 L'+line+' L240 74 Z':'');
      const level=rendered?bounded(reading.value??0,0,1):0;
      fill.style.transform='scaleX('+level+')';value.textContent=currentText(level*100)+' %';
    }
  };
}
