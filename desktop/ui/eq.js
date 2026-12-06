'use strict';

const eqTypes=[['bell','Bell'],['lowShelf','Low Shelf'],['highShelf','High Shelf'],['hp','HP'],['lp','LP'],['passiveLow','Passive Low']];
function eqParameterVisible(b,key){
  if(!b)return false;
  const type=b.type??'bell';
  if(key==='freqHz')return true;
  if(key==='q')return type==='bell';
  if(key==='gainDb')return ['bell','lowShelf','highShelf'].includes(type);
  if(key==='slope')return type==='hp'||type==='lp';
  return type==='passiveLow'&&(key==='boostDb'||key==='attenDb');
}
function createEQPlot(host,current,activeBand,selectBand,edit){
  host.classList.add('eqPlot');
  host.title='Drag to adjust Freq and Gain, or Boost for Passive Low. Double-click empty space to add a Band or a point to remove it.';
  const svg=document.createElementNS(svgNS,'svg');
  faceAttrs(svg,{viewBox:'0 0 300 128',role:'group','aria-label':'EQ frequency response'});host.append(svg);
  const left=24,right=288,top=20,bottom=107;
  let maxHz=20000,plot,signature;
  const x=f=>left+(right-left)*Math.log(f/20)/Math.log(maxHz/20);
  const y=db=>bottom-(bottom-top)*(db+18)/36;
  const clipId='eq-'+crypto.randomUUID(),defs=facePart(svg,'defs',{}),mask=facePart(defs,'clipPath',{id:clipId});
  facePart(mask,'rect',{x:left,y:top,width:right-left,height:bottom-top});
  const grid=facePart(svg,'g',{}),clip=facePart(svg,'g',{'clip-path':'url(#'+clipId+')'});
  const total=facePart(clip,'path',{class:'filterTrace'}),part=facePart(clip,'path',{class:'eqSelected'});
  const title=facePart(svg,'text',{class:'eqBandLabel',x:left,y:11});
  facePart(svg,'text',{class:'eqTotalLabel',x:right,y:11,'text-anchor':'end'}).textContent='Total';
  const points=new Map();
  function axes(){
    grid.replaceChildren();
    facePart(grid,'text',{x:left-3,y:11,'text-anchor':'end'}).textContent='dB';
    for(const db of [-18,-9,0,9,18]){
      facePart(grid,'line',{x1:left,x2:right,y1:y(db),y2:y(db),class:db?'filterGrid':'filterReference'});
      if(db%18===0)facePart(grid,'text',{x:left-3,y:y(db)+3,'text-anchor':'end'}).textContent=db>0?'+'+db:String(db);
    }
    for(const f of [20,100,1000,10000]){
      if(f>maxHz)continue;
      facePart(grid,'line',{x1:x(f),x2:x(f),y1:top,y2:bottom,class:'filterGrid'});
      facePart(grid,'text',{x:x(f),y:123,'text-anchor':'middle'}).textContent=f===20?'20 Hz':f>=1000?f/1000+'k':String(f);
    }
  }
  axes();
  const gainKey=b=>eqParameterVisible(b,'gainDb')?'gainDb':b.type==='passiveLow'?'boostDb':null;
  function update(m){
    const selected=activeBand(m);
    title.textContent=selected?'Band '+selected.id:'';
    for(const [id,g] of points)if(!m.bands.some(b=>b.id===id)){g.remove();points.delete(id);}
    for(const b of m.bands){
      let g=points.get(b.id);
      if(!g){
        g=facePart(svg,'g',{class:'eqPoint','data-band':b.id,role:'button',tabindex:'0'});
        facePart(g,'circle',{r:6.8});facePart(g,'text',{'text-anchor':'middle',y:3}).textContent=b.id;
        points.set(b.id,g);
      }
      const key=gainKey(b),db=key?(b[key]??0):-3;
      faceAttrs(g,{transform:'translate('+x(Math.min(maxHz,b.freqHz??1000))+' '+y(db)+')','aria-pressed':b.id===selected?.id,
        'aria-label':'Band '+b.id+' · '+frequencyText(b.freqHz??1000)+(key?' · '+currentText(db)+' dB':'')});
    }
    if(!plot)return;
    const key=JSON.stringify([plot.shape,plot.maxHz,selected?.id,!!m.bypass]);
    if(key===signature)return;signature=key;
    const path=values=>values.map((db,i)=>(i?'L':'M')+x(plot.hz[i]).toFixed(2)+' '+y(m.bypass?0:db).toFixed(2)).join(' ');
    total.setAttribute('d',path(plot.total));
    part.setAttribute('d',selected?path(plot.bands[selected.id-1]??[]):'');
  }
  function location(e){
    const pt=new DOMPoint(e.clientX,e.clientY).matrixTransform(svg.getScreenCTM().inverse());
    return {freqHz:20*Math.pow(maxHz/20,bounded((pt.x-left)/(right-left),0,1)),db:bounded((bottom-pt.y)/(bottom-top)*36-18,-18,18)};
  }
  function move(id,freqHz,db){
    return edit(m=>{
      const b=m?.bands.find(b=>b.id===id);if(!b)return false;
      const key=gainKey(b),gain=key==='boostDb'?Math.max(0,db):db;
      if(b.freqHz===freqHz&&(!key||b[key]===gain))return false;
      b.freqHz=freqHz;if(key)b[key]=gain;
    },undefined,points.get(id));
  }
  function remove(id){
    return edit(m=>{
      if(!m?.bands.some(b=>b.id===id))return false;
      m.bands=m.bands.filter(b=>b.id!==id);
    });
  }
  svg.onpointerdown=e=>{
    if(!e.isPrimary||e.button!==0)return;
    e.stopPropagation();
    const point=e.target.closest('.eqPoint');if(!point)return;
    const id=Number(point.dataset.band);selectBand(id);point.focus({preventScroll:true});
    let dragged=false;
    const apply=ev=>{
      if(!dragged&&Math.hypot(ev.clientX-e.clientX,ev.clientY-e.clientY)<2)return;
      dragged=true;const at=location(ev);return move(id,at.freqHz,at.db);
    };
    trackPointer(point,e,ev=>act(apply)(ev),apply,()=>{},true);
  };
  svg.ondblclick=act(e=>{
    e.preventDefault();e.stopPropagation();
    const point=e.target.closest('.eqPoint');if(point)return remove(Number(point.dataset.band));
    const at=location(e);let id;
    return edit(m=>{
      if(!m||m.bands.length>=4)return false;
      id=[1,2,3,4].find(n=>!m.bands.some(b=>b.id===n));
      m.bands.push({id,type:'bell',freqHz:at.freqHz,gainDb:at.db});
    },()=>selectBand(id));
  });
  svg.onkeydown=act(e=>{
    const point=e.target.closest('.eqPoint');if(!point)return;
    const id=Number(point.dataset.band),b=current()?.bands.find(v=>v.id===id);if(!b)return;
    if(!['Enter',' ','Delete','Backspace','ArrowLeft','ArrowRight','ArrowUp','ArrowDown'].includes(e.key))return;
    e.preventDefault();e.stopPropagation();selectBand(id);
    if(e.key==='Delete'||e.key==='Backspace')return remove(id);
    if(!e.key.startsWith('Arrow'))return;
    const step=e.shiftKey?.1:1,pitch=e.key==='ArrowLeft'?-step:e.key==='ArrowRight'?step:0;
    const db=(b[gainKey(b)]??0)+(e.key==='ArrowUp'?step:e.key==='ArrowDown'?-step:0);
    return move(id,bounded((b.freqHz??1000)*Math.pow(2,pitch/12),20,maxHz),bounded(db,-18,18));
  });
  return {update,showActivity(m,reading){
    if(!m||!reading?.eqPlot)return;
    plot=reading.eqPlot;if(maxHz!==plot.maxHz){maxHz=plot.maxHz;axes();}
    update(m);
  }};
}
