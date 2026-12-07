'use strict';

function newCrystalRepeatSeed(previous){
  const values=new Uint32Array(1);
  let seed;
  do{
    crypto.getRandomValues(values);
    seed=(values[0]&0x7fffffff)||1;
  }while(seed===previous);
  return seed;
}

function createPatchModulePanel({initial,element,scope,options,knobs,save,current,choice,beatField,numeric,mirrored,refreshParameters}){
  const {id,kind}=initial,refresh=[];
  const detail=el('div','','nodeControls nodeActions');
  const groups=new Map();
  function group(style){
    if(!groups.has(style))groups.set(style,el('div','','nodeControls '+style));
    return groups.get(style);
  }
  const bank={
    loom:['String',8,/^loom(?:Tune|Decay|Stiff|Position|Color|Level|On)([1-8])$/],
    harmonicBand:['Band',4,/^band(?:Harmonic|Offset|Level|Enable)([1-4])$/],
    paperTrace:['Lane',4,/^trace(?:Head|Draw|Thick|Stepped|Unipolar|Quantize)([1-4])$/],
    wake:['Cycle',4,/^wake(?:Style|Enable|Division)([1-4])$/]
  }[kind];
  let selector;
  if(bank){
    const [title,count]=bank;
    selector=selectField(group('nodeFields bankSelector'),title);
    for(let n=1;n<=count;n++)selector.append(new Option(title+' '+(kind==='harmonicBand'?'ABCD'[n-1]:n),String(n)));
    selector.onchange=refreshParameters;
  }
  element.classList.add('patchModulePanel');
  scope.classList.add('patchModuleDisplay');
  const arp=kind==='arpeggiator'?arpeggiatorView(element,scope,options,knobs,save,current):null;
  const visible=(key,m)=>{
    if(key==='arpSwing')return m.arpGroove!==0;
    if(key==='arpRate'||key==='arpTime')return !!m.arpSync===(key==='arpRate');
    if(key==='arpDistance'||key==='arpDegrees')return (m.arpScale===11)===(key==='arpDistance');
    if(kind==='crystal'&&key==='crystalSize')return !m.crystalMode;
    if(kind==='crystal'&&key==='crystalTimeMs')return !!m.crystalMode;
    if(kind==='strata'&&key==='strataTable')return !m.strataWave;
    return true;
  };
  for(const param of builtinControlCatalog[kind]){
    const {key,name,label=name,initial,min,max,scale,unit,names,front}=param;
    const index=bank?.[2].exec(key)?.[1];
    const show=m=>visible(key,m)&&(!index||index===selector.value);
    const add=(host,control,caption=label)=>{
      if(key==='arpRate'||key==='arpInterval')return beatField(host,key,caption,initial,show);
      if(key==='arpRepeats')choice(host,key,caption,Array.from({length:max+1},(_,i)=>[i,i?String(i):'Infinite']),initial,Number,show);
      else if(names)choice(host,key,caption,names.map((text,i)=>[i+min,text]),initial,Number,show);
      else if(scale==='toggle'){
        const b=action(caption,()=>save(key,!current()?.[key],b));b.dataset.param=key;host.append(b);
        if(caption!==label){b.title=label;b.setAttribute('aria-label',label);}
        bindParameterReset(b,()=>save(key,!!initial,b));
        refresh.push(m=>{b.hidden=!show(m);b.setAttribute('aria-pressed',String(!!m[key]));});
      }else{
        const factor=unit==='%'?100:1;
        numeric(host,{key,label:caption,unit,min:min*factor,max:max*factor,initial:initial*factor,scale:factor,
          log:scale==='log',step:scale==='integer'?1:'any'},control,show);
      }
    };
    if(arp){arp.control(param,add);continue;}
    const discrete=names||scale==='toggle';
    if(front||key==='roomHumidity'||key==='roomMove'){
      add(discrete?options:knobs,true);continue;
    }
    const caption=index?label.replace(/^(Band [A-D]|String \d|Cycle \d|Lane \d) /,''):label;
    const fader=/^(room(SourceLeft|SourceRight|Listener)[XYZ]|crystal[XYZ]|(string|strata)OutputDb|loomLevel\d|bandLevel\d)$/.test(key);
    const number=/Root$|Seed$/.test(key);
    const style=discrete||number?'nodeFields':fader?'nodeFaders':'nodeDials';
    const host=group(style+(index?' bankControls':''));
    add(host,fader?'fader':!number,caption);
  }
  for(const banked of [false,true])for(const [style,host] of groups){
    if(style.includes('bank')===banked)element.append(host);
  }
  const strike=(trig,velocity=1)=>request('strikePatchModule',{id,port:trig,velocity});
  const play=(caption,index)=>{
    const b=action(caption,()=>strike(index));options.append(b);return b;
  };
  if(kind==='crystal'){
    const reroll=action('Re-roll Repeat Pitches',()=>save('crystalRepeatSeed',
      newCrystalRepeatSeed(current()?.crystalRepeatSeed),reroll));
    detail.append(reroll);
    refresh.push(m=>{reroll.hidden=m.crystalRepeatPitch!==8;});
  }
  const display={
    arpeggiator:()=>arp,
    harmonicBand:()=>harmonicBandView(scope,save),
    crystal:()=>{play('Ping',0);return crystalModuleView(scope,id);},
    cistern:()=>roomModuleView(scope,id),
    loom:()=>{play('Strum',0);return stringModuleView(scope,strike,false,save,current);},
    slide:()=>{play('Pick',0);return stringModuleView(scope,strike,true,save,current);},
    paperTrace:()=>{play('Reset',1);return traceModuleView(scope,options,detail,id,mirrored,selector);},
    wake:()=>{play('Reset',1);return wakeModuleView(scope,strike);},
    strata:()=>strataModuleView(scope,options,detail,id)
  }[kind]();
  if(detail.childElementCount)element.append(detail);
  return {
    update(m){for(const set of refresh)set(m);display.update?.(m);},
    showActivity(m,status){if(status.patchModule)display.paint(m,status.patchModule);}
  };
}

