'use strict';

function operatorVoiceNames(bank){
  if(bank.voices)return bank.voices;
  // The engine validates the SysEx message and stores unpacked 155-byte voices.
  const bytes=atob(bank.data),names=[];
  for(let i=145;i<bytes.length;i+=155)names.push(bytes.slice(i,i+10).trim());
  return names;
}

function createOperatorPanel(scope,options,initial,port,save,current,choice){
  const {id}=initial,catalog=builtinControlCatalog.operatorCatalog;
  const banks=m=>[...catalog.factory,...(m.operatorBanks??[])];
  const voices=m=>operatorVoiceNames(banks(m)[Math.min(m.operatorBank??0,banks(m).length-1)]);
  const fileInput=el('input');fileInput.type='file';fileInput.accept='.syx';fileInput.hidden=true;
  const load=action('',()=>fileInput.click());
  fileInput.onchange=act(async()=>{
    const file=fileInput.files?.[0];
    fileInput.value='';
    if(!file)return;
    if(file.size===0 || file.size>catalog.maxSysexBytes)throw new Error('Choose a DX7 .syx file.');
    const bytes=new Uint8Array(await file.arrayBuffer());
    const added=await request('importOperatorBank',{filename:file.name,data:btoa(String.fromCharCode(...bytes))});
    if(!added?.length)return;
    await editInspector(p=>{
      const m=modById(id,p);if(!m)return false;
      const existing=m.operatorBanks??[];
      if(existing.length+added.length>catalog.customBankLimit)throw new Error('Remove an imported bank before adding more.');
      m.operatorBank=catalog.factory.length+existing.length;
      m.operatorVoice=0;
      m.operatorBanks=[...existing,...added];
    },{field:load});
  });
  load.append(icon('folder-open'));
  load.title='Load DX7 Bank (.syx)';
  load.setAttribute('aria-label',load.title);
  const bankSelect=choice(options,'operatorBank','Bank',m=>banks(m).map((b,i)=>[i,b.name]),0,Number);
  options.append(load);
  const voiceSelect=choice(options,'operatorVoice','Voice',m=>voices(m).map((name,i)=>[i,String(i+1).padStart(2,'0')+' · '+(name||'Untitled')]),0,Number);
  const browse=[-1,1].map(direction=>{
    const button=action('',()=>{
      const m=current();if(!m)return;
      const count=voices(m).length;
      return save('operatorVoice',(Math.min(m.operatorVoice??0,count-1)+direction+count)%count,button);
    });
    button.append(icon('chevron-right'));
    button.classList.toggle('previousVoice',direction<0);
    button.title=direction<0?'Previous Voice':'Next Voice';
    button.setAttribute('aria-label',button.title);
    options.append(button);
    return button;
  });
  options.append(fileInput);
  scope.before(options);
  scope.classList.add('macroMonitor','operatorMonitor');

  const header=el('div','','operatorMonitorHeader'),tabs=el('div','','operatorViews'),status=el('span','','operatorVoiceCount');
  tabs.setAttribute('role','group');tabs.setAttribute('aria-label','Operator display');
  const height=114;
  const graph=el('div','','operatorDiagram');
  const diagram=facePart(graph,'svg',{viewBox:'0 0 270 '+height,'aria-hidden':'true'});
  const envelope=facePart(scope,'svg',{class:'operatorEnvelope',viewBox:'0 0 270 '+height,role:'img',
    'aria-label':'Carrier envelope preview from 0 to 2 seconds with Note Off at 1 second, and a separate live envelope history'});
  const left=8,right=262,mid=(left+right)/2,top=19,bottom=65;
  for(const y of [top,(top+bottom)/2])faceLine(envelope,left,y,right,y,'graphGrid');
  faceLine(envelope,left,bottom,right,bottom,'graphAxis');
  faceLine(envelope,mid,17,mid,bottom,'operatorNoteOff');
  graphText(envelope,mid+6,14,'Note Off');
  for(const [x,label,anchor] of [[left,'0 s','start'],[mid,'1 s','middle'],[right,'2 s','end']])
    graphText(envelope,x,79,label,'graphLabel',anchor);
  const fill=facePart(envelope,'path',{class:'operatorEnvelopeFill'}),trace=modulePath(envelope,'operatorEnvelopeShape');
  faceLine(envelope,left,85,right,85,'graphDivider');
  graphText(envelope,left,103,'Live ENV','graphReading');
  faceLine(envelope,68,105,right,105,'graphGrid');
  const live=modulePath(envelope,'operatorEnvelopeLive');
  let showingEnvelope=false;
  const views=['Operators','Envelope'].map((label,i)=>action(label,()=>{
    showingEnvelope=!!i;refreshView();
  }));
  function refreshView(){
    graph.hidden=showingEnvelope;envelope.toggleAttribute('hidden',!showingEnvelope);
    views.forEach((button,i)=>button.setAttribute('aria-pressed',String(!!i===showingEnvelope)));
  }
  tabs.append(...views);header.append(tabs,status);scope.prepend(header,graph);
  refreshView();

  const ops=Array.from({length:6},(_,i)=>{
    const button=action(String(6-i),()=>{
      const m=current();if(m)return save('muteMask',(m.muteMask??0)^(1<<i),button);
    });
    graph.append(button);return button;
  });
  const audio=outputLabels(initial);
  const meters=[...audio,'ENV'].map((label,i)=>{
    const mod=label==='ENV',row=el('div','','macroLane'),track=el('div','','macroMeter');
    const fill=el('span','','macroMeterFill');
    row.dataset.signal=mod?'mod':'audio';
    track.setAttribute('role','meter');track.setAttribute('aria-label',label+' level');
    track.setAttribute('aria-valuemin',mod?'0':'-72');track.setAttribute('aria-valuemax',mod?'100':'0');
    track.append(fill);row.append(el('span',label),track);
    if(mod || i===0)row.append(port(id,'output',mod?'value':'audio',null,mod?[label]:audio));
    scope.append(row);
    return {track,fill,mod};
  });
  let algorithm=-1;
  function drawDiagram(index){
    if(index===algorithm)return;
    algorithm=index;diagram.replaceChildren();
    const flags=catalog.algorithms[index],buses=[[],[],[]],targets=flags.map(()=>[]);
    flags.forEach((flag,op)=>{
      for(const input of buses[(flag>>4)&3])targets[input].push(op);
      const out=flag&3;
      if(out)buses[out]=(flag&4)?[...buses[out],op]:[op];
    });
    const depth=flags.map(()=>0);
    for(let op=5;op>=0;--op)for(const target of targets[op])depth[op]=Math.max(depth[op],depth[target]+1);
    const deepest=Math.max(1,...depth),x=i=>22+45*i,y=i=>73-49*depth[i]/deepest,mix=95;
    const carriers=flags.flatMap((flag,i)=>(flag&7)===4?[i]:[]);
    modulePath(diagram,'operatorCarrierWire').setAttribute('d','M'+x(carriers[0])+' '+mix+'H260m-4 -3l4 3-4 3');
    graphText(diagram,260,109,'Mix','graphLabel','end');
    ops.forEach((button,i)=>{
      const carrier=(flags[i]&7)===4,feedback=(flags[i]&0xc0)===0xc0;
      button.style.left=x(i)/2.7+'%';button.style.top=y(i)*100/height+'%';
      button.classList.toggle('carrier',carrier);
      button.title='Operator '+(6-i)+' · '+(carrier?'Carrier':'Modulator')+(feedback?' · Feedback':'');
      button.setAttribute('aria-label',button.title);
      if(carrier){
        faceLine(diagram,x(i),y(i),x(i),mix,'operatorCarrierWire');
        facePart(diagram,'circle',{cx:x(i),cy:mix,r:2.3,class:'operatorMixNode'});
      }
      if(feedback)modulePath(diagram,'operatorFeedbackWire').setAttribute('d',
        'M'+(x(i)-7)+' '+(y(i)-6)+'v-8q0-3 3-3h8q3 0 3 3v8');
      for(const target of targets[i]){
        const from=x(i)+12,to=x(target)-13,bend=(from+to)/2;
        modulePath(diagram,'operatorModWire').setAttribute('d',
          'M'+from+' '+y(i)+'C'+bend+' '+y(i)+' '+bend+' '+y(target)+' '+to+' '+y(target)+'m-4 -2.8l4 2.8-4 2.8');
      }
    });
  }
  function tracePath(points,x,width,y,amplitude){
    return pathPoints(points.map((value,i)=>[x+width*i/Math.max(1,points.length-1),y-amplitude*bounded(value,0,1)]));
  }
  function update(m){
    const mask=m.muteMask??0;
    ops.forEach((button,i)=>button.setAttribute('aria-pressed',String((mask&(1<<i))===0)));
    for(const select of [bankSelect,voiceSelect])select.title=select.selectedOptions[0]?.text??'';
    load.disabled=(m.operatorBanks?.length??0)>=catalog.customBankLimit;
    browse.forEach(button=>button.disabled=voices(m).length<2);
  }
  function showActivity(m,reading,rendered){
    const fm=reading.operatorFm;if(!fm)return;
    drawDiagram(fm.algorithm);
    const label='Algorithm '+(fm.algorithm+1);
    status.textContent=label+' · '+fm.voices+'/16 Voices';
    status.title=fm.program;
    status.setAttribute('aria-label',label+', '+fm.voices+' of 16 voices sounding');
    if(rendered && !m.bypass && (fm.bank!==Number(bankSelect.value) || fm.voice!==Number(voiceSelect.value)))
      voiceSelect.setAttribute('aria-description','Live: '+(fm.program||'Untitled'));
    else voiceSelect.removeAttribute('aria-description');
    header.classList.toggle('sounding',fm.voices>0);
    const d=tracePath([...fm.envelope,fm.envelope.at(-1)],left,right-left,bottom,bottom-top);
    trace.setAttribute('d',d);fill.setAttribute('d',d+'V'+bottom+'H'+left+'Z');
    if(!rendered||m.bypass||!reading.trace?.length)live.removeAttribute('d');
    else live.setAttribute('d',tracePath(reading.trace.filter((_,i)=>i%2),68,right-68,105,13));
    meters.forEach(({track,fill,mod},i)=>{
      const peak=[fm.audio,fm.vco,fm.env][i];
      const value=mod?100*peak:bounded(20*Math.log10(peak),-72,0);
      fill.style.transform='scaleX('+(mod?peak:(value+72)/72)+')';
      track.setAttribute('aria-valuenow',roundTenth(value));
      track.setAttribute('aria-valuetext',mod?currentText(value)+'%':peak>0?currentText(value)+' dBFS':'Silence');
    });
  }
  function bankActions(parent){
    const remove=action('Remove Bank',()=>editInspector(p=>{
      const m=modById(id,p);
      if(!m?.operatorBanks?.length)return false;
      const index=Math.min(m.operatorBank-catalog.factory.length,m.operatorBanks.length-1);
      if(index<0)return false;
      m.operatorBanks.splice(index,1);
      m.operatorBank=catalog.factory.length+index-1;
      m.operatorVoice=0;
    },{field:remove}));
    parent.append(remove);
    return m=>{remove.hidden=!m.operatorBanks?.length || (m.operatorBank??0)<catalog.factory.length;};
  }
  return {update,showActivity,bankActions};
}
