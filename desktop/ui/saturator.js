'use strict';

function createSaturatorPlot(host){
  host.classList.add('saturatorPlot');
  const svg=document.createElementNS(svgNS,'svg');
  faceAttrs(svg,{viewBox:'0 0 280 94',role:'img','aria-label':'Focus · drive by frequency'});host.append(svg);
  const left=24,right=270,top=16,bottom=73;
  for(const db of [0,12,24]){
    const y=bottom-(bottom-top)*db/24;
    facePart(svg,'line',{x1:left,x2:right,y1:y,y2:y,class:db?'filterGrid':'filterReference'});
    facePart(svg,'text',{x:left-4,y:y+3,'text-anchor':'end'}).textContent=db;
  }
  facePart(svg,'text',{x:left,y:10}).textContent='Drive · dB';
  const label=facePart(svg,'text',{x:right,y:10,'text-anchor':'end',class:'satLabel'});
  const grid=facePart(svg,'g',{}),area=facePart(svg,'path',{class:'filterArea'}),line=facePart(svg,'path',{class:'filterTrace'});
  let lastKey='',lastHz;
  return {showActivity(m,reading){
    const p=reading?.saturatorPlot;if(!m||!p)return;
    const key=[p.focus,p.driveDb,p.maxHz,!!m.bypass].join('/');
    if(key===lastKey)return;lastKey=key;
    if(lastHz!==p.maxHz){
      lastHz=p.maxHz;grid.replaceChildren();
      for(const f of [20,100,1000,10000]){
        if(f>lastHz)continue;
        const x=left+(right-left)*Math.log(f/20)/Math.log(lastHz/20);
        facePart(grid,'line',{x1:x,x2:x,y1:top,y2:bottom,class:'filterGrid'});
        facePart(grid,'text',{x,y:89,'text-anchor':'middle'}).textContent=f===20?'20 Hz':f>=1000?f/1000+'k':String(f);
      }
    }
    label.textContent=p.focus===0?'Wide':p.focus<0?'Low Focus':'High Focus';
    const path=p.db.map((level,i)=>(i?'L':'M')+(left+(right-left)*i/(p.db.length-1)).toFixed(2)+' '+
      (bottom-(bottom-top)*(m.bypass?0:bounded(level/24,0,1))).toFixed(2)).join(' ');
    line.setAttribute('d',path);area.setAttribute('d',path+' V'+bottom+' H'+left+' Z');
  }};
}