function arpeggiatorView(element,scope,options,knobs,save,current){
  const left=el('div','','arpPattern'),right=el('div','','arpTiming');
  const tonality=el('div','','arpKey'),velocity=el('div','','arpVelocity'),timing=el('div','','arpFields');
  const dynamics=el('div','','arpFields'),restart=el('div','','arpFields');
  const groups={arpOffset:timing,arpGroove:timing,arpRetrigger:restart,arpInterval:restart,
    arpRoot:tonality,arpScale:tonality,arpRepeats:tonality,arpVelocity:velocity,arpVelRetrig:velocity,
    arpDecay:dynamics,arpTarget:dynamics,arpStyle:options,arpHold:options,arpSync:options};
  left.append(options,scope,knobs,tonality);right.append(timing,restart,velocity,dynamics);element.replaceChildren(left,right);
  const graph=moduleGraph(scope,'Arpeggio pattern',76);
  const grid=facePart(graph,'g',{'aria-hidden':'true'}),notes=facePart(graph,'g',{});
  for(let i=0;i<4;i++)faceLine(grid,8,11+18*i,272,11+18*i,'graphGrid');
  let nameCount=0,rateDial,lastPattern,marks=[];
  const cycle=dir=>{
    const b=button(dir<0?'Previous Style':'Next Style','chevron-right',()=>{
      const m=current();if(m)return save('arpStyle',(m.arpStyle+dir+nameCount)%nameCount,b);
    });
    b.classList.add(dir<0?'arpPrevious':'arpNext');return b;
  };
  function control({key,names,initial,max},add){
    const parent=groups[key]??knobs;
    if(key==='arpStyle'){
      nameCount=names.length;parent.append(cycle(-1));add(parent,false);
      parent.lastElementChild.firstChild.remove();parent.append(cycle(1));
    }else if(key==='arpSwing'){
      add(right,true);
      timing.after(right.lastElementChild);
    }else if(key==='arpRate'){
      const wrap=el('div','','modDial arpRate'),picker=add(wrap,false);
      const model={type:'knob',name:'Rate',min:0,max:picker.count-1,step:1,fineStep:1,value:0};
      const face=makeSurfaceFace(model,v=>act(()=>picker.step(bounded(Math.round(v),0,model.max),input))(),'map');
      const input=face.element.querySelector('button');
      face.element.querySelector('svg').setAttribute('viewBox','22 8 68 64');
      bindParameterReset(input,()=>save(key,initial,input));
      picker.select.parentElement.firstChild.remove();
      wrap.prepend(el('span','Rate','modCaption'),face.element);parent.append(wrap);
      rateDial=m=>{
        wrap.hidden=!m.arpSync;model.value=Math.max(0,picker.index(m));face.display(model.value);
        input.setAttribute('aria-valuetext',picker.text(m));
      };
    }else{
      const caption={arpDegrees:'Distance',arpTime:'Rate',arpVelRetrig:'Retrig'}[key];
      add(parent,parent===knobs,caption);
    }
  }
  function paint(m,reading){
    const {data,position,mode}=reading;
    if(!data.length)return;
    const signature=mode+'|'+data.join();
    if(lastPattern!==signature){
      lastPattern=signature;marks=[];notes.replaceChildren();
      const low=Math.min(...data),high=Math.max(...data);
      const columns=mode?4:data.length,dx=264/columns,w=Math.min(24,dx*.72);
      const h=mode?Math.max(1,Math.min(8,48/data.length)):8;
      for(let i=0;i<columns;i++){
        const step=facePart(notes,'g',{});marks.push(step);
        for(const value of mode?data:[data[i]]){
          const y=high===low?38:65-54*(value-low)/(high-low);
          facePart(step,'rect',{x:8+dx*(i+.5)-w/2,y:y-h/2,width:w,height:h,rx:Math.min(2,w/3),class:'arpNote'});
        }
      }
    }
    marks.forEach((note,i)=>note.classList.toggle('active',!m?.bypass&&position>=0&&i===position%marks.length));
  }
  function update(m){
    rateDial(m);
    for(const [host,disabled] of [[restart,m.arpRetrigger!==2],[dynamics,!m.arpVelocity],[velocity,!m.arpVelocity]]){
      for(const field of host.querySelectorAll('[data-param]')){
        if(field.dataset.param==='arpRetrigger'||field.dataset.param==='arpVelocity')continue;
        field.disabled=disabled;
      }
    }
    tonality.querySelector('[data-param=arpRoot]').disabled=m.arpScale===11;
  }
  return {control,update,paint};
}

function moduleGraph(scope,label,height){
  return facePart(scope,'svg',{viewBox:'0 0 280 '+height,role:'group','aria-label':label,class:'moduleMonitor'});
}

