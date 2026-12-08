'use strict';

const componentFinder=document.getElementById('componentFinder');
const componentFinderSearch=document.getElementById('componentFinderSearch');
const componentFinderCategories=document.getElementById('componentFinderCategories');
const componentFinderResults=document.getElementById('componentFinderResults');
let componentFinderCategory='';

function renderComponentFinder(){
  const matches=matchingBuiltinModules(componentFinderSearch.value.trim().toLowerCase());
  const grid=el('div','','componentFinderGrid');
  for(const group of Object.keys(modGroupAliases)){
    if(componentFinderCategory&&group!==componentFinderCategory)continue;
    for(const [kind,spec] of matches)if(spec.group===group)grid.append(builtinModuleTile(kind,spec,'componentFinderTile',async()=>{
      closeComponentFinder(false);
      await addMod(kind);
    }));
  }
  if(grid.childElementCount)componentFinderResults.replaceChildren(grid);
  else{
    const empty=el('p','No matching built-in modules','componentFinderEmpty');empty.setAttribute('role','status');
    componentFinderResults.replaceChildren(empty);
  }
  componentFinderResults.scrollTop=0;
}

function openComponentFinder(){
  if(sharinganRuntime||view!=='map'||!state.patch||document.querySelector('dialog[open]:not(#componentFinder),.graphMenu[role=dialog]'))return;
  if(componentFinder.open){
    if(!componentFinder.hasAttribute('data-dragging')){componentFinderSearch.focus();componentFinderSearch.select();}
    return;
  }
  moveCanvasWithEditors(()=>{
    if(componentFinder.open||view!=='map'||document.querySelector('dialog[open],.graphMenu[role=dialog]'))return;
    closeGraphMenu();clearWireSource();releaseSurfaceTriggers();
    renderComponentFinder();componentFinder.show();
    componentFinderSearch.focus({preventScroll:true});componentFinderSearch.select();
    scheduleCanvasEditors();
  });
}

function closeComponentFinder(restoreFocus=true){
  if(!componentFinder.open)return;
  componentFinder.close();
  componentFinder.removeAttribute('data-grab');componentFinder.removeAttribute('data-dragging');
  if(restoreFocus&&view==='map')$('chain').focus({preventScroll:true});
  scheduleCanvasEditors();
}

function initComponentFinder(){
  const groups=Object.keys(modGroupAliases).filter(group=>Object.values(modKinds).some(spec=>spec.group===group&&!spec.legacy));
  for(const group of ['',...groups]){
    const tab=el('button',group||'All');tab.type='button';tab.dataset.group=group;
    tab.setAttribute('aria-pressed',String(!group));tab.setAttribute('aria-controls','componentFinderResults');
    tab.onclick=()=>{
      componentFinderCategory=group;
      for(const category of componentFinderCategories.children)category.setAttribute('aria-pressed',String(category===tab));
      renderComponentFinder();
    };
    componentFinderCategories.append(tab);
  }
  componentFinderSearch.addEventListener('input',renderComponentFinder);
  $('componentFinderClose').onclick=()=>closeComponentFinder();
  componentFinder.addEventListener('keydown',e=>{
    if(e.isComposing)return;
    if(e.key==='Escape'){e.preventDefault();e.stopPropagation();closeComponentFinder();}
    else if(e.target===componentFinderSearch&&['Enter','ArrowDown'].includes(e.key)){
      const first=componentFinderResults.querySelector('.componentFinderTile');
      if(!first)return;
      e.preventDefault();
      if(e.key==='Enter')first.click();else first.focus();
    }
  });
  componentFinder.addEventListener('cancel',e=>{e.preventDefault();closeComponentFinder();});
  document.addEventListener('pointerdown',e=>{
    if(!componentFinder.open||componentFinder.hasAttribute('data-dragging'))return;
    if(!componentFinder.contains(e.target)){closeComponentFinder(false);return;}
    if(e.button===0&&e.pointerType==='mouse'&&e.target.closest('.componentFinderTile'))componentFinder.dataset.grab='';
  },true);
  for(const event of ['pointerup','pointercancel','blur'])
    window.addEventListener(event,()=>componentFinder.removeAttribute('data-grab'),true);
  componentFinderResults.addEventListener('dragstart',e=>{
    const tile=e.target.closest('.componentFinderTile');
    if(!tile)return;
    // Keep the source connected until native dragend so the WebView retains its drag payload.
    componentFinder.dataset.dragging='';
    const image=tile.cloneNode(true);image.classList.add('componentFinderDragImage');
    image.setAttribute('aria-hidden','true');image.tabIndex=-1;
    document.body.append(image);e.dataTransfer.setDragImage(image,18,14);
    requestAnimationFrame(()=>image.remove());
  });
  componentFinderResults.addEventListener('dragend',()=>closeComponentFinder());
}
