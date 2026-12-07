'use strict';

const libraryKey='snapshot-studio.library.v1';
let libraryPrefs, editingGroup=null;
const expansion=new Map();
const librarySelection=new Set(),groupDragType='application/x-snapshot-library-selection';
let rangeAnchor=null;

function bindShelfActivation(button,load,select) {
  const unmodified=e=>!e.ctrlKey&&!e.shiftKey&&!e.altKey&&!e.metaKey;
  button.ondblclick=act(e=>{if(unmodified(e))return load();});
  button.onclick=act(e=>{
    if(e.detail===0&&unmodified(e))return load();
    select?.(e);
  });
}

function syncLibrarySelection() {
  const multiple=librarySelection.size>1;
  $('libraryOptions').hidden=multiple;
  $('bulkTools').hidden=!multiple;
  $('bulkCount').textContent=librarySelection.size+' selected';
  $('assignSelected').disabled=!multiple;
  for(const row of $('modules').querySelectorAll('.moduleRow')){
    const selected=librarySelection.has(row.dataset.plugin);
    row.classList.toggle('picked',selected);
    row.querySelector('.module').setAttribute('aria-pressed',String(selected));
  }
}
function endLibrarySelection() {
  rangeAnchor=null;librarySelection.clear();syncLibrarySelection();
}
function visiblePluginKeys() {
  return [...$('modules').querySelectorAll('.groupItems:not([hidden]) .moduleRow')].map(el=>el.dataset.plugin);
}
function pickPlugin(key,{ctrlKey,shiftKey}) {
  const visible=shiftKey?visiblePluginKeys():[],start=visible.indexOf(rangeAnchor),end=visible.indexOf(key);
  if(!ctrlKey)librarySelection.clear();
  if(start>=0&&end>=0){
    for(const k of visible.slice(Math.min(start,end),Math.max(start,end)+1))librarySelection.add(k);
  }else{
    if(ctrlKey&&!shiftKey&&librarySelection.has(key))librarySelection.delete(key);
    else librarySelection.add(key);
    rangeAnchor=key;
  }
  syncLibrarySelection();
}
function organizeKeys(key) {
  return librarySelection.has(key)?[...librarySelection]:[key];
}
function readLibraryPrefs() {
  const saved=localStorage.getItem(libraryKey);
  return saved?JSON.parse(saved):{groups:[],assigned:{},favorites:[],onlyFavorites:false};
}
async function changeLibrary(edit) {
  await navigator.locks.request(libraryKey,()=>{
    const next=readLibraryPrefs();
    edit(next);
    localStorage.setItem(libraryKey,JSON.stringify(next));
    libraryPrefs=next;
  });
  renderLibrary();
}
function moduleName(path) {return path.split(/[\\/]/).pop().replace(/\.(dll|vst3)$/i,'');}
function focusLibraryItem(key,action) {
  const row=$('modules').querySelector('[data-plugin="'+CSS.escape(key)+'"]');
  (row?.querySelector(action)||$('favoriteFilter')).focus({preventScroll:true});
}
function groupDialog({paths=[],id=null}={}) {
  const prefs=libraryPrefs,group=prefs.groups.find(g=>g.id===id);
  const assigning=paths.length>0;
  editingGroup={paths,id};
  const first=state.modules.find(m=>m.Path.toLowerCase()===paths[0]);
  $('libraryDialogTitle').textContent=assigning?(paths.length>1?'Organize '+paths.length+' plugins':'Organize '+moduleName(first?.Path||paths[0])):group?'Edit Group':'New Custom Group';
  $('groupChoiceField').hidden=!assigning;
  $('groupNameField').hidden=assigning;
  $('groupName').value=group?.name||'';
  $('groupError').hidden=true;
  $('deleteGroup').hidden=!group;
  $('deleteGroup').title='Return plugins in this group to their automatic categories';
  if(assigning){
    const select=$('groupChoice');select.replaceChildren(new Option('Automatic Category',''));
    for(const g of prefs.groups)select.add(new Option(g.name,g.id));
    select.add(new Option('New Custom Group…','new'));
    const current=new Set(paths.map(key=>prefs.assigned[key]||''));
    if(current.size===1)select.value=[...current][0];
    else{const mixed=new Option('Choose a Group','mixed');mixed.disabled=true;select.add(mixed,0);select.value='mixed';}
  }
  $('libraryDialog').showModal();
  (assigning?$('groupChoice'):$('groupName')).focus();
}
function assignGroup(prefs,key,id) {
  if(id&&!prefs.groups.some(g=>g.id===id))throw Error('This group was deleted. Choose another group.');
  if(id)prefs.assigned[key]=id;else delete prefs.assigned[key];
}
async function saveGroup(remove=false) {
  const {paths,id}=editingGroup,assigning=paths.length>0,choice=$('groupChoice').value,name=$('groupName').value.trim();
  let destination=assigning?choice:id;
  try{
    await changeLibrary(prefs=>{
      const existing=prefs.groups.find(g=>g.id===id);
      if(id&&!existing)throw Error('This group was deleted.');
      if(remove){
        prefs.groups=prefs.groups.filter(g=>g.id!==id);
        for(const key of Object.keys(prefs.assigned))if(prefs.assigned[key]===id)delete prefs.assigned[key];
        return;
      }
      if(assigning&&choice==='mixed')throw Error('Choose a destination group.');
      if(!assigning||choice==='new'){
        if(!name)throw Error('Enter a group name.');
        if(prefs.groups.some(g=>g.id!==id&&g.name.toLowerCase()===name.toLowerCase()))throw Error('A custom group already uses this name.');
        if(existing)existing.name=name;
        else{destination=crypto.randomUUID();prefs.groups.push({id:destination,name});}
      }
      for(const key of paths)assignGroup(prefs,key,destination);
      if(destination)expansion.set(destination,true);
    });
    $('libraryDialog').close();
    if(assigning){
      endLibrarySelection();focusLibraryItem(paths[0],'.groupAssign');
      if(libraryPrefs.grouping==='vendor'){
        const group=libraryPrefs.groups.find(g=>g.id===destination);
        notice(group?`Assigned to ${group.name}.`:'Restored automatic categories.');
      }
    }
    else ($('modules').querySelector('[data-section="'+CSS.escape(destination||'')+'"] .groupHeading')||$('createGroup')).focus({preventScroll:true});
  }catch(ex){$('groupError').textContent=ex.message;$('groupError').hidden=false;}
}