function modulePath(svg,css){return facePart(svg,'path',{class:css,fill:'none'});}
function graphText(svg,x,y,value='',css='graphLabel',anchor='start'){
  const text=facePart(svg,'text',{x,y,class:css,'text-anchor':anchor});
  text.textContent=value;
  return text;
}
function pathPoints(points){return points.map(([x,y],i)=>(i?'L':'M')+x.toFixed(2)+' '+y.toFixed(2)).join(' ');}
function graphCoords(svg,event){
  const p=new DOMPoint(event.clientX,event.clientY).matrixTransform(svg.getScreenCTM().inverse());
  return {x:p.x,y:p.y};
}
function moduleKeys(target,call,desc){
  target.setAttribute('role','button');target.setAttribute('tabindex','0');target.setAttribute('aria-label',desc);
  target.onclick=act(call);
  target.onkeydown=e=>{
    if(e.key!=='Enter'&&e.key!==' ')return;
    e.preventDefault();e.stopPropagation();act(call)(e);
  };
}

function harmonicBandView(scope,save){
  const svg=moduleGraph(scope,'Input spectrum in dBFS and harmonic bands',148);
  const left=35,right=264,top=30,bottom=91,lastHarmonic=47*.75;
  const x=harmonic=>left+(right-left)*Math.log1p(harmonic)/Math.log1p(lastHarmonic);
  const pitch=graphText(svg,right,18,'','graphReading','end');
  graphText(svg,12,18,'Input · dBFS');
  for(const [value,y] of [['0',top],['−36',(top+bottom)/2],['−72',bottom]]){
    faceLine(svg,left,y,right,y,y===bottom?'graphAxis':'graphGrid');
    graphText(svg,left-5,y+3.5,value,'graphLabel','end');
  }
  for(const harmonic of [1,2,4,8,16,32]){
    const at=x(harmonic);
    faceLine(svg,at,top,at,bottom,'graphGrid');
    graphText(svg,at,108,harmonic+'×','graphLabel','middle');
  }
  faceLine(svg,left,top,left,bottom,'graphAxis');
  const area=facePart(svg,'path',{class:'spectrumArea'}),spectrum=modulePath(svg,'moduleTrace');
  faceLine(svg,12,116,268,116,'graphDivider');
  const guides=Array.from({length:4},(_,i)=>{
    const guide=facePart(svg,'g',{'data-lane':i,'aria-hidden':'true'});
    faceLine(guide,0,top,0,bottom,'moduleGuide');
    facePart(guide,'circle',{cy:top,r:2.8,class:'moduleDot'});
    return guide;
  });
  const markers=guides.map((_,i)=>{
    const at=12+i*65,letter='ABCD'[i];
    const group=facePart(svg,'g',{class:'bandMarker','data-lane':i});
    facePart(group,'rect',{x:at,y:122,width:61,height:20,rx:3,class:'graphButton'});
    graphText(group,at+8,136,letter,'graphKey');
    const center=graphText(group,at+54,136,'','graphReading','end');
    return {group,center,letter};
  });
  return {paint(m,r){
    const d=pathPoints(r.data.slice(0,48).map((v,i)=>[x(i*.75),bottom-(bottom-top)*bounded(v,0,1)]));
    spectrum.setAttribute('d',d);
    area.setAttribute('d',d+'V'+bottom+'H'+left+'Z');
    for(const [i,{group,center,letter}] of markers.entries()){
      const harmonic=r.data[48+2*i]??i+1,active=r.data[49+2*i]>0;
      const param='bandEnable'+(i+1),value=roundTenth(harmonic)+'×';
      guides[i].setAttribute('transform','translate('+x(bounded(harmonic,0,lastHarmonic))+' 0)');
      guides[i].setAttribute('visibility',harmonic<=lastHarmonic?'visible':'hidden');
      guides[i].classList.toggle('inactive',!active);
      group.classList.toggle('inactive',!active);
      group.setAttribute('aria-pressed',String(!!m[param]));
      center.textContent=value;
      moduleKeys(group,()=>save(param,!m[param]),'Toggle Band '+letter+' · '+value);
    }
    pitch.textContent=(r.mode?'Following ':'Tune ')+frequencyText(r.level);
  }};
}

