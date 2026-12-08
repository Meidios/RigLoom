'use strict';

function createScannerPanel(scope,initial,save,current){
  const count=modKinds[initial.kind].scannerInputs,columns=128;
  const body=el('div','','scannerBody');
  scope.replaceWith(body);body.append(scope);
  scope.className='scannerLanes';scope.setAttribute('role','group');scope.setAttribute('aria-label','Scanner audio inputs');
  const lanes=[];
  for(let input=count-1;input>=0;input--){
    const lane=el('div','','scannerLane'),label=el('span',String(input+1)),name=scannerInputNames[input];
    const hint=el('div','Not connected','scannerInputHint');
    lane.dataset.input=input;
    lane.setAttribute('role','group');label.title=name;
    const wave=facePart(lane,'svg',{viewBox:'0 0 128 24',preserveAspectRatio:'none',role:'img','aria-label':name+' waveform'});
    faceLine(wave,0,12,128,12,'scannerAxis');
    const peaks=facePart(wave,'path',{class:'scannerPeaks'}),line=facePart(wave,'path',{class:'scannerTrace'});
    hint.hidden=true;hint.setAttribute('aria-hidden','true');
    lane.prepend(label);lane.append(hint);
    scope.append(lane);lanes[input]={lane,name,hint,peaks,line,history:[]};
  }

  const readout=el('input','','scannerReadout');
  readout.type='number';readout.min=0;readout.max=100;readout.step='any';readout.setAttribute('aria-label','Manual scan position');
  const entry=el('label','','modValue scannerValue');
  entry.append(readout,el('span','%'));
  liveField(readout,()=>validNumber(readout),v=>save('scan',v/100,readout,true),
    ()=>currentText(100*(current()?.scan??0)),'Scan must be between 0 and 100%.',{defaultValue:0});
  const polarity=el('div','','scannerPolarity');
  polarity.setAttribute('role','group');polarity.setAttribute('aria-label','Scan CV polarity');
  const switches=[false,true].map(inverted=>{
    const button=el('button',inverted?'−':'+');button.type='button';
    button.title=inverted?'Invert Scan CV':'Use original Scan CV';
    button.setAttribute('aria-label',button.title);button.dataset.param='scanInverted';
    button.onclick=act(()=>save('scanInverted',inverted,button));
    polarity.append(button);return button;
  });

  let pending=0,lastLive=-Infinity,livePosition=0,connectedInputs=0,cvConnected=false,links;
  const fader=makeSurfaceFace({name:'Scan',type:'slider',orientation:'vertical',min:0,max:100,value:100*(initial.scan??0)},
    act(async percent=>{
      const position=bounded(percent/100,0,1),stop=Math.round(position*(count-1))/(count-1);
      const value=Math.abs(position-stop)<=.005?stop:position;
      ++pending;
      displayManual(value);
      try{await save('scan',value,input,true);}finally{--pending;update(current()??initial);}
    }));
  fader.element.classList.add('scannerFader');
  const input=fader.element.querySelector('input');input.dataset.param='scan';
  body.append(fader.element,polarity,entry);

  function displayManual(value){
    fader.display(value*100);
    if(document.activeElement!==readout)readout.value=currentText(value*100);
  }
  function showPosition(model,now){
    const position=model?.bypass?0:now-lastLive<=160?livePosition:(model?.scan??0);
    const channel=position*(count-1);
    lanes.forEach(({lane,name,hint},index)=>{
      const active=Math.abs(index-channel)<1-1e-6;
      const missing=active&&!(connectedInputs&(1<<index)),flag=String(missing);
      if(lane.dataset.active!==String(active))lane.dataset.active=String(active);
      if(lane.dataset.missing!==flag){
        lane.dataset.missing=flag;hint.hidden=!missing;
        lane.setAttribute('aria-label',missing?name+' '+hint.textContent:name);
      }
    });
  }
  function draw(lane,trace){
    if(trace?.length){
      lane.history.push(...trace);
      lane.history=lane.history.slice(-2*columns);
    }else if(trace)return;
    else lane.history=[];
    const values=lane.history,offset=columns-values.length/2;
    let stroke='',ranges='';
    const y=value=>12-bounded(value,-1,1)*10;
    for(let i=0;i<values.length;i+=2){
      const x=offset+i/2,lo=y(values[i]),hi=y(values[i+1]);
      stroke+=(i?'L':'M')+x+' '+((lo+hi)*.5).toFixed(2);
      if(lo!==hi)ranges+='M'+x+' '+lo.toFixed(2)+'V'+hi.toFixed(2);
    }
    lane.line.setAttribute('d',stroke);lane.peaks.setAttribute('d',ranges);
  }
  function update(model){
    cvConnected=state.patch?.modRoutes?.some(r=>r.to===initial.id&&r.key==='scanCv')??false;
    if(model.bypass||(!cvConnected&&!sharinganRuntime))fader.meter(null);
    const nextLinks=state.patch?.links;
    if(links!==nextLinks){
      links=nextLinks;connectedInputs=0;
      for(const edge of links??[])if(edge.to===initial.id)connectedInputs|=1<<(edge.toPort??0);
    }
    if(!pending)displayManual(model.scan??0);
    switches.forEach((button,i)=>button.setAttribute('aria-pressed',String(!!model.scanInverted===(i===1))));
    showPosition(model,performance.now());
  }
  const refreshModulation=modulationHandle(fader.element,()=>'scanCv','Scan',(route,depth,mode)=>{
    const model=current()??initial;
    return lfoMappingRange(route,model.scanInverted?-depth:depth,mode,model.scan??0,t=>currentText(t*100)+'%');
  });
  return {update,modulationHandle:refreshModulation,disconnect:fader.disconnect,showActivity(model,reading,rendered,now){
    const data=reading.scanner;
    const display=model??current();
    // Standalone Sharingan can keep its cached patch across a wire-only edit.
    if(sharinganRuntime&&data?.connectedInputs!==undefined)connectedInputs=data.connectedInputs;
    if(rendered&&data){
      lastLive=now;livePosition=data.position;
      lanes.forEach((lane,i)=>draw(lane,data.inputs[i]));
    }else if(now-lastLive>160){
      lastLive=-Infinity;
      for(const lane of lanes)if(lane.history.length)draw(lane,null);
    }
    const modulated=sharinganRuntime?(data?.modulated??cvConnected):cvConnected;
    const value=now-lastLive<=160?livePosition:data?.manualPosition??display?.scan??0;
    const feedback=modulated?(data?.modulationRange??{low:value,high:value}):null;
    fader.meter(display?.bypass||!feedback?null:{...feedback,value});
    showPosition(display,now);
  }};
}
