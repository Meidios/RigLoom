'use strict';

const canvasViews={map:{x:0,y:0,scale:1},panel:{x:0,y:0,scale:1}};

function initLibraryResize(){
  const library=$('library'),handle=$('libraryResize'),style=document.body.style;
  const key='studio.libraryWidth',property='--library-preferred';
  let resizing=false;

  function limits(){
    const css=getComputedStyle(library),length=name=>parseFloat(css.getPropertyValue(name));
    const min=length('--library-min'),max=length('--library-max');
    if(css.position!=='absolute')return [min,max];
    return [min,Math.min(max,Math.max(length('--library-default'),innerWidth-length('--library-drawer-reserve')))];
  }
  function updateReadout(){
    const width=Math.round(library.getBoundingClientRect().width);
    if(!width)return;
    const [min,max]=limits();
    handle.ariaValueMin=String(min);handle.ariaValueMax=String(max);
    handle.ariaValueNow=String(width);handle.ariaValueText=width+' px';
  }
  function setWidth(value){
    const width=Math.round(bounded(value,...limits()));
    if(width!==Math.round(library.getBoundingClientRect().width))style.setProperty(property,width+'px');
  }
  function remember(){
    try{
      const width=style.getPropertyValue(property);
      if(width)localStorage.setItem(key,String(parseFloat(width)));
      else localStorage.removeItem(key);
    }catch{/* The library can resize when preferences are unavailable. */}
  }
  try{
    const saved=Number(localStorage.getItem(key));
    if(Number.isFinite(saved)&&saved>0)style.setProperty(property,saved+'px');
  }catch{/* Use the default library width. */}

  handle.onpointerdown=e=>{
    if(e.button!==0||!e.isPrimary||resizing)return;
    e.preventDefault();handle.focus({preventScroll:true});
    const initial=library.getBoundingClientRect().width;
    const move=event=>moveCanvasWithEditors(()=>setWidth(initial+event.clientX-e.clientX));
    const finish=()=>{resizing=false;handle.classList.remove('dragging');remember();};
    resizing=true;handle.classList.add('dragging');
    trackPointer(handle,e,move,async up=>{await move(up);finish();},finish,true);
  };
  handle.onkeydown=e=>{
    if(!['ArrowLeft','ArrowRight','Home','End'].includes(e.key))return;
    e.preventDefault();
    moveCanvasWithEditors(()=>{
      const [min,max]=limits(),width=library.getBoundingClientRect().width;
      setWidth(e.key==='Home'?min:e.key==='End'?max:width+(e.key==='ArrowLeft'?-16:16));
      remember();
    });
  };
  handle.ondblclick=()=>moveCanvasWithEditors(()=>{style.removeProperty(property);remember();});
  new ResizeObserver(updateReadout).observe(library);
  window.addEventListener('resize',updateReadout);
}

function initCanvasSplit() {
  const deck=$('canvasDeck'),split=$('canvasSplit');
  const min=Number(split.ariaValueMin),max=Number(split.ariaValueMax);
  let share=Number(split.ariaValueNow),cancelDrag=null;

  function setShare(percent) {
    share=bounded(percent,min,max);
    deck.style.setProperty('--routing-share',String(share/100));
    split.ariaValueNow=String(Math.round(share));
    split.ariaValueText=Math.round(share)+'%';
  }
  split.onpointerdown=e=>{
    if(e.button!==0||!e.isPrimary||cancelDrag)return;
    e.preventDefault();
    split.focus({preventScroll:true});
    const grab=e.clientX-split.getBoundingClientRect().left;
    function move(ev) {
      const available=deck.clientWidth-split.offsetWidth;
      if(!dualView||available<=0)return;
      const percent=(ev.clientX-deck.getBoundingClientRect().left-grab)*100/available;
      return moveCanvasWithEditors(()=>setShare(percent));
    }
    function end(){cancelDrag=null;split.classList.remove('dragging');}
    split.classList.add('dragging');
    cancelDrag=trackPointer(split,e,move,up=>{end();return move(up);},end);
  };
  split.onkeydown=e=>{
    if(!['ArrowLeft','ArrowRight','Home','End'].includes(e.key))return;
    e.preventDefault();
    moveCanvasWithEditors(()=>{
      if(e.key==='Home')setShare(min);
      else if(e.key==='End')setShare(max);
      else setShare(share+(e.key==='ArrowRight'?2:-2));
    });
  };
  $('dualView').onclick=()=>{
    cancelDrag?.();
    dualView=!dualView;
    renderPatch();
  };
}

function worldPoint(world,e) {
  const rect=world.getBoundingClientRect(),scale=world.canvasView.scale;
  return {x:(e.clientX-rect.left)/scale,y:(e.clientY-rect.top)/scale};
}