function crystalModuleView(scope,id){
  const svg=moduleGraph(scope,'Crystal emitters and early reflections at the first output',150);
  const cx=199,cy=45,left=12,right=268,baseline=126;
  const mode=graphText(svg,left,22,'','graphReading');
  faceLine(svg,130,11,130,79,'graphDivider');
  faceLine(svg,138,cy,260,cy,'graphGrid');
  faceLine(svg,cx,10,cx,80,'graphGrid');
  const shape=modulePath(svg,'moduleRoomOutline');
  const dots=[0,1].map(i=>{
    const key=facePart(svg,'g',{'data-lane':i}),y=45+20*i;
    facePart(key,'circle',{cx:16,cy:y-3.5,r:3.5,class:'moduleDot'});
    graphText(key,26,y,'Source '+(i+1));
    return facePart(svg,'circle',{r:4.3,'data-lane':i,class:'moduleDot'});
  });
  const projection=facePart(svg,'rect',{x:133,y:5,width:132,height:79,fill:'transparent',class:'editableMonitor'});
  facePart(projection,'title',{}).textContent='Set source positions';
  faceLine(svg,left,86,right,86,'graphDivider');
  graphText(svg,left,101,'Early Reflections','graphReading');
  const ticks=[0,.5,1].map((position,i)=>{
    const at=left+position*(right-left);
    faceLine(svg,at,106,at,baseline+3,'graphGrid');
    return graphText(svg,at,142,'','graphLabel',['start','middle','end'][i]);
  });
  faceLine(svg,left,baseline,right,baseline,'graphAxis');
  const reflections=modulePath(svg,'reflectionTaps');
  let scale=58;
  projection.onpointerdown=e=>{
    if(e.button!==0)return;
    e.preventDefault();e.stopPropagation();
    trackPointer(projection,e,()=>{},up=>{
      const {x,y}=graphCoords(svg,up);
      return editInspector(p=>{
        const m=modById(id,p);if(!m)return false;
        m.crystalX=bounded((x-cx)/(scale*.37),-1,1);m.crystalY=bounded((y-cy)/(scale*.37),-1,1);
      });
    },()=>{});
  };
  return {paint(m,r){
    const border=Array.from({length:24},(_,i)=>[r.data[7+2*i]??0,r.data[8+2*i]??0]);
    const extentX=Math.max(.1,...border.map(([x])=>Math.abs(x)));
    const extentY=Math.max(.1,...border.map(([,y])=>Math.abs(y)));
    scale=Math.min(58/extentX,33/extentY);
    shape.setAttribute('d',pathPoints(border.map(([x,y])=>[cx+scale*x,cy+scale*y]))+'Z');
    dots.forEach((dot,i)=>{
      dot.setAttribute('cx',cx+(r.data[1+i*2]??0)*scale);
      dot.setAttribute('cy',cy+(r.data[2+i*2]??0)*scale);
    });
    const pairs=r.data.slice(55),latest=Math.max(.002,...pairs.filter((_,i)=>i%2===0));
    const order=10**Math.floor(Math.log10(latest));
    const end=order*([1,2,5].find(value=>value*order>=latest)??10);
    const peak=Math.max(.001,...pairs.filter((_,i)=>i%2===1));
    ticks.forEach((tick,i)=>{
      const span=end*i/2;
      tick.textContent=end>=1?roundTenth(span)+' s':roundTenth(span*1000)+' ms';
    });
    const paths=[];
    for(let i=0;i+1<pairs.length;i+=2){
      const x=left+(right-left)*pairs[i]/end;
      paths.push('M'+x.toFixed(2)+' '+baseline+'v-'+(19*pairs[i+1]/peak).toFixed(2));
    }
    reflections.setAttribute('d',paths.join(' '));
    mode.textContent=r.mode?'Delay · '+moduleTime(m.crystalTimeMs):'Chamber · '+roundTenth(m.crystalSize)+' m';
  }};
}

function roomModuleView(scope,id){
  const svg=moduleGraph(scope,'Cistern room plan with left source, right source, and listener',144);
  const floor=facePart(svg,'g',{'aria-hidden':'true'});
  const markers=['Left Source','Right Source','Listener'].map((label,i)=>{
    const g=facePart(svg,'g',{class:'roomPosition','data-lane':i});
    facePart(g,'title',{}).textContent=label;
    facePart(g,'circle',{r:7.5});
    graphText(g,0,3.5,'LRM'[i],'graphMarker','middle');
    g.setAttribute('aria-label',label);
    return g;
  });
  faceLine(svg,12,121,268,121,'graphDivider');
  const info=graphText(svg,12,137,'','graphReading');
  const freeze=graphText(svg,268,137,'','graphKey','end');
  let rectangle=[16,8,248,106],signature='',dragging=-1;
  markers.forEach((marker,i)=>{
    marker.onpointerdown=e=>{
      if(e.button!==0)return;
      e.preventDefault();e.stopPropagation();
      dragging=i;
      const move=event=>{
        const pt=graphCoords(svg,event),[x,y,w,h]=rectangle;
        const nx=bounded((pt.x-x)/w,0,1),ny=bounded((pt.y-y)/h,0,1);
        marker.setAttribute('transform','translate('+(x+nx*w)+' '+(y+ny*h)+')');
        return {x:nx*2-1,y:ny*2-1};
      };
      trackPointer(marker,e,move,async up=>{
        const p=move(up),key=['roomSourceLeft','roomSourceRight','roomListener'][i];
        try{
          await editInspector(patch=>{
            const m=modById(id,patch);if(!m)return false;m[key+'X']=p.x;m[key+'Y']=p.y;
          });
        }finally{dragging=-1;}
      },()=>{dragging=-1;});
    };
  });
  return {paint(m,r){
    const [, , , , , ,width,height]=r.data;
    if(!width||!height)return;
    const scale=Math.min(248/width,104/height),w=width*scale,h=height*scale;
    rectangle=[(280-w)/2,62-h/2,w,h];
    const [x,y]=rectangle;
    const key=JSON.stringify([r.mode,width,height]);
    if(signature!==key){
      signature=key;floor.replaceChildren();
      const cells=r.data.slice(8),dx=w/16,dy=h/16,outline=[];
      cells.forEach((air,i)=>{
        if(air<=0)return;
        const col=i%16,row=Math.floor(i/16),a=x+col*dx,b=y+row*dy;
        facePart(floor,'rect',{x:a,y:b,width:dx,height:dy,class:'roomCell',opacity:air*.68+.32});
        if(!col||!cells[i-1])outline.push('M'+a+' '+b+'v'+dy);
        if(col===15||!cells[i+1])outline.push('M'+(a+dx)+' '+b+'v'+dy);
        if(!cells[i-16])outline.push('M'+a+' '+b+'h'+dx);
        if(!cells[i+16])outline.push('M'+a+' '+(b+dy)+'h'+dx);
      });
      modulePath(floor,'roomBoundary').setAttribute('d',outline.join(' '));
    }
    markers.forEach((marker,i)=>{
      if(i!==dragging)marker.setAttribute('transform','translate('+(x+w*r.data[i*2])+' '+(y+h*r.data[i*2+1])+')');
    });
    info.textContent=roundTenth(width*m.roomScale)+' × '+roundTenth(height*m.roomScale)+' m';
    freeze.textContent=r.position?'Frozen':'';
  }};
}

