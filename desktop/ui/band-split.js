'use strict';

function resizeBandCuts(existing,count){
  const cuts=existing.slice(0,count-1);
  if(cuts.length<count-1){
    // Keep existing boundaries unless a cut at the upper limit leaves no room.
    for(let i=cuts.length-1;i>=0;--i)cuts[i]=Math.min(cuts[i],20000-(count-2-i));
    const low=cuts.at(-1),missing=count-1-cuts.length;
    for(let i=1;i<=missing;++i)cuts.push(Math.min(20000-missing+i,Math.max(cuts.at(-1)+1,Math.round(low*Math.pow(20000/low,i/(missing+1))))));
  }
  return cuts;
}

// The same logarithmic axis is used for the plot, keyboard steps and numeric scrubbing.
const crossoverPosition=hz=>Math.log(hz/20)/Math.log(1000);
const crossoverHz=position=>roundTenth(20*Math.pow(1000,bounded(position,0,1)));

function createBandSplitPanel(toolbar,body,id,port){
  toolbar.className='bandToolbar';body.className='bandBody';
  const filter=el('span','Linkwitz–Riley','bandFilter'),slope=el('span','24 dB/oct','bandSlope');
  const count=el('select');count.dataset.param='bandCount';count.setAttribute('aria-label','Bands');count.title='Number of bands';
  for(let n=2;n<=16;++n)count.add(new Option(String(n),String(n)));
  function setCount(choose){
    return editInspector(p=>{
      const m=modById(id,p);if(!m)return false;
      const n=bounded(choose(m.cuts.length+1),2,16);
      if(n===m.cuts.length+1)return false;
      m.cuts=resizeBandCuts(m.cuts,n);
      p.links=p.links.filter(l=>l.from!==id||(l.fromPort??0)<n);
      for(const node of p.mods)if(node.listen===id&&node.listenPort>=n)setAudioSource(node,'listen','');
      for(const meter of p.analyzers??[])if(meter.source===id&&meter.sourcePort>=n)setAudioSource(meter,'source','');
    });
  }
  count.onchange=act(()=>{const n=Number(count.value);return setCount(()=>n);});
  bindOptionReset(count,modDefaults('bandSplit').cuts.length+1);
  const minus=button('Remove highest band','minus',()=>setCount(n=>n-1));
  const plus=button('Add band','plus',()=>setCount(n=>n+1));
  const countBox=el('span','','bandCountChoice');
  countBox.append(count,icon('chevron-right'));toolbar.append(filter,slope,minus,countBox,plus);

  const chart=el('div','','bandChart'),plot=el('div','','bandPlot'),outputs=el('div','','bandPorts');
  const editor=el('div','','bandEditor'),selector=el('select'),unit=el('span','Hz');
  selector.setAttribute('aria-label','Select crossover');
  chart.append(plot,outputs);editor.append(selector,unit);body.append(chart,editor);
  const bands=[],controls=[];
  let selected=0;
  function select(i){
    selected=i;selector.value=String(i);
    controls.forEach((c,k)=>{c.handle.classList.toggle('chosen',k===i);c.field.hidden=k!==i;});
  }
  selector.onchange=()=>select(Number(selector.value));

  function createCrossover(i){
    const label='Crossover '+(i+1);
    const handle=el('button','','bandHandle'),caption=el('span','','bandHz'),field=el('input');
    handle.type='button';handle.setAttribute('role','slider');handle.setAttribute('aria-label',label);
    handle.setAttribute('aria-orientation','horizontal');handle.append(caption);plot.append(handle);
    field.type='number';field.step='any';field.dataset.cut=i;field.setAttribute('aria-label',label+' (Hz)');
    editor.insertBefore(field,unit);
    selector.add(new Option(label,String(i)));
    const value=()=>modById(id)?.cuts[i];
    function limits(cuts){
      return [i?(Math.floor(cuts[i-1]*10)+1)/10:20,
        i+1<cuts.length?(Math.ceil(cuts[i+1]*10)-1)/10:20000];
    }
    function constrain(hz){
      const cuts=modById(id)?.cuts;
      if(!cuts||i>=cuts.length)return null;
      const [low,high]=limits(cuts);
      return low<=high?bounded(hz,low,high):null;
    }
    function write(hz){
      if(!Number.isFinite(hz))return;
      return editInspector(p=>{
        const cuts=modById(id,p)?.cuts;
        if(!cuts||i>=cuts.length||hz===cuts[i]||hz<20||hz>20000||
          hz<=(cuts[i-1]??0)||hz>=(cuts[i+1]??Infinity))return false;
        cuts[i]=hz;
      },{field});
    }
    const fromAxis=t=>constrain(crossoverHz(t));
    liveField(field,()=>decimalValue(field),write,()=>currentText(value()??20),
      'Crossover frequencies must stay between adjacent bands.',{
        range:()=>({min:0,max:1,value:crossoverPosition(value())}),convert:fromAxis,face:handle,
        defaultValue:()=>constrain(resizeBandCuts(modDefaults('bandSplit').cuts,modById(id).cuts.length+1)[i])
      });
    handle.onfocus=()=>select(i);
    handle.onpointerdown=e=>{
      if(e.button!==0||!e.isPrimary)return;
      e.preventDefault();e.stopPropagation();handle.focus({preventScroll:true});select(i);
      const start=crossoverPosition(value()),origin=e.clientX,width=plot.getBoundingClientRect().width;
      let last=value(),moved=false;
      function move(event){
        const delta=event.clientX-origin;
        if(!delta&&!moved)return;
        moved=true;
        const hz=fromAxis(dragStepValue(start,start+delta/width,0,1));
        if(hz!==null&&hz!==last){last=hz;act(()=>write(hz))();}
      }
      trackPointer(handle,e,move,move,()=>{});
    };
    handle.onkeydown=e=>{
      const steps={ArrowLeft:-1,ArrowDown:-1,ArrowRight:1,ArrowUp:1};
      let hz;
      if(Object.hasOwn(steps,e.key))hz=fromAxis(crossoverPosition(value())+steps[e.key]*(e.shiftKey ? .001 : .01));
      else if(e.key==='Home'||e.key==='End')hz=constrain(e.key==='Home'?20:20000);
      else return;
      e.preventDefault();e.stopPropagation();act(()=>write(hz))();
    };
    function refresh(cuts,x,next){
      const hz=cuts[i],[low,high]=limits(cuts),label=currentText(hz)+' Hz';
      field.min=low;field.max=high;
      if(document.activeElement!==field)field.value=currentText(hz);
      handle.style.left=x*100+'%';caption.textContent=label;
      handle.classList.toggle('atEnd',x>.91);
      handle.classList.toggle('crowded',next-x<.085);
      handle.setAttribute('aria-valuemin',low);handle.setAttribute('aria-valuemax',high);
      handle.setAttribute('aria-valuenow',hz);handle.setAttribute('aria-valuetext',label);
      handle.title=label;
    }
    return {handle,field,refresh};
  }

  function update(m){
    const n=m.cuts.length+1;
    count.value=String(n);minus.disabled=n===2;plus.disabled=n===16;
    while(controls.length>n-1){
      const c=controls.pop();c.handle.remove();c.field.remove();selector.remove(controls.length);
    }
    while(controls.length<n-1)controls.push(createCrossover(controls.length));
    select(Math.min(selected,n-2));
    while(bands.length>n){const b=bands.pop();b.zone.remove();b.output.remove();}
    const edges=[0,...m.cuts.map(crossoverPosition),1],labels=outputLabels(m);
    for(let i=0;i<n;++i){
      if(!bands[i]){
        const zone=el('div','','bandZone'),fill=el('span','','bandLevel'),legend=el('span','','bandLegend');
        zone.append(fill,legend);plot.append(zone);
        const output=el('div','','bandPort'),tag=el('span'),jack=port(id,'output','audio',String(i));
        output.append(tag,jack);outputs.append(output);bands.push({zone,fill,legend,output,tag,jack});
      }
      const {zone,legend,tag,jack}=bands[i],width=edges[i+1]-edges[i];
      zone.style.left=edges[i]*100+'%';zone.style.width=width*100+'%';
      const name=n===2?['L','H'][i]:n===3?['L','M','H'][i]:String(i+1);
      legend.textContent=tag.textContent=name;legend.hidden=width<.075;
      jack.dataset.label=zone.title='Band '+(i+1)+' · '+labels[i];
      if(i<n-1)controls[i].refresh(m.cuts,edges[i+1],edges[i+2]);
    }
  }
  let lastAudio=-Infinity,outputPeak=0;
  function showActivity(_mod,_reading,rendered,now,ports){
    if(rendered)lastAudio=now;
    else if(now-lastAudio<120)return outputPeak;
    outputPeak=0;
    bands.forEach(({fill},i)=>{
      const peak=rendered?(ports?.bandPeaks?.[i]??0):0;
      outputPeak=Math.max(outputPeak,peak);
      const height=peak>0?bounded(1+20*Math.log10(peak)/60,0,1):0;
      const transform='scaleY('+height.toFixed(3)+')';
      if(fill.style.transform!==transform)fill.style.transform=transform;
    });
    return outputPeak;
  }
  return {update,showActivity};
}
