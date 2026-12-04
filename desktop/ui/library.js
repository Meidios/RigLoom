'use strict';

const libraryKey='snapshot-studio.library.v1';
let libraryPrefs, editingGroup=null;
const expansion=new Map();
const librarySelection=new Set(),groupDragType='application/x-snapshot-library-selection';
let multiMode=false,rangeAnchor=null;

// Category keys remain stable across languages, including the keys in earlier catalogs.
const categoryNames=[
  ['混响','Reverb'],['延迟','Delay'],['均衡','EQ'],['动态','Dynamics'],['滤波','Filter'],['调制','Modulation'],
  ['失真与饱和','Distortion & Saturation'],['音高','Pitch'],['立体声与空间','Stereo & Spatial'],
  ['分析与测量','Analysis & Metering'],['修复与降噪','Restoration & Noise Reduction'],['多效果','Multi-Effects'],
  ['母带','Mastering'],['乐器','Instrument'],['工具','Utility'],['信号发生器','Signal Generator'],
  ['离线处理','Offline Processing'],['人声','Vocals'],['多类别模块','Multiple Categories'],
  ['通用效果器','General Effects'],['未分类','Uncategorized'],['鼓','Drum'],['贝斯','Bass'],
  ['外部设备','External'],['网络','Network'],['声道转换','Up-Downmix']
];
const englishCategories=new Map(categoryNames);
const chineseCategories=new Map(categoryNames.map(([zh,en])=>[en.toLowerCase(),zh]));
function displayCategory(category,language) {
  const name=language==='zh'?chineseCategories.get(category.toLowerCase()):englishCategories.get(category);
  return name??category;
}