function stringModuleView(scope,strike,slide,save,current){
  const svg=moduleGraph(scope,'Eight playable strings with pitch and activity',163),strings=[];
  const left=30,right=207,barX=value=>left+(right-left)*(value+12)/36;
  faceLine(svg,12,142,268,142,'graphDivider');
  const tag=graphText(svg,12,156,'','graphReading');
  for(let i=0;i<8;++i){
    const y=13+i*17.5;
    const group=facePart(svg,'g',{class:'moduleString'});
    facePart(group,'rect',{x:8,y:y-8.5,width:264,height:17,rx:2,class:'stringLane'});
    faceLine(group,left,y,right,y,'stringRest');
    const line=modulePath(group,'moduleTrace');
    facePart(group,'circle',{cx:left,cy:y,r:1.8,class:'stringAnchor'});
    facePart(group,'circle',{cx:right,cy:y,r:1.8,class:'stringAnchor'});
    graphText(group,17,y+3.5,String(i+1),'graphReading','middle');
    const pitch=graphText(group,268,y+3.5,'','graphLabel','end');
    moduleKeys(group,e=>{
      const velocity=e?.detail>0?bounded(.36+graphCoords(svg,e).x*240/280/300,.36,1):.85;
      return strike(i+3,velocity);
    },'Play String '+(i+1));
    strings.push({group,line,pitch,y});
  }
  const rod=slide?faceLine(svg,barX(0),8,barX(0),139,'steelBar'):null;
  let highlight,draggingBar=false;
  if(rod){
    rod.setAttribute('role','slider');rod.setAttribute('tabindex','0');rod.setAttribute('aria-label','Slide Position');
    rod.setAttribute('aria-valuemin','-12');rod.setAttribute('aria-valuemax','24');
    highlight=faceLine(svg,barX(0),8,barX(0),139,'steelBarHighlight');
    highlight.setAttribute('aria-hidden','true');
    rod.onpointerdown=e=>{
      if(e.button!==0)return;e.preventDefault();
      const value=event=>bounded((graphCoords(svg,event).x-left)*36/(right-left)-12,-12,24);
      draggingBar=true;
      trackPointer(rod,e,move=>bar(value(move)),async up=>{
        const next=value(up);bar(next);
        try{await save('slidePosition',next,rod);}
        finally{draggingBar=false;}
      },()=>{draggingBar=false;});
    };
    rod.onkeydown=act(e=>{
      if(!['ArrowLeft','ArrowRight'].includes(e.key))return;
      e.preventDefault();e.stopPropagation();
      return save('slidePosition',bounded(current().slidePosition+(e.key==='ArrowLeft'?-1:1)*(e.shiftKey?.1:1),-12,24),rod);
    });
  }
  function bar(value){
    const x=barX(value);
    for(const pointer of [rod,highlight]){
      pointer.setAttribute('x1',x);pointer.setAttribute('x2',x);
    }
    const text=String(roundTenth(value));
    rod.setAttribute('aria-valuenow',text);rod.setAttribute('aria-valuetext',text+' st');
    tag.textContent='Bar '+text+' st';
  }
  let phase=0;
  return {paint(m,r){
    for(const [i,{group,line,pitch,y}] of strings.entries()){
      const energy=Math.sqrt(bounded(r.data[i*2]??0,0,1)),hz=r.data[i*2+1];
      const bend=(y+Math.sin(phase+i*1.8)*energy*9).toFixed(2);
      line.setAttribute('d','M'+left+' '+y+'Q'+(left+right)/2+' '+bend+' '+right+' '+y);
      line.style.opacity=String(energy);
      pitch.textContent=hz?frequencyText(hz):'';
      group.setAttribute('aria-label','Play String '+(i+1)+(hz?' · '+pitch.textContent:''));
      group.classList.toggle('inactive',!slide&&!m['loomOn'+(i+1)]);
    }
    phase+=1.6;
    if(slide){if(!draggingBar)bar(r.position);}
    else tag.textContent=['Hammer','Pluck','Bow','Wind'][r.mode]??'Pluck';
  }};
}

