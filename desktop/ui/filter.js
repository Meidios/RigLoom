'use strict';

function createFilterPlot(host,current,write){
  host.classList.add('filterGraph');
  host.mappingKey=()=> 'cutoffHz';
  const svg=document.createElementNS(svgNS,'svg');
  faceAttrs(svg,{viewBox:'0 0 270 90',role:'slider',tabindex:0,'aria-label':'Cutoff','aria-valuemin':20,'aria-valuemax':20000});
  host.title='Drag horizontally for Cutoff and vertically for Resonance. Use the arrow keys to fine-tune.';host.append(svg);
  const left=34,right=263,top=8,bottom=68;
  const grid=facePart(svg,'g',{}),area=facePart(svg,'path',{class:'filterArea'}),trace=facePart(svg,'path',{class:'filterTrace'});
  const guide=facePart(svg,'line',{class:'filterGuide',y1:top,y2:bottom}),dot=facePart(svg,'circle',{class:'filterDot',r:3});
  let maxHz=20000,gridKey,curveKey;
  const fraction=hz=>bounded(Math.log(hz/20)/Math.log(maxHz/20),0,1);
  const x=t=>left+(right-left)*t;
  function draw(model,p){
    const key=[p.cutoff,p.resonance,p.gainDb,p.slope,p.mode,p.style,p.rate,!!model.bypass].join('/');
    if(key===curveKey)return;
    curveKey=key;maxHz=Math.max(20.001,p.maxHz);
    const floor=p.phase?-360*p.slope/12:-48,ceiling=p.phase?0:36;
    const y=value=>top+(bottom-top)*bounded((ceiling-value)/(ceiling-floor),0,1);
    const axes=[maxHz,floor,ceiling].join('/');
    if(axes!==gridKey){
      gridKey=axes;grid.replaceChildren();
      for(const v of p.phase?[0,floor/2,floor]:[24,0,-24,-48]){
        const at=y(v);
        facePart(grid,'line',{x1:left,x2:right,y1:at,y2:at,class:v===0?'filterReference':'filterGrid'});
        facePart(grid,'text',{x:left-4,y:at+3,'text-anchor':'end'}).textContent=v+(p.phase?'°':'');
      }
      for(const hz of [20,100,1000,10000]){
        if(hz>maxHz)continue;
        const at=x(fraction(hz));
        facePart(grid,'line',{x1:at,x2:at,y1:top,y2:bottom,class:'filterGrid'});
        facePart(grid,'text',{x:at,y:83,'text-anchor':'middle'}).textContent=hz>=1000?hz/1000+'k':String(hz);
      }
      facePart(grid,'text',{x:4,y:10}).textContent=p.phase?'°':'dB';
      facePart(grid,'text',{x:4,y:83}).textContent='Hz';
    }
    const center=fraction(p.cutoff),points=p.values.map((v,i)=>{
      const at=i===p.cutIndex?center:i/(p.values.length-1);
      return x(at).toFixed(2)+' '+y(model.bypass?0:v).toFixed(2);
    });
    const path='M'+points.join(' L');
    trace.setAttribute('d',path);area.setAttribute('d',path+' L'+right+' '+bottom+' H'+left+' Z');
    faceAttrs(guide,{x1:x(center),x2:x(center)});faceAttrs(dot,{cx:x(center),cy:y(model.bypass?0:p.values[p.cutIndex])});
    svg.setAttribute('aria-valuenow',roundTenth(p.cutoff));
    svg.setAttribute('aria-valuetext',frequencyText(p.cutoff)+' · Resonance '+currentText(100*p.resonance)+' %');
  }
  svg.onpointerdown=e=>{
    const m=current();if(!m||!e.isPrimary||e.button!==0)return;
    e.preventDefault();e.stopPropagation();svg.focus({preventScroll:true});
    const rect=svg.getBoundingClientRect(),initial=m.resonance??.2,origin=e.clientY;
    const apply=ev=>{
      const t=bounded(((ev.clientX-rect.left)/rect.width*270-left)/(right-left),0,1);
      return write(20*Math.pow(maxHz/20,t),bounded(initial+(origin-ev.clientY)/(rect.height*(bottom-top)/90),0,1));
    };
    act(apply)(e);
    trackPointer(svg,e,ev=>act(apply)(ev),apply,()=>{},true);
  };
  svg.onkeydown=act(async e=>{
    const m=current();if(!m||!['ArrowLeft','ArrowRight','ArrowUp','ArrowDown'].includes(e.key))return;
    e.preventDefault();e.stopPropagation();
    const hz=m.cutoffHz??1000,res=m.resonance??.2,step=e.shiftKey?.1:1;
    const pitch=e.key==='ArrowLeft'?-step:e.key==='ArrowRight'?step:0;
    const delta=e.key==='ArrowDown'?-.01*step:e.key==='ArrowUp'?.01*step:0;
    await write(bounded(hz*Math.pow(2,pitch/12),20,20000),bounded(res+delta,0,1));
  });
  return draw;
}