function syncLibrarySelection() {
  $('library').classList.toggle('multiMode',multiMode);
  $('multiMode').setAttribute('aria-pressed',String(multiMode));
  $('bulkTools').hidden=!multiMode;
  $('bulkCount').textContent='已选 '+librarySelection.size+' 个';
  $('assignSelected').disabled=!librarySelection.size;
  for(const row of $('modules').querySelectorAll('.moduleRow')){
    const checked=librarySelection.has(row.dataset.plugin);
    row.classList.toggle('picked',checked);
    row.querySelector('.pickPlugin').checked=checked;
  }
}
function endLibrarySelection() {
  multiMode=false;rangeAnchor=null;librarySelection.clear();syncLibrarySelection();
}
function visiblePluginKeys() {
  return [...$('modules').querySelectorAll('.groupItems:not([hidden]) .moduleRow')].map(el=>el.dataset.plugin);
}
function pickPlugin(key,range) {
  multiMode=true;
  const visible=range?visiblePluginKeys():[],start=visible.indexOf(rangeAnchor),end=visible.indexOf(key);
  if(start>=0&&end>=0){
    for(const k of visible.slice(Math.min(start,end),Math.max(start,end)+1))librarySelection.add(k);
  }else{
    if(librarySelection.has(key))librarySelection.delete(key);else librarySelection.add(key);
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
  $('libraryDialogTitle').textContent=assigning?(paths.length>1?'整理 '+paths.length+' 个插件':'整理 '+moduleName(first?.Path||paths[0])):group?'编辑分组':'新建自定义分组';
  $('groupChoiceField').hidden=!assigning;
  $('groupNameField').hidden=assigning;
  $('groupName').value=group?.name||'';
  $('groupError').hidden=true;
  $('deleteGroup').hidden=!group;
  $('deleteGroup').title='组内插件将回到自动分类';
  if(assigning){
    const select=$('groupChoice');select.replaceChildren(new Option('自动分类',''));
    for(const g of prefs.groups)select.add(new Option(g.name,g.id));
    select.add(new Option('新建自定义分组…','new'));
    const current=new Set(paths.map(key=>prefs.assigned[key]||''));
    if(current.size===1)select.value=[...current][0];
    else{const mixed=new Option('选择目标分组','mixed');mixed.disabled=true;select.add(mixed,0);select.value='mixed';}
  }
  $('libraryDialog').showModal();
  (assigning?$('groupChoice'):$('groupName')).focus();
}
function assignGroup(prefs,key,id) {
  if(id&&!prefs.groups.some(g=>g.id===id))throw Error('该分组已删除，请重新选择。');
  if(id)prefs.assigned[key]=id;else delete prefs.assigned[key];
}
async function saveGroup(remove=false) {
  const {paths,id}=editingGroup,assigning=paths.length>0,choice=$('groupChoice').value,name=$('groupName').value.trim();
  let destination=assigning?choice:id;
  try{
    await changeLibrary(prefs=>{
      const existing=prefs.groups.find(g=>g.id===id);
      if(id&&!existing)throw Error('该分组已删除。');
      if(remove){
        prefs.groups=prefs.groups.filter(g=>g.id!==id);
        for(const key of Object.keys(prefs.assigned))if(prefs.assigned[key]===id)delete prefs.assigned[key];
        return;
      }
      if(assigning&&choice==='mixed')throw Error('请选择目标分组。');
      if(!assigning||choice==='new'){
        if(!name)throw Error('请输入分组名称。');
        if(prefs.groups.some(g=>g.id!==id&&g.name.toLowerCase()===name.toLowerCase()))throw Error('已有同名自定义分组。');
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
        notice(group?'已将 '+paths.length+' 个插件归入「'+group.name+'」':'已恢复自动分类');
      }
    }
    else ($('modules').querySelector('[data-section="'+CSS.escape(destination||'')+'"] .groupHeading')||$('createGroup')).focus({preventScroll:true});
  }catch(ex){$('groupError').textContent=ex.message;$('groupError').hidden=false;}
}

function moduleRow(module,favorites) {
  const path=module.Path,key=path.toLowerCase(),name=moduleName(path);
  const row=el('div','','moduleRow');row.dataset.plugin=key;
  const check=el('input','','pickPlugin');check.type='checkbox';check.setAttribute('aria-label','选择 '+name);
  check.checked=librarySelection.has(key);row.classList.toggle('picked',check.checked);
  check.onclick=e=>pickPlugin(key,e.shiftKey);
  const starred=favorites.has(key);
  const star=button((starred?'取消收藏 ':'收藏 ')+name,starred?'star-filled':'star',async()=>{
    await changeLibrary(p=>{
      if(starred)p.favorites=p.favorites.filter(v=>v!==key);
      else if(!p.favorites.includes(key))p.favorites.push(key);
    });
    focusLibraryItem(key,'.moduleStar');
  });
  star.classList.add('moduleStar');star.setAttribute('aria-pressed',String(starred));
  const load=el('button','','module');load.title=path+(module.Vendor?'\n厂家 · '+module.Vendor:'')+(module.Declaration?'\n插件声明 · '+module.Declaration:'')+'\nCtrl 点击多选，Shift 点击连续选择';
  load.append(el('span',name),el('small',key.endsWith('.dll')?'VST2':'VST3','format'));
  load.draggable=true;
  load.ondragstart=e=>{
    const keys=organizeKeys(key);
    if(keys.length===1)e.dataTransfer.setData(moduleDragType,path);
    e.dataTransfer.setData(groupDragType,JSON.stringify(keys));e.dataTransfer.effectAllowed='copy';
  };
    load.ondragend=()=>{$('chain').classList.remove('dropActive');clearInsertion($('chain').querySelector('.graphWorld'));};
  load.onclick=act(e=>multiMode||e.ctrlKey||e.shiftKey?pickPlugin(key,e.shiftKey):inspect(path,name));
  const organize=button('整理 '+name,'ellipsis',()=>groupDialog({paths:organizeKeys(key)}));organize.classList.add('groupAssign');
  row.oncontextmenu=e=>{e.preventDefault();groupDialog({paths:organizeKeys(key)});};
  row.append(check,star,load,organize);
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
    const label=byVendor?(m.Vendor?.trim().replace(/\s+/g,' ')||'未知厂家'):displayCategory(m.Category,state.categoryLanguage);
    if(term&&!moduleName(m.Path).toLowerCase().includes(term)&&!(byVendor&&label.toLowerCase().includes(term)))continue;
    const automatic=byVendor?'vendor:'+label.toLowerCase():'category:'+m.Category;
    const id=!byVendor&&groups.has(prefs.assigned[key])?prefs.assigned[key]:automatic;
    if(!groups.has(id))groups.set(id,{id,name:label,custom:false,items:[]});
    groups.get(id).items.push(m);count++;
  }
  $('moduleCount').textContent='Plugins: '+count;
  const fragment=document.createDocumentFragment();
  if(!prefs.onlyFavorites && !multiMode)appendModShelf(fragment,term);
  const ordered=[...groups.values()].sort((a,b)=>{
    if(a.custom&&b.custom)return 0;
    if(a.custom!==b.custom)return a.custom?-1:1;
    const unknown=byVendor?'vendor:未知厂家':'category:未分类';
    if(a.id===unknown)return 1;if(b.id===unknown)return -1;
    return a.name.localeCompare(b.name,byVendor||state.categoryLanguage==='zh'?'zh-CN':'en');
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
      if(!g.items.length){if(!filtering)items.append(el('p','将插件拖到此组','dropHint'));return;}
      for(const m of g.items)items.append(moduleRow(m,favorites));
    }
    if(open)fill();items.hidden=!open;
    toggle.onclick=()=>{
      const expand=items.hidden;expansion.set(expKey,expand);
      if(expand)fill();items.hidden=!expand;toggle.setAttribute('aria-expanded',String(expand));
    };
    head.append(toggle);
    if(g.custom){
      const edit=button('编辑分组 '+g.name,'ellipsis',()=>groupDialog({id:g.id}));
      edit.classList.add('editGroup');head.append(edit);allowGroupDrop(section,g.id);
    }
    section.append(head,items);fragment.append(section);
  }
  if(!count)fragment.append(empty(prefs.onlyFavorites?'star':'search',term?'没有匹配的插件':prefs.onlyFavorites?'没有收藏的插件':'Plugin Library 为空',
    term?'试试其他名称':prefs.onlyFavorites?'关闭星标过滤后，可在插件行点星收藏。':'点击 Plugin Library 右上角的刷新按钮进行增量扫描。'));
  list.replaceChildren(fragment);syncLibrarySelection();
}
function initLibrary(){
  libraryPrefs=readLibraryPrefs();
  $('libraryGrouping').onchange=act(e=>{
    const mode=e.target.value;
    return changeLibrary(p=>{p.grouping=mode;});
  });
  $('multiMode').onclick=()=>{if(multiMode)endLibrarySelection();else{multiMode=true;syncLibrarySelection();}};
  $('assignSelected').onclick=()=>groupDialog({paths:[...librarySelection]});
  $('modules').addEventListener('keydown',e=>{
    if(multiMode&&e.ctrlKey&&e.key.toLowerCase()==='a'){
      e.preventDefault();for(const key of visiblePluginKeys())librarySelection.add(key);syncLibrarySelection();
    }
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