function traceModuleView(scope,options,detail,id,mirrored,selector){
  const svg=moduleGraph(scope,'Draw four modulation lanes with the pointer',206),lanes=[];
  const left=30,right=268,top=7,height=44,span=right-left,bottom=top+4*height,range=18;
  for(const amount of [0,.25,.5,.75,1]){
    const x=left+span*amount;
    faceLine(svg,x,top,x,bottom,'graphGrid');
    graphText(svg,x,199,amount*100+'%','graphLabel',amount===0?'start':amount===1?'end':'middle');
  }
  let erasing=false,draft=[],draftLane=-1;
  for(let i=0;i<4;++i){
    const y=top+i*height,origin=y+height/2;
    const cell=facePart(svg,'g',{'data-lane':i});
    faceLine(cell,12,y,268,y,'graphDivider');
    faceLine(cell,left,origin,right,origin,'graphAxis');
    faceLine(cell,13,origin-5,13,origin+5,'paperLaneIndex');
    graphText(cell,22,origin+3.5,String(i+1),'graphKey','middle');
    const ink=facePart(cell,'path',{class:'paperInk'}),line=modulePath(cell,'paperLine');
    const offset=faceLine(cell,left,y+1,left,y+height-1,'paperOffset');
    lanes.push({line,ink,offset,origin});
  }
  faceLine(svg,12,bottom,right,bottom,'graphDivider');
  const playhead=facePart(svg,'g',{class:'paperPlayhead','aria-hidden':'true'});
  faceLine(playhead,0,top,0,bottom,'paperHead');
  facePart(playhead,'path',{d:'M-3 7H3L0 11Z',class:'paperHeadCap'});
  const preview=modulePath(svg,'paperPreview');
  svg.classList.add('editableMonitor');
  const erase=action('Erase',()=>{erasing=!erasing;erase.setAttribute('aria-pressed',String(erasing));});
  erase.setAttribute('aria-pressed','false');options.append(erase);
  const clear=action('Clear Lane',()=>draw(Number(selector.value)-1,[{x:0,y:0}],-2));
  detail.append(clear);
  function draw(index,points,pressure){
    return queueGraphEdit(async session=>{
      const patch=await request('drawPatchModule',{id,lane:index,stroke:points,pressure});
      if(state!==session)return;
      state.patch=patch;
      if(sharinganRuntime){runtimeMirrors?.update();return;}
      if(!mirrored)notice();
      modified();renderPatch();
    });
  }
  svg.onpointerdown=e=>{
    if(e.button!==0||e.ctrlKey)return;
    const {y}=graphCoords(svg,e);
    if(y>bottom)return;
    e.preventDefault();e.stopPropagation();
    const lane=draftLane=bounded(Math.floor((y-top)/height),0,3);
    selector.value=String(lane+1);selector.onchange();
    const {origin}=lanes[lane];
    draft=[];
    const append=event=>{
      const p=graphCoords(svg,event);
      const pt={x:bounded((p.x-left)/span,0,1),y:bounded((origin-p.y)/range,-1,1)};
      const last=draft.at(-1);
      if(last && Math.hypot(last.x-pt.x,last.y-pt.y)<.002)return;
      if(draft.length===256)draft=draft.filter((_,i)=>i%2===0);
      draft.push(pt);
      preview.setAttribute('d',pathPoints(draft.map(q=>[left+q.x*span,origin-q.y*range])));
    };
    append(e);
    function cancel(){draft=[];draftLane=-1;preview.setAttribute('d','');}
    trackPointer(svg,e,append,async up=>{
      append(up);const points=draft,index=draftLane;
      try{await draw(index,points,erasing?-1:currentThickness(index));}
      finally{cancel();}
    },cancel);
  };
  function currentThickness(index){return modById(id)?.['traceThick'+(index+1)]??.75;}
  return {paint(_m,r){
    const x=left+r.position*span;
    playhead.setAttribute('transform','translate('+x+' 0)');
    for(const [i,{line,ink,offset,origin}] of lanes.entries()){
      const lines=[],bands=[];
      let run=[];
      function finishRun(){
        if(!run.length)return;
        lines.push(pathPoints(run)+(run.length===1?'h.25':''));
        if(run.length>1){
          const upper=pathPoints(run.map(([x,y,w])=>[x,y-w]));
          const lower=pathPoints(run.reverse().map(([x,y,w])=>[x,y+w]));
          bands.push(upper+'L'+lower.slice(1)+'Z');
        }
        run=[];
      }
      for(let j=0;j<96;++j){
        const a=(i*96+j)*2,weight=r.data[a+1]??0;
        if(weight>.001)run.push([left+j*span/95,origin-range*(r.data[a]??0),weight*3]);
        else finishRun();
      }
      finishRun();
      line.setAttribute('d',lines.join(' '));ink.setAttribute('d',bands.join(' '));
      const at=left+(r.data[768+i]??0)*span;
      offset.setAttribute('x1',at);offset.setAttribute('x2',at);
      offset.setAttribute('visibility',Math.abs(at-x)<1?'hidden':'visible');
    }
  }};
}

