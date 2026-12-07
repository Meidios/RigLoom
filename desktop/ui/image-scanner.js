'use strict';

const imagePreviewCache=new Map();
function imageScannerPreview(id){
  if(!imagePreviewCache.has(id)){
    if(imagePreviewCache.size>=24)imagePreviewCache.delete(imagePreviewCache.keys().next().value);
    const preview=request('imagePreview',{asset:id}).catch(error=>{
      imagePreviewCache.delete(id);
      throw error;
    });
    imagePreviewCache.set(id,preview);
  }
  return imagePreviewCache.get(id);
}

function createImageScannerPanel(scope,initial,save,current){
  const {id}=initial;
  scope.classList.add('imageScanScope');
  const file=el('input');file.type='file';file.accept='.png,.jpg,.jpeg,image/png,image/jpeg';file.hidden=true;
  const preview=el('button','','imageScanPreview');preview.type='button';preview.hidden=true;
  preview.title='Set Scan Start. Arrow keys move by one pixel step. Enter restarts at the scan start.';
  preview.setAttribute('aria-label',preview.title);
  const svg=facePart(preview,'svg',{viewBox:'0 0 2 1','aria-hidden':'true'});
  const photo=facePart(svg,'image',{x:0,y:0});
  const region=facePart(svg,'rect',{class:'imageScanRegion'});
  const grid=facePart(svg,'rect',{class:'imageScanCell'});
  const xLine=facePart(svg,'line',{class:'imageScanCursor'}),yLine=facePart(svg,'line',{class:'imageScanCursor'});
  const filename=el('span','Load Image');
  const load=action('',()=>file.click());
  load.classList.add('imageScanLoad');load.append(icon('folder-open'),filename);
  scope.append(preview,load,file);
  let assetId='',shape='',loading=false;

  function origin(m){
    const {width:w,height:h}=m.image;
    return {x:(.5+(w-1)*(m.imageStartX??0))/w,y:(.5+(h-1)*(m.imageStartY??0))/h};
  }
  function paint(m,p){
    if(!m.image)return;
    const {width:w,height:h}=m.image,step=m.imageStep??8;
    const x=bounded(p.x*w,0,w),y=bounded(p.y*h,0,h);
    const left=Math.floor(Math.min(w-1,x)/step)*step,top=Math.floor(Math.min(h-1,y)/step)*step;
    const width=Math.min(step,w-left),height=Math.min(step,h-top);
    faceAttrs(grid,{x:left,y:top,width,height,visibility:p.fastX||p.fastY?'hidden':'visible'});
    faceAttrs(xLine,{x1:x,x2:x,y1:0,y2:h,visibility:p.fastX?'hidden':'visible'});
    faceAttrs(yLine,{x1:0,x2:w,y1:y,y2:y,visibility:p.fastY?'hidden':'visible'});
    const lowX=p.fastX?p.lowX*w:left,lowY=p.fastY?p.lowY*h:top;
    faceAttrs(region,{x:lowX,y:lowY,width:p.fastX?Math.max(0,p.highX*w-lowX):width,
      height:p.fastY?Math.max(0,p.highY*h-lowY):height,visibility:p.fastX||p.fastY?'visible':'hidden'});
  }
  const setStart=async(x,y)=>{
    const m=current();if(!m?.image)return;
    const {width:w,height:h}=m.image;
    const start=(position,size)=>size===1?0:bounded((position-.5)/(size-1),0,1);
    const sx=start(x,w),sy=start(y,h);
    if(m.imageStartX===sx&&m.imageStartY===sy){
      await request('modGate',{id,high:true});
      await request('modGate',{id,high:false});
      return;
    }
    await editInspector(p=>{
      const node=modById(id,p);if(node?.image?.id!==m.image.id)return false;
      node.imageStartX=sx;node.imageStartY=sy;
    },{field:preview});
  };
  preview.onclick=act(e=>{
    const m=current();if(!m?.image)return;
    if(e.detail===0){
      const p=origin(m);
      return setStart(p.x*m.image.width,p.y*m.image.height);
    }
    const transform=svg.getScreenCTM();
    if(!transform)return;
    const p=new DOMPoint(e.clientX,e.clientY).matrixTransform(transform.inverse());
    if(p.x>=0&&p.x<=m.image.width&&p.y>=0&&p.y<=m.image.height)return setStart(p.x,p.y);
  });
  preview.onkeydown=act(e=>{
    const axes={ArrowLeft:[-1,0],ArrowRight:[1,0],ArrowUp:[0,-1],ArrowDown:[0,1]};
    const axis=axes[e.key],m=current();if(!axis||!m?.image)return;
    e.preventDefault();e.stopPropagation();
    const p=origin(m),step=m.imageStep??8;
    return setStart(p.x*m.image.width+axis[0]*step,p.y*m.image.height+axis[1]*step);
  });
  async function importImage(source,field){
    if(!source||loading)return;
    if(!source.size||source.size>16*1024*1024)throw Error('Choose a PNG or JPEG image of up to 16 MiB.');
    const session=state;
    loading=true;load.disabled=true;
    try{
      const encoded=await new Promise((resolve,reject)=>{
        const reader=new FileReader();
        reader.onload=()=>resolve(reader.result.split(',',2)[1]);reader.onerror=()=>reject(reader.error);
        reader.readAsDataURL(source);
      });
      if(state!==session||!current())return;
      const image=await request('importImage',{filename:source.name,data:encoded});
      if(state===session&&current())await save('image',image,field);
    }finally{
      loading=false;load.disabled=false;
    }
  }
  file.onchange=act(()=>{
    const source=file.files?.[0];file.value='';
    return importImage(source,load);
  });
  return {
    loadImage(source){
      if(!/\.(png|jpe?g)$/i.test(source.name))throw Error('Drop a PNG or JPEG image.');
      return importImage(source);
    },
    update(m){
      const asset=m.image,nextAsset=asset?.id??'';
      preview.hidden=!asset;scope.classList.toggle('hasScanImage',!!asset);
      filename.textContent=asset?.name??'Load Image';
      load.title=asset?'Replace Image · '+asset.width+' × '+asset.height+' px':'Load PNG or JPEG';
      load.setAttribute('aria-label',asset?'Replace Image':'Load Image');
      if(assetId!==nextAsset){
        assetId=nextAsset;
        photo.removeAttribute('href');
        if(asset){
          faceAttrs(svg,{viewBox:'0 0 '+asset.width+' '+asset.height});
          faceAttrs(photo,{width:asset.width,height:asset.height});
          act(async()=>{
            const url=await imageScannerPreview(nextAsset);
            if(assetId===nextAsset)photo.setAttribute('href',url);
          })();
        }
      }
      const key=JSON.stringify([nextAsset,m.imageStartX,m.imageStartY,m.imageStep]);
      if(shape!==key&&asset)paint(m,origin(m));
      shape=key;
    },
    showActivity(m,reading,rendered){
      if(m?.image&&reading.imageScanner&&rendered)paint(m,reading.imageScanner);
    }
  };
}
