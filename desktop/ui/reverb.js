'use strict';

function createReverbPlot(host){
  host.classList.add('reverbPlot');
  const svg=document.createElementNS(svgNS,'svg');
  faceAttrs(svg,{viewBox:'0 0 280 85',role:'img','aria-label':'Early reflections and late reverb envelope'});
  host.append(svg);
  const x=t=>6+t*268,base=64,height=43;
  for(const t of [0,.5,1])facePart(svg,'path',{d:'M'+x(t)+' 16V64',class:'filterGrid'});
  facePart(svg,'path',{d:'M6 64H274',class:'filterReference'});
  const fill=facePart(svg,'path',{class:'filterArea'}),line=facePart(svg,'path',{class:'filterTrace'});
  const taps=Array.from({length:4},()=>facePart(svg,'line',{class:'reverbTap',y1:base}));
  facePart(svg,'text',{x:6,y:11,class:'reverbEarlyLabel'}).textContent='Early';
  facePart(svg,'text',{x:274,y:11,'text-anchor':'end',class:'reverbTailLabel'}).textContent='Tail';
  facePart(svg,'text',{x:6,y:80}).textContent='0 ms';
  const middle=facePart(svg,'text',{x:x(.5),y:80,'text-anchor':'middle'});
  const end=facePart(svg,'text',{x:274,y:80,'text-anchor':'end'});
  let signature='';
  return {showActivity(m,reading){
    const plot=reading?.reverbPlot;if(!m||!plot)return;
    const key=plot.shape.join(',')+String(!!m.bypass);if(key===signature)return;signature=key;
    const path=plot.curve.map((v,i)=>(i?'L':'M')+x(i/(plot.curve.length-1)).toFixed(2)+' '+(base-height*(m.bypass?0:Math.sqrt(v))).toFixed(2)).join(' ');
    line.setAttribute('d',path);fill.setAttribute('d',path+' V64 H6 Z');
    taps.forEach((tap,i)=>faceAttrs(tap,{x1:x(plot.taps[i]),x2:x(plot.taps[i]),y2:base-(m.bypass?0:height*(1-i*.19))}));
    middle.textContent=sampleTimeText(plot.endSec*.25);end.textContent=sampleTimeText(plot.endSec);
  }};
}