function wakeModuleView(scope,strike){
  const svg=moduleGraph(scope,'Wake trail map and cycle scores',166);
  const side=146,cell=side/24;
  const area=facePart(svg,'g',{transform:'translate(15 10)'});
  const board=facePart(area,'rect',{width:side,height:side,rx:2,class:'wakeGridBase'});
  facePart(board,'title',{}).textContent='24 × 24 trail preview';
  const trails=[],heads=[],scores=[];
  for(let i=1;i<8;++i){
    const at=i*side/8;
    faceLine(area,0,at,side,at,'graphGrid');
    faceLine(area,at,0,at,side,'graphGrid');
  }
  faceLine(svg,174,10,174,156,'graphDivider');
  graphText(svg,184,23,'Score','graphReading');
  const size=graphText(svg,268,154,'','graphLabel','end');
  for(let i=0;i<4;++i){
    trails.push(facePart(area,'path',{class:'wakeTrail','data-lane':i}));
    const y=30+28*i,button=facePart(svg,'g',{class:'wakeScore','data-lane':i});
    facePart(button,'rect',{x:184,y,width:84,height:22,rx:3,class:'graphButton'});
    facePart(button,'circle',{cx:194,cy:y+11,r:3.1,class:'moduleDot'});
    graphText(button,203,y+15,String(i+1),'graphKey');
    const score=graphText(button,260,y+15,'0','graphReading','end');
    moduleKeys(button,()=>strike(i+2),'Turn Cycle '+(i+1));scores.push({button,score});
  }
  // The engine sends a 24 by 24 projection of the grid for every topology.
  const cellPaths=Array.from({length:24*24},(_,i)=>
    'M'+((i%24)*cell).toFixed(2)+' '+(Math.floor(i/24)*cell).toFixed(2)+'h'+cell.toFixed(2)+'v'+cell.toFixed(2)+'h-'+cell.toFixed(2)+'Z');
  for(let i=0;i<4;++i)heads.push(facePart(area,'circle',{r:3.9,class:'wakeHead','data-lane':i}));
  return {paint(_m,r){
    size.textContent=r.level+' × '+r.level+' Grid';
    const paths=Array.from({length:4},()=>[]);
    for(let i=0;i<cellPaths.length;++i){
      const color=(r.data[i]??0)-1;
      if(color>=0&&color<4)paths[color].push(cellPaths[i]);
    }
    for(let i=0;i<4;++i){
      const [x,y,score=0]=r.data.slice(cellPaths.length+i*3,cellPaths.length+i*3+3);
      trails[i].setAttribute('d',paths[i].join(' '));
      heads[i].setAttribute('visibility',x>=0?'visible':'hidden');
      heads[i].setAttribute('cx',side*(x??0));heads[i].setAttribute('cy',side*(y??0));
      scores[i].score.textContent=String(score);
      scores[i].button.setAttribute('aria-label','Turn Cycle '+(i+1)+' · Score '+score);
    }
  }};
}