function moduleRow(module,favorites) {
  const path=module.Path,key=path.toLowerCase(),name=moduleName(path);
  const row=el('div','','moduleRow');row.dataset.plugin=key;
  const selected=librarySelection.has(key);row.classList.toggle('picked',selected);
  const starred=favorites.has(key);
  const star=button((starred?'Remove from favorites: ':'Add to favorites: ')+name,starred?'star-filled':'star',async()=>{
    await changeLibrary(p=>{
      if(starred)p.favorites=p.favorites.filter(v=>v!==key);
      else if(!p.favorites.includes(key))p.favorites.push(key);
    });
    focusLibraryItem(key,'.moduleStar');
  });
  star.classList.add('moduleStar');star.setAttribute('aria-pressed',String(starred));
  const load=el('button','','module');load.title=path+(module.Vendor?'\nVendor · '+module.Vendor:'')+(module.Declaration?'\nDeclared categories · '+module.Declaration:'')+'\nDouble-click to add. Ctrl-click to select multiple plugins. Shift-click to select a range.';
  load.setAttribute('aria-pressed',String(selected));
  load.append(el('span',name),el('small',key.endsWith('.dll')?'VST2':'VST3','format'));
  load.draggable=true;
  load.ondragstart=e=>{
    e.dataTransfer.setData(moduleDragType,path);
    e.dataTransfer.setData(groupDragType,JSON.stringify(organizeKeys(key)));e.dataTransfer.effectAllowed='copy';
  };
  load.ondragend=()=>{$('chain').classList.remove('dropActive');clearInsertion($('chain').querySelector('.graphWorld'));};
  bindShelfActivation(load,()=>inspect(path,name),e=>pickPlugin(key,e));
  const organize=button('Organize '+name,'ellipsis',()=>groupDialog({paths:organizeKeys(key)}));organize.classList.add('groupAssign');
  row.oncontextmenu=e=>{e.preventDefault();groupDialog({paths:organizeKeys(key)});};
  row.append(star,load,organize);
  return row;
}
function allowGroupDrop(section,id) {
  section.ondragover=e=>{
    if(!e.dataTransfer.types.includes(groupDragType))return;
    e.preventDefault();e.dataTransfer.dropEffect='copy';section.classList.add('groupDrop');
  };
  section.ondragleave=e=>{if(!section.contains(e.relatedTarget))section.classList.remove('groupDrop');};
  section.ondrop=act(async e=>{
    e.preventDefault();section.classList.remove('groupDrop');
    if(!e.dataTransfer.types.includes(groupDragType))return;
    const keys=JSON.parse(e.dataTransfer.getData(groupDragType));
    const available=new Set(state.modules.map(m=>m.Path.toLowerCase()));
    if(!Array.isArray(keys)||!keys.length||!keys.every(k=>available.has(k)))return;
    expansion.set(id,true);await changeLibrary(p=>{for(const key of keys)assignGroup(p,key,id);});
    endLibrarySelection();
  });
}
function renderLibrary() {
  const prefs=libraryPrefs,list=$('modules'),term=$('search').value.trim().toLowerCase();
  if(!prefs||!state.modules)return;
  const available=new Set(state.modules.map(m=>m.Path.toLowerCase()));
  for(const key of librarySelection)if(!available.has(key))librarySelection.delete(key);
  const favorites=new Set(prefs.favorites),filtering=!!term||prefs.onlyFavorites;
  const byVendor=prefs.grouping==='vendor';
  $('libraryGrouping').value=byVendor?'vendor':'category';
  $('createGroup').hidden=byVendor;
  $('search').placeholder=byVendor?'Search plugins or vendors':'Search plugins';
  $('search').setAttribute('aria-label',$('search').placeholder);
  $('favoriteFilter').setAttribute('aria-pressed',String(prefs.onlyFavorites));
  const groups=new Map();
  if(!byVendor)for(const g of prefs.groups)groups.set(g.id,{...g,custom:true,items:[]});
  let count=0;
  for(const m of state.modules){
    const key=m.Path.toLowerCase();
    if(prefs.onlyFavorites&&!favorites.has(key))continue;
    const label=byVendor?(m.Vendor?.trim().replace(/\s+/g,' ')||'Unknown vendor'):m.Category;
    if(term&&!moduleName(m.Path).toLowerCase().includes(term)&&!(byVendor&&label.toLowerCase().includes(term)))continue;
    const automatic=byVendor?'vendor:'+label.toLowerCase():'category:'+m.Category;
    const id=!byVendor&&groups.has(prefs.assigned[key])?prefs.assigned[key]:automatic;
    if(!groups.has(id))groups.set(id,{id,name:label,custom:false,items:[]});
    groups.get(id).items.push(m);count++;
  }
  $('moduleCount').textContent='Plugins: '+count;
  const fragment=document.createDocumentFragment();
  if(!prefs.onlyFavorites)appendModShelf(fragment,term);
  const ordered=[...groups.values()].sort((a,b)=>{
    if(a.custom&&b.custom)return 0;
    if(a.custom!==b.custom)return a.custom?-1:1;
    const unknown=byVendor?'vendor:unknown vendor':'category:Uncategorized';
    if(a.id===unknown)return 1;if(b.id===unknown)return -1;
    return a.name.localeCompare(b.name,'en');
  });
  for(const g of ordered){
    const section=el('section','','libraryGroup');section.dataset.section=g.id;
    const head=el('div','','groupHead'),toggle=el('button','','groupHeading');
    const expKey=(filtering?'filtered:':'')+g.id;
    const open=expansion.get(expKey)??(filtering||g.custom);
    toggle.setAttribute('aria-expanded',String(open));
    toggle.append(icon('chevron-right'),el('span',g.name),el('small',String(g.items.length)));
    const items=el('div','','groupItems');
    function fill(){
      if(items.childElementCount)return;
      if(!g.items.length){if(!filtering)items.append(el('p','Drag plugins into this group','dropHint'));return;}
      for(const m of g.items)items.append(moduleRow(m,favorites));
    }
    if(open)fill();items.hidden=!open;
    toggle.onclick=()=>{
      const expand=items.hidden;expansion.set(expKey,expand);
      if(expand)fill();items.hidden=!expand;toggle.setAttribute('aria-expanded',String(expand));
    };
    head.append(toggle);
    if(g.custom){
      const edit=button('Edit Group '+g.name,'ellipsis',()=>groupDialog({id:g.id}));
      edit.classList.add('editGroup');head.append(edit);allowGroupDrop(section,g.id);
    }
    section.append(head,items);fragment.append(section);
  }
  if(!count)fragment.append(empty(prefs.onlyFavorites?'star':'search',term?'No matching plugins':prefs.onlyFavorites?'No favorite plugins':'Plugin Library is empty',
    term?'Try another search term.':prefs.onlyFavorites?'Turn off the favorites filter to find plugins to star.':'Click Refresh in the Plugin Library to run an incremental scan.'));
  list.replaceChildren(fragment);syncLibrarySelection();
}
function initLibrary(){
  libraryPrefs=readLibraryPrefs();
  $('libraryGrouping').onchange=act(e=>{
    const mode=e.target.value;
    return changeLibrary(p=>{p.grouping=mode;});
  });
  $('assignSelected').onclick=()=>groupDialog({paths:[...librarySelection]});
  $('modules').addEventListener('keydown',e=>{
    if(librarySelection.size&&e.ctrlKey&&e.key.toLowerCase()==='a'){
      e.preventDefault();for(const key of visiblePluginKeys())librarySelection.add(key);syncLibrarySelection();
    }
  });
  $('library').addEventListener('keydown',e=>{
    if(e.key!=='Escape'||!librarySelection.size||e.target.matches('input,select'))return;
    e.preventDefault();e.stopPropagation();
    const restoreFocus=$('bulkTools').contains(e.target),key=rangeAnchor??[...librarySelection][0];
    endLibrarySelection();
    if(restoreFocus)focusLibraryItem(key,'.module');
  });
  $('search').oninput=()=>{for(const key of expansion.keys())if(key.startsWith('filtered:'))expansion.delete(key);renderLibrary();};
  $('createGroup').onclick=()=>groupDialog();
  $('favoriteFilter').onclick=act(()=>changeLibrary(p=>{p.onlyFavorites=!p.onlyFavorites;}));
  $('groupChoice').onchange=()=>{
    $('groupNameField').hidden=$('groupChoice').value!=='new';
    if(!$('groupNameField').hidden)$('groupName').focus();
  };
  $('cancelGroup').onclick=()=>$('libraryDialog').close();
  $('libraryForm').onsubmit=e=>{e.preventDefault();saveGroup();};
  $('deleteGroup').onclick=()=>saveGroup(true);
  window.addEventListener('storage',e=>{if(e.key===libraryKey){libraryPrefs=readLibraryPrefs();renderLibrary();}});
}
