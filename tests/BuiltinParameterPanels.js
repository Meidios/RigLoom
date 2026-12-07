// Run inside the isolated editor fixture. The caller restores the graph and camera.
(async () => {
  const kinds=Object.keys(modKinds);
  for(let start=0;start<kinds.length;start+=6){
    const batch=kinds.slice(start,start+6).map(kind=>({...modDefaults(kind),id:'panel-'+kind}));
    selectNodes([]);
    await commit(p=>{
      for(const m of p.mods??[])delete p.positions[m.id];
      p.mods=batch;
      batch.forEach(({id},i)=>p.positions[id]={x:300+i*550,y:50});
    });
    for(const {kind,id} of batch){
      selectNodes([id],id);await renderParams();
      const panel=$('chain').querySelector('[data-node="'+id+'"] .modPanel');
      if(!panel||!$('params').querySelector('.modHead'))throw Error('Missing panel for '+kind);
      if($('params').querySelector('[data-param],[data-point],[data-cut],input[type=number]:not([data-mapping] *)'))
        throw Error('Component parameter in inspector for '+kind);
      const node=panel.closest('.patchNode'),fixed=inputMapping(kind);
      for(const modulation of [false,true]){
        const port=modulation?(fixed?'parameter':'target'):'mapping';
        if(!node.querySelector('.port.input[data-port="'+port+'"]')||
           !(await destinationParameters(id,modulation)).some(p=>p.key==='@enabled'))
          throw Error('Missing On/Off input for '+kind);
      }
      for(const {key} of builtinControlCatalog[kind]??[]){
        const selector=key==='point'?'[data-point]':key==='cut'?'[data-cut]':'[data-param="'+key+'"]';
        if(!panel.querySelector(selector))throw Error(kind+' has no node control for '+key);
      }
      if(kind==='cistern'&&(panel.querySelectorAll('.nodeFader input[type=range]').length!==9||
          panel.querySelectorAll('.modDial').length!==6||panel.querySelectorAll('button[data-param]').length!==3))
        throw Error('Expected six knobs, three switches and nine room position faders');
      const bank=panel.querySelector('.bankSelector select');
      if(bank){
        for(const option of bank.options){
          bank.value=option.value;bank.dispatchEvent(new Event('change'));
          const shown=[...panel.querySelectorAll('.bankControls [data-param]')].filter(e=>e.getClientRects().length);
          if(!shown.length||shown.some(e=>!e.dataset.param.endsWith(option.value)))
            throw Error('Incorrect bank for '+kind+' '+option.value);
        }
      }
    }
  }
  selectNodes([]);
  return kinds.length;
})()