function strataModuleView(scope,options,detail,id){
  const svg=moduleGraph(scope,'Wavetable position, waypoints, and waveform',181);
  const left=26,top=12,width=191,height=92,right=left+width,bottom=top+height,zAxis=248;
  facePart(svg,'rect',{x:left,y:top,width,height,class:'strataField'});
  const grid=facePart(svg,'g',{});
  faceLine(svg,zAxis,top,zAxis,bottom,'graphAxis');
  faceLine(svg,229,top,229,bottom,'graphDivider');
  graphText(svg,14,(top+bottom)/2+4,'Y','graphLabel','middle');
  graphText(svg,(left+right)/2,118,'X','graphLabel','middle');
  const zReadout=graphText(svg,zAxis,118,'Z','graphLabel','middle');
  const hover=facePart(svg,'g',{class:'strataPosition','aria-hidden':'true'});
  const crossX=faceLine(hover,left,top,left,bottom,'moduleGuide');
  const crossY=faceLine(hover,left,bottom,right,bottom,'moduleGuide');
  const waypoints=facePart(svg,'g',{});
  const dot=facePart(svg,'circle',{class:'strataHead',r:4.2}),depth=facePart(svg,'circle',{class:'strataHead',r:3.8,cx:zAxis});
  const label=graphText(svg,12,132,'','graphReading');
  const routeLabel=graphText(svg,268,132,'','graphReading','end');
  faceLine(svg,12,138,268,138,'graphDivider');
  faceLine(svg,12,159,268,159,'graphAxis');
  const wave=modulePath(svg,'moduleTrace');
  const picker=el('input');picker.type='file';picker.accept='.wav,audio/wav';picker.multiple=true;picker.hidden=true;
  const load=button('Load Wavetable','folder-open',()=>picker.click());
  options.append(load,picker);
  const frameSize=selectField(detail,'WAV Frame Size');
  for(const [v,n] of [[0,'Auto'],...[64,128,256,512,1024,2048,4096,8192].map(n=>[n,String(n)])])frameSize.append(new Option(n,String(v)));
  const square=el('input');square.type='checkbox';
  const squareField=el('label','','gateSource');squareField.append(square,el('span','Square Grid for Plain WAV'));detail.append(squareField);
  const fileName=el('p','','moduleFile');detail.append(fileName);
  picker.onchange=act(async()=>{
    const files=[...picker.files].sort((a,b)=>a.name.localeCompare(b.name,undefined,{numeric:true}));picker.value='';
    if(!files.length)return;
    if(files.length>16||files.some(f=>!f.size)||files.reduce((sum,f)=>sum+f.size,0)>16*1024*1024)
      throw Error('Choose up to 16 WAV files totaling at most 16 MB.');
    const slices=[];
    for(const file of files){
      const data=new Uint8Array(await file.arrayBuffer()),chunks=[];
      for(let i=0;i<data.length;i+=49152)chunks.push(btoa(String.fromCharCode(...data.subarray(i,i+49152))));
      slices.push(await request('importStrataWave',{filename:file.name,frameSize:Number(frameSize.value),square:square.checked,data:chunks.join('')}));
    }
    const table=slices[0];
    if(slices.length>1){
      const layers=slices.reduce((sum,s)=>sum+s.layers,0);
      if(layers>16||layers*table.columns*table.rows>1024||slices.some(s=>s.columns!==table.columns||s.rows!==table.rows))
        throw Error('WAV slices must share the same grid size and fit within 16 layers and 1,024 frames.');
      table.names=slices.flatMap(s=>Array.from({length:s.layers},(_,i)=>s.names[i]??s.name));
      table.layers=layers;table.pcm=btoa(slices.map(s=>atob(s.pcm)).join(''));
    }
    return editInspector(p=>{const m=modById(id,p);if(!m)return false;m.strataWave=table;},{field:load});
  });
  const remove=action('Use Factory Table',()=>editInspector(p=>{delete modById(id,p).strataWave;},{field:remove}));
  options.append(remove);
  const clear=action('Clear Waypoints',()=>editInspector(p=>{modById(id,p).strataPath=[];},{field:clear}));
  detail.append(clear);
  const add=action('Add Waypoint',()=>editInspector(p=>{
    const m=modById(id,p),points=m.strataPath??=[];
    if(points.length>=16)return false;
    points.push({x:m.strataX,y:m.strataY,z:m.strataZ});
  },{field:add}));
  detail.append(add);
  let dims=[0,0,0],route='';
  svg.classList.add('editableMonitor');
  function value({x,y}){
    return {x:bounded((x-left)/width,0,1),y:bounded(1-(y-top)/height,0,1)};
  }
  svg.onclick=act(e=>{
    if(e.detail!==1||e.target.closest('[data-waypoint]'))return;
    const pt=graphCoords(svg,e);
    if(pt.y>bottom+4)return;
    const coord=value(pt);
    return editInspector(p=>{
      const m=modById(id,p);if(!m)return false;
      if(pt.x>=229)m.strataZ=coord.y;
      else {m.strataX=coord.x;m.strataY=coord.y;}
    });
  });
  svg.ondblclick=act(e=>{
    e.preventDefault();e.stopPropagation();
    const point=e.target.closest('[data-waypoint]'),pt=graphCoords(svg,e);
    if(!point&&pt.y>bottom+4)return;
    const coord=value(pt);
    return editInspector(p=>{
      const m=modById(id,p),points=m.strataPath??=[];
      if(point)points.splice(Number(point.dataset.waypoint),1);
      else if(points.length<16)points.push({...coord,z:m.strataZ});
    });
  });
  return {update(m){
    const imported=m.strataWave;
    fileName.textContent=imported?imported.name+' · '+imported.columns+' × '+imported.rows+' × '+imported.layers:'';
    remove.hidden=!imported;clear.disabled=!m.strataPath?.length;add.disabled=(m.strataPath?.length??0)>=16;
  },paint(m,r){
    const [x,y,z,columns,rows,layers]=r.data;
    if(!columns||!rows||!layers)return;
    const coordinates=p=>[left+p.x*width,top+(1-p.y)*height];
    if(dims[0]!==columns||dims[1]!==rows||dims[2]!==layers){
      dims=[columns,rows,layers];grid.replaceChildren();
      for(let i=1;i<columns-1;i+=Math.ceil(columns/12)){
        const at=left+i*width/(columns-1);faceLine(grid,at,top,at,bottom,'graphGrid');
      }
      for(let i=1;i<rows-1;i+=Math.ceil(rows/8)){
        const at=top+i*height/(rows-1);faceLine(grid,left,at,right,at,'graphGrid');
      }
      for(let i=0;i<layers;++i){
        const at=top+(layers===1?height/2:i*height/(layers-1));
        faceLine(grid,zAxis-4,at,zAxis+4,at,'graphAxis');
      }
    }
    const key=JSON.stringify(m.strataPath??[]);
    if(key!==route){
      route=key;waypoints.replaceChildren();
      const points=(m.strataPath??[]).map(coordinates);
      modulePath(waypoints,'moduleGuide').setAttribute('d',pathPoints(points));
      points.forEach(([cx,cy],i)=>{
        const point=facePart(waypoints,'circle',{cx,cy,r:4.5,'data-waypoint':i,class:'strataWaypoint'});
        moduleKeys(point,()=>editInspector(p=>{
          const mod=modById(id,p),v=mod?.strataPath?.[i];if(!v)return false;
          Object.assign(mod,{strataX:v.x,strataY:v.y,strataZ:v.z});
        }),'Select Waypoint '+(i+1));
      });
    }
    for(const point of waypoints.querySelectorAll('[data-waypoint]'))point.classList.toggle('active',Number(point.dataset.waypoint)===r.mode);
    const [sx,sy]=coordinates({x,y});
    dot.setAttribute('cx',sx);dot.setAttribute('cy',sy);
    crossX.setAttribute('x1',sx);crossX.setAttribute('x2',sx);
    crossY.setAttribute('y1',sy);crossY.setAttribute('y2',sy);
    depth.setAttribute('cy',top+(1-z)*height);
    zReadout.textContent='Z '+roundTenth(100*z)+'%';
    const count=m.strataPath?.length??0;
    label.textContent=columns+' × '+rows+' × '+layers;
    routeLabel.textContent=r.mode>=0?'Waypoint '+(r.mode+1)+' / '+count:count?count+' Waypoint'+(count===1?'':'s'):'';
    wave.setAttribute('d',pathPoints(r.data.slice(6).map((v,i)=>[12+i*256/95,159-bounded(v,-1,1)*16])));
  }};
}

function moduleTime(ms){return ms>=1000?roundTenth(ms/1000)+' s':roundTenth(ms)+' ms';}
