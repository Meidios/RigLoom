'use strict';

function createPhaseDispersionPlot(host,current,write){
  const {min,max,initial}=modNumbers.dispersionHz;
  const width=232,left=38,right=220,top=8,bottom=70;
  const span=Math.log(max/min);
  const x=hz=>left+(right-left)*bounded(Math.log(hz/min)/span,0,1);
  const pitch=hz=>{
    const note=Math.round(69+12*Math.log2(hz/440));
    return ['C','C♯','D','D♯','E','F','F♯','G','G♯','A','A♯','B'][note%12]+(Math.floor(note/12)-1);
  };
  host.classList.add('dispersionPlot');
  const header=el('div','','dispersionHeader'),scaleLabel=el('span','','dispersionScale');
  scaleLabel.title='Maximum group delay';
  header.append(el('span','Group Delay'),scaleLabel);
  const svg=facePart(host,'svg',{viewBox:`0 0 ${width} 89`,role:'slider',tabindex:0,
    'aria-label':'Frequency','aria-valuemin':min,'aria-valuemax':max});
  facePart(svg,'title',{}).textContent='Drag horizontally to adjust Frequency. Use the arrow keys to tune in semitones. Group delay uses a fixed logarithmic scale.';
  host.prepend(header);
  const grid=facePart(svg,'g',{'aria-hidden':'true'});
  const timeGrid=facePart(grid,'g',{class:'dispersionTimeAxis'});
  for(const [hz,label,anchor] of [[min,'20','start'],[100,'100','middle'],[1000,'1k','middle'],[max,'20k','end']]){
    facePart(grid,'line',{x1:x(hz),x2:x(hz),y1:top,y2:bottom});
    facePart(grid,'text',{x:x(hz),y:83,'text-anchor':anchor}).textContent=label;
  }
  const area=facePart(svg,'path',{class:'dispersionArea'}), trace=facePart(svg,'path',{class:'dispersionTrace'});
  const liveGuide=facePart(svg,'line',{class:'dispersionLiveGuide',y1:top,y2:bottom,visibility:'hidden'});
  const guide=facePart(svg,'line',{class:'dispersionGuide',y1:top,y2:bottom});
  const grip=facePart(svg,'rect',{class:'dispersionGrip',y:top-2,width:8,height:4,rx:2});
  const controls=el('div','','dispersionControls'),note=el('span','','dispersionNote');
  const footer=el('div','','dispersionFooter');
  footer.append(controls,note);host.append(footer);

  let previousPlot,curveKey,axisKey,displayed,frame=0,drag;
  const reducedMotion=matchMedia('(prefers-reduced-motion: reduce)');
  function setMarker(hz){
    const position=x(hz),name=pitch(hz);
    note.textContent=name;
    faceAttrs(guide,{x1:position,x2:position});
    grip.setAttribute('x',position-4);
    svg.setAttribute('aria-valuenow',roundTenth(hz));
    svg.setAttribute('aria-valuetext',frequencyText(hz)+' · '+name);
  }
  function update(model){
    setMarker(drag?.hz??model.dispersionHz??initial);
    const bypassed=!!model.bypass;
    const changed=bypassed!==host.classList.contains('dispersionBypassed');
    host.classList.toggle('dispersionBypassed',bypassed);
    if(changed&&previousPlot)draw(model,previousPlot,false);
  }
  function paint(points){
    displayed=points;
    const path='M'+points.map(([x,y])=>x.toFixed(2)+' '+y.toFixed(2)).join(' L');
    trace.setAttribute('d',path);
    area.setAttribute('d',path+' V'+bottom+' H'+left+' Z');
  }
  function moveCurve(points,immediate){
    cancelAnimationFrame(frame);
    frame=0;
    if(!displayed || immediate || reducedMotion.matches){paint(points);return;}
    const origin=displayed,start=performance.now();
    function tick(now){
      const progress=bounded((now-start)/64,0,1);
      const mix=progress*(2-progress);
      paint(progress===1?points:points.map(([x,y],i)=>{
        const [fromX,fromY]=origin[i];
        return [fromX+(x-fromX)*mix,fromY+(y-fromY)*mix];
      }));
      frame=progress===1?0:requestAnimationFrame(tick);
    }
    frame=requestAnimationFrame(tick);
  }
  function draw(model,p,frequencyModulated){
    previousPlot=p;
    const base=model.dispersionHz??initial;
    const live=frequencyModulated&&!model.bypass&&Math.abs(x(base)-x(p.frequency))>.35;
    faceAttrs(liveGuide,{x1:x(p.frequency),x2:x(p.frequency),visibility:live?'visible':'hidden'});
    if(live)svg.setAttribute('aria-description','Live: '+frequencyText(p.frequency));
    else svg.removeAttribute('aria-description');
    const key=[p.frequency,p.maxHz,p.pinch,p.stages,!!model.bypass].join('/');
    if(key===curveKey)return;
    curveKey=key;
    const y=ms=>bottom-(bottom-top)*bounded(Math.log1p(ms/p.delayFloorMs)/Math.log1p(p.delayCeilingMs/p.delayFloorMs),0,1);
    const axis=[p.delayFloorMs,p.delayCeilingMs].join('/');
    if(axis!==axisKey){
      axisKey=axis;timeGrid.replaceChildren();
      for(const [ms,label] of [[0,'0'],[1,'1 ms'],[100,'100 ms'],[p.delayCeilingMs,sampleTimeText(p.delayCeilingMs/1000)]]){
        const at=y(ms);
        facePart(timeGrid,'line',{x1:left,x2:right,y1:at,y2:at});
        facePart(timeGrid,'text',{x:left-4,y:at+3,'text-anchor':'end'}).textContent=label;
      }
    }
    scaleLabel.textContent='Peak '+sampleTimeText(model.bypass?0:p.peakMs/1000);
    const points=p.values.map((ms,i)=>{
      const px=i===p.centerIndex?x(p.frequency):left+(x(p.maxHz)-left)*i/(p.values.length-1);
      return [px,y(model.bypass?0:ms)];
    });
    moveCurve(points,!!model.bypass);
  }
  const setHz=hz=>write(bounded(hz,min,max),svg);
  svg.mappingKey=()=> 'dispersionHz';
  bindParameterReset(svg,()=>setHz(initial));
  svg.onpointerdown=e=>{
    if(!current()||!e.isPrimary||e.button!==0)return;
    e.preventDefault();e.stopPropagation();svg.focus({preventScroll:true});
    const box=svg.getBoundingClientRect(),gesture={};drag=gesture;
    const apply=ev=>{
      const t=((ev.clientX-box.left)/box.width*width-left)/(right-left);
      const hz=bounded(min*Math.exp(span*bounded(t,0,1)),min,max);
      gesture.hz=hz;setMarker(hz);
      return setHz(hz);
    };
    const clear=()=>{if(drag===gesture){drag=null;const model=current();if(model)update(model);}};
    const move=act(apply);
    move(e);
    trackPointer(svg,e,move,async ev=>{try{await apply(ev);}finally{clear();}},clear,true);
  };
  svg.onkeydown=act(e=>{
    const model=current();
    const direction={ArrowLeft:-1,ArrowDown:-1,ArrowRight:1,ArrowUp:1}[e.key];
    if(!model||!direction&&e.key!=='Home'&&e.key!=='End')return;
    e.preventDefault();e.stopPropagation();
    if(e.key==='Home')return setHz(min);
    if(e.key==='End')return setHz(max);
    return setHz((model.dispersionHz??initial)*Math.pow(2,direction*(e.shiftKey?.1:1)/12));
  });
  return {controls,update,draw,disconnect(){cancelAnimationFrame(frame);}};
}
