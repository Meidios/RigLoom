'use strict';

function setupTransferTools(svg,body,coordinates,read,preview,finish){
  const tool=selectField(body,'Draw Tool'),grid=selectField(body,'Snap');
  grid.dataset.snapGrid='';
  for(const name of ['Points','Pencil','Steps','Ramp Up','Ramp Down','Triangle'])tool.add(new Option(name,name));
  for(const n of [0,4,8,16])grid.add(new Option(n?n+' × '+n:'Off',String(n)));
  const preset=selectField(body,'Curve Preset');
  const presets={
    Linear:[[0,0],[1,1]],
    'S-Curve':[[0,0,1],[.5,.5,-1],[1,1]],
    Fold:[[0,.5],[.25,1],[.5,.5],[.75,0],[1,.5]],
    Stairs:[[0,0,0,true],[.25,.25,0,true],[.5,.5,0,true],[.75,.75,0,true],[1,1]]
  };
  preset.append(new Option('Choose…',''),...Object.keys(presets).map(name=>new Option(name,name)));
  preset.onchange=act(async()=>{
    const points=presets[preset.value];if(!points)return;
    preset.value='';await finish(points.map(([x,y,bend=0,step=false])=>({x,y,bend,step})));
  });
  svg.addEventListener('dblclick',e=>{if(tool.value!=='Points')e.stopImmediatePropagation();},true);
  svg.addEventListener('pointerdown',e=>{
    const mode=tool.value;
    if(e.button!==0||e.altKey||mode==='Points')return;
    e.preventDefault();e.stopImmediatePropagation();
    const original=structuredClone(read()),strokes=new Map();
    const snap=Number(grid.value),divisions=snap||(mode==='Pencil'?32:8);
    let last=null,next=original;
    function stroke(event){
      const at=coordinates(event);
      const cell=mode==='Pencil'?Math.round(at.x*divisions):Math.min(divisions-1,Math.floor(at.x*divisions));
      const y=snap?Math.round(at.y*snap)/snap:at.y;
      const start=last?.cell??cell,from=last?.y??y;
      for(let i=Math.min(start,cell);i<=Math.max(start,cell);++i){
        const value=cell===start?y:from+(y-from)*(i-start)/(cell-start);
        strokes.set(i,snap?Math.round(value*snap)/snap:value);
      }
      last={cell,y};
      const points=new Map(original.map(p=>[p.x,p]));
      const put=(x,y,step=false)=>points.set(x,{x,y,bend:0,step});
      const ordered=[...strokes].sort((a,b)=>a[0]-b[0]);
      for(const [i,v] of ordered){
        const x=i/divisions;
        if(mode==='Pencil'){
          for(const key of points.keys())if(Math.abs(key-x)<.5/divisions)points.delete(key);
          put(x,v);continue;
        }
        const end=(i+1)/divisions;
        for(const key of points.keys())if(key>=x && key<end)points.delete(key);
        if(!points.has(end))put(end,curveAt(original,end));
        if(mode==='Steps')put(x,v,true);
        else{
          const base=0;
          put(x,mode==='Ramp Down'?v:base);
          if(mode==='Triangle')put((x+end)*.5,v);
          put(end-.00002,mode==='Ramp Up'?v:base);
        }
      }
      const built=[...points.values()].sort((a,b)=>a.x-b.x);
      if(built.length>64){notice('Transfer supports up to 64 breakpoints.',true);return;}
      next=built;preview(built);
    }
    stroke(e);
    trackPointer(svg,e,stroke,async up=>{stroke(up);await finish(next);},()=>finish(null));
  },true);
}
