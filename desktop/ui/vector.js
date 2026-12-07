'use strict';

const vectorRing=[['NW',-1,1],['N',0,1],['NE',1,1],['E',1,0],
  ['SE',1,-1],['S',0,-1],['SW',-1,-1],['W',-1,0]];
function vectorChannels(c){
  if(c.vectorMode==='xy')return ['X','Y'];
  return vectorRing.filter((_,i)=>c.vectorMode==='8'||i%2===0).map(a=>a[0]);
}
// Match the bilinear interpolation used by the audio engine.
function vectorWeight(c,i){
  const x=c.value/100,y=c.y/100;
  if(c.vectorMode==='xy')return ((i===0?x:y)+1)/2;
  const [,ax,ay]=vectorRing[i*(c.vectorMode==='4'?2:1)];
  if(c.vectorMode==='4')return (1+ax*x)*(1+ay*y)/4;
  return Math.max(0,1-Math.abs(x-ax))*Math.max(0,1-Math.abs(y-ay))+(1-Math.abs(x))*(1-Math.abs(y))/8;
}
function vectorPortId(c,i,patch){
  let key='@vector:'+JSON.stringify([c.id,i]);
  while(patch.controls.some(item=>item.id===key))key='@'+key;
  return key;
}
function controlOutputs(patch=state.patch){
  return patch.controls.flatMap(c=>c.type==='vector'?vectorChannels(c).map((label,output)=>({
    id:vectorPortId(c,output,patch),controlId:c.id,name:c.name+' · '+label,output
  })):[{id:c.id,controlId:c.id,name:c.name}]);
}
function controlOutput(key){return controlOutputs().find(port=>port.id===key);}

function makeVectorFace(c,change){
  const element=el('div','','vectorFace'),grid=el('div','','vectorGrid'),plane=el('div','','vectorPlane');
  const puck=el('span','','vectorPuck'),anchors=[];
  element.append(grid);grid.append(plane);
  if(c.vectorMode!=='xy')for(const [i,label] of vectorChannels(c).entries()){
    const [,ax,ay]=vectorRing[i*(c.vectorMode==='4'?2:1)],mark=el('span','','vectorAnchor');
    mark.title=label;mark.style.left=(ax+1)*50+'%';mark.style.top=(1-ay)*50+'%';
    plane.append(mark);anchors.push(mark);
  }
  if(!change && c.vectorMode==='xy')for(const axis of ['X','Y'])
    plane.append(el('span',axis,'vectorAxisLabel axis'+axis));
  plane.append(puck);
  function display(x,y){
    puck.style.left=(x+100)/2+'%';puck.style.top=(100-y)/2+'%';
    if(change)for(const [i,mark] of anchors.entries())mark.style.opacity=.38+.62*vectorWeight(c,i);
  }
  if(change){
    grid.tabIndex=0;grid.setAttribute('role','group');grid.setAttribute('aria-label',c.name+' XY pad');
    function move(e){
      const r=plane.getBoundingClientRect();
      if(!r.width||!r.height)return;
      const axis=t=>Math.round(bounded(t,0,1)*100)*2-100;
      const x=axis((e.clientX-r.left)/r.width),y=axis((r.bottom-e.clientY)/r.height);
      if(x!==c.value||y!==c.y)change(x,y);
    }
    grid.onpointerdown=e=>{
      if(e.button!==0||!e.isPrimary)return;
      e.preventDefault();e.stopPropagation();grid.focus({preventScroll:true});
      move(e);trackPointer(grid,e,move,move,()=>{});
    };
    bindParameterReset(grid,()=>change(0,0));
    grid.onkeydown=e=>{
      const delta={ArrowLeft:[-2,0],ArrowRight:[2,0],ArrowUp:[0,2],ArrowDown:[0,-2]}[e.key];
      if(!delta&&e.key!=='Home')return;
      e.preventDefault();e.stopPropagation();
      change(delta?bounded(c.value+delta[0],-100,100):0,delta?bounded(c.y+delta[1],-100,100):0);
    };
  }else element.setAttribute('aria-hidden','true');
  display(c.value,c.y);
  return {element,grid,display};
}
function vectorFields(parent,read,change){
  const group=el('div','','vectorFields');parent.append(group);
  const inputs=['value','y'].map((key,i)=>{
    const input=numberField(group,i?'Y':'X',()=>read()[key],-100,100,
      v=>{const c=read();change(i?c.value:v,i?v:c.y);},0);
    return input;
  });
  const display=(x,y)=>inputs.forEach((input,i)=>{
    if(document.activeElement!==input)input.value=currentText(i?y:x);
  });
  // The numeric editor always operates in X/Y coordinates, even for a nonlinear target.
  display.showUnits=axes=>inputs.forEach((input,i)=>{
    const text=axes?.[i?'y':'x']||'',field=input.parentElement;
    if((field.dataset.readout||'')===text)return;
    if(text){field.dataset.readout=text;input.setAttribute('aria-valuetext',text);}
    else{delete field.dataset.readout;input.removeAttribute('aria-valuetext');}
  });
  return display;
}
