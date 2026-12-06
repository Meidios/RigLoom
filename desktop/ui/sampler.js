'use strict';

function sampleRange(m){
  return {start:m.start??0,end:m.end??1,loopIn:m.loopIn??m.start??0,loopOut:m.loopOut??m.end??1};
}
function sampleTimeText(seconds){
  return seconds>=1?currentText(seconds)+' s':currentText(seconds*1000)+' ms';
}
function sampleMarkerLimits(m,key,r=sampleRange(m),gap=Math.min(1/(m.sample?.frames||1000000),r.end-r.start)){
  if(key==='start')return [0,r.end-gap];
  if(key==='end')return [r.start+gap,1];
  if(key==='loopIn')return [r.start,r.loopOut-gap];
  return [r.loopIn+gap,r.end];
}
function setSampleMarker(m,key,value){
  const r=sampleRange(m),gap=Math.min(1/(m.sample?.frames||1000000),r.end-r.start);
  const [low,high]=sampleMarkerLimits(m,key,r,gap);
  m[key]=bounded(value,low,high);
  if(key==='start'){
    m.loopIn=bounded(r.loopIn,m.start,r.end-gap);
    m.loopOut=bounded(r.loopOut,m.loopIn+gap,r.end);
  }else if(key==='end'){
    m.loopOut=bounded(r.loopOut,r.start+gap,m.end);
    m.loopIn=bounded(r.loopIn,r.start,m.loopOut-gap);
  }
}
function createSampleWave(host,editable,save){
  const plot=el('div','','samplePlot');
  const svg=document.createElementNS(svgNS,'svg');
  faceAttrs(svg,{viewBox:'0 0 256 72',preserveAspectRatio:'none','aria-hidden':'true'});
  facePart(svg,'path',{d:'M0 36 H256',class:'traceAxis'});
  const waveform=facePart(svg,'path',{class:'samplePeaks'});
  const selection=el('div','','sampleSelection'),loop=el('div','','sampleLoopBand');
  const fades=[el('div','','sampleFade'),el('div','','sampleFade')];
  const ruler=el('div','','sampleRuler'),readout=el('span','','sampleMarkerReadout');
  ruler.setAttribute('aria-hidden','true');readout.setAttribute('aria-hidden','true');readout.hidden=true;
  plot.append(selection,loop,...fades,svg);host.append(plot,ruler);
  const cursor=el('div','','sampleCursor');cursor.hidden=true;plot.append(cursor);
  plot.append(readout);
  let model,draft,lastId,activeKey;
  const handles=new Map();
  function region(layer,lo,hi,visible){
    layer.hidden=!visible;
    layer.style.left=100*lo+'%';layer.style.right=100*(1-hi)+'%';
  }
  function paint(){
    const bounds=sampleRange(draft??model);
    const loaded=editable&&!!model.sample,looping=loaded&&model.playback==='loop';
    region(selection,bounds.start,bounds.end,loaded);
    region(loop,bounds.loopIn,bounds.loopOut,looping);
    const fade=(bounds.loopOut-bounds.loopIn)*(model.loopCrossfade??0);
    const fading=looping&&model.loopStyle!=='pingpong'&&fade>0;
    region(fades[0],bounds.loopIn,bounds.loopIn+fade,fading);
    region(fades[1],bounds.loopOut-fade,bounds.loopOut,fading);
    readout.hidden=true;
    for(const [key,handle] of handles){
      handle.hidden=!model.sample||(key.startsWith('loop')&&model.playback!=='loop');
      const percent=bounds[key]*100;
      handle.style.left=percent+'%';
      const time=model.sample?.rate?sampleTimeText(bounds[key]*model.sample.frames/model.sample.rate)+' · ':'';
      const label=handle.getAttribute('aria-label'),value=time+currentText(percent)+' %';
      handle.title=label+' · '+value+'\nShift-drag to fine-tune · Alt + arrow key to move one frame';
      handle.setAttribute('aria-valuetext',value);
      const [min,max]=sampleMarkerLimits(draft??model,key);
      handle.setAttribute('aria-valuemin',String(roundTenth(min*100)));
      handle.setAttribute('aria-valuemax',String(roundTenth(max*100)));
      handle.setAttribute('aria-valuenow',String(roundTenth(percent)));
      if(activeKey===key&&!handle.hidden){
        readout.textContent=label+' · '+value;readout.hidden=false;
        readout.classList.toggle('atEnd',percent>50);
        readout.classList.toggle('loopReadout',key.startsWith('loop'));
      }
    }
  }
  async function commit(key,value,handle,snap=model.snapZero){
    const id=model.id,asset=model.sample?.id;
    if(!asset)return;
    const [low,high]=sampleMarkerLimits(model,key);
    value=bounded(value,low,high);
    if(snap)value=await request('snapSample',{asset,value,low,high});
    if(modById(id)?.sample?.id===asset)await save(key,value,handle);
  }
  if(editable)for(const [key,label] of [['start','Start'],['end','End'],['loopIn','Loop Start'],['loopOut','Loop End']]){
    const handle=el('button','','sampleMarker');handle.type='button';handle.dataset.marker=key;
    handle.setAttribute('role','slider');handle.setAttribute('aria-label',label);
    handles.set(key,handle);plot.append(handle);
    handle.onfocus=()=>{activeKey=key;paint();};
    handle.onblur=()=>{activeKey=null;paint();};
    handle.onkeydown=act(async e=>{
      if(!model.sample||!['ArrowLeft','ArrowRight','Home','End'].includes(e.key))return;
      e.preventDefault();e.stopPropagation();
      const value=sampleRange(model)[key],step=e.altKey?1/model.sample.frames:(e.shiftKey ? .01 : .001);
      await commit(key,e.key==='Home'?0:e.key==='End'?1:value+(e.key==='ArrowRight'?step:-step),handle,model.snapZero&&!e.altKey);
    });
    handle.onpointerdown=e=>{
      if(e.button!==0||!model.sample)return;
      e.preventDefault();e.stopPropagation();
      const asset=model.sample.id,width=plot.getBoundingClientRect().width,origin=e.clientX,initial=sampleRange(model)[key];
      let previous=origin,value=initial,moved=false;
      activeKey=key;paint();
      function preview(ev){
        const delta=ev.clientX-previous;previous=ev.clientX;
        if(delta)moved=true;
        draft={...model};setSampleMarker(draft,key,value+delta/width*(ev.shiftKey ? .1 : 1));value=draft[key];paint();
      }
      function clear(){draft=null;activeKey=null;paint();}
      trackPointer(handle,e,preview,async ev=>{
        preview(ev);
        try{if(moved&&model.sample?.id===asset)await commit(key,value,handle);}finally{clear();}
      },clear,true);
    };
  }
  function update(m){
    model=m;
    if(m.sample?.id!==lastId||!ruler.childElementCount){
      const s=m.sample;lastId=s?.id;
      const shape=sampleWavePath(s,256,72);
      waveform.classList.toggle('signed',!!shape);
      waveform.setAttribute('d',shape||samplePeakPath(s?.peaks,256,72));
      ruler.replaceChildren(...(editable?[0,.25,.5,.75,1]:[0,1]).map(t=>el('span',s?.rate?sampleTimeText(t*s.frames/s.rate):'')));
      ruler.hidden=!s?.rate;
    }
    paint();
  }
  function showActivity(m,reading,rendered){
    const pos=reading.position;
    cursor.hidden=!rendered||m?.bypass||!m?.sample||!(pos>=0&&pos<=1);
    if(!cursor.hidden)cursor.style.left=pos*100+'%';
  }
  return {update,showActivity};
}