// The scroll frame is measured in screen CSS pixels. Nodes, controls and the grid stay in project pixels.
function createCanvasViewport(box,mode,sheet,world,contentBounds) {
  const view=canvasViews[mode],frame=el('div','','canvasFrame');
  world.canvasView=view;
  sheet.append(world);frame.append(sheet);box.append(frame);
  let bounds=null,cancelPan=null;

  function capture() {
    if(!bounds || !box.clientWidth || !box.clientHeight)return;
    view.x=bounds.left+box.scrollLeft/view.scale;
    view.y=bounds.top+box.scrollTop/view.scale;
  }
  function fit(point=view,refresh=false) {
    const scale=view.scale,w=box.clientWidth/scale,h=box.clientHeight/scale;
    if(!w||!h)return;
    if(refresh||!bounds||point.x<bounds.left||point.y<bounds.top||point.x+w>bounds.right||point.y+h>bounds.bottom){
      const content=contentBounds(),padX=mode==='map'?w:0,padY=mode==='map'?h:0;
      const left=Math.min(point.x,content.left)-padX,top=Math.min(point.y,content.top)-padY;
      const right=Math.max(point.x+w,content.right)+padX,bottom=Math.max(point.y+h,content.bottom)+padY;
      bounds={left,top,right,bottom};
      // Let CSS fill a short panel exactly when scrollbars appear or disappear at fractional system DPI.
      const fillsX=mode==='panel' && point.x<=content.left && point.x+w>=content.right;
      const fillsY=mode==='panel' && point.y<=content.top && point.y+h>=content.bottom;
      frame.style.width=fillsX?'100%':(right-left)*scale+'px';
      frame.style.height=fillsY?'100%':(bottom-top)*scale+'px';
      sheet.style.width=sheet.style.height=100/scale+'%';
      sheet.style.transform='scale('+scale+')';
      world.style.left=-left+'px';world.style.top=-top+'px';
      sheet.style.backgroundPosition=world.style.left+' '+world.style.top;
    }
    box.scrollLeft=(point.x-bounds.left)*scale;box.scrollTop=(point.y-bounds.top)*scale;
    capture();
  }
  // Move in project space even when the DOM has no remaining scroll range.
  function panBy(dx,dy){
    capture();
    const {x,y,scale}=view;
    fit({x:x+dx/scale,y:y+dy/scale});
    if(x===view.x&&y===view.y)return false;
    if(mode==='panel'&&hasPluginMirrors())scheduleCanvasEditors();
    return true;
  }
  frame.addEventListener('pointerdown',e=>{
    if(e.button!==1)return;
    e.preventDefault();e.stopPropagation();
    if(cancelPan)return;
    box.focus({preventScroll:true});capture();
    const startX=view.x,startY=view.y;
    frame.classList.add('panning');
    function move(event){
      const point={x:startX+(e.clientX-event.clientX)/view.scale,y:startY+(e.clientY-event.clientY)/view.scale};
      if(mode==='map')return moveCanvasWithEditors(()=>fit(point));
      fit(point);
    }
    function end(){
      window.removeEventListener('blur',cancelPan);
      cancelPan=null;frame.classList.remove('panning');capture();
    }
    cancelPan=trackPointer(frame,e,move,end,end,true);
    window.addEventListener('blur',cancelPan);
  },true);
  frame.addEventListener('auxclick',e=>{if(e.button===1)e.preventDefault();});
  function zoomAt(clientX,clientY,delta) {
    if(mode==='map')return moveCanvasWithEditors(()=>applyZoom(clientX,clientY,delta));
    applyZoom(clientX,clientY,delta);
  }
  function applyZoom(clientX,clientY,delta) {
    if(!bounds||!delta||!Number.isFinite(delta))return;
    const old=view.scale;
    const next=bounded(Number((old*Math.pow(1.25,-delta/100)).toFixed(6)),0.25,4);
    if(next===old)return;
    capture();
    const rect=box.getBoundingClientRect(),dx=clientX-rect.left-box.clientLeft,dy=clientY-rect.top-box.clientTop;
    const shift=1/old-1/next;
    view.scale=next;
    fit({x:view.x+dx*shift,y:view.y+dy*shift},true);
    if(mode==='map'||hasPluginMirrors())scheduleCanvasEditors();
  }
  const resize=new ResizeObserver(()=>{
    // Resizing a viewport need not move the graph origin. Keep its existing scroll
    // frame until a newly exposed edge actually needs more canvas.
    if(bounds && box.clientWidth && box.clientHeight)fit(view,mode==='panel');
  });
  resize.observe(box);
  return {capture,fit,panBy,zoomAt,destroy(){cancelPan?.();resize.disconnect();frame.remove();}};
}

function initCanvasZoom(mode,box) {
  box.addEventListener('wheel',event=>{
    if(!event.ctrlKey){
      if((mode==='map'&&!nativePanels)||event.target.closest('input,textarea,select,.nodeEditorSlot,.sharinganBody'))return;
      const units=event.deltaMode===1?16:event.deltaMode===2?box.clientHeight:1;
      const x=(event.shiftKey&&!event.deltaX?event.deltaY:event.deltaX)*units,y=event.shiftKey?0:event.deltaY*units;
      event.preventDefault();
      if(mode==='panel')panelRenderer?.viewport.panBy(x,y);
      else moveCanvasWithEditors(()=>box.scrollBy(x,y));
      return;
    }
    event.preventDefault();
    const renderer=mode==='map'?mapRenderer:panelRenderer;
    const units=event.deltaMode===1?16:event.deltaMode===2?box.clientHeight:1;
    renderer?.viewport.zoomAt(event.clientX,event.clientY,event.deltaY*units);
  },{passive:false,capture:true});
}
