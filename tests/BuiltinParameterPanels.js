// Run inside the isolated editor fixture. The caller restores the graph and camera.
(async () => {
  const kinds=Object.keys(modKinds);
  const waveWidths={trigger:228,invert:228,textModulator:228,osc:296,sampler:300,tinySampler:210};
  const moduleActions={loom:['Strum','play',768],slide:['Pick','play',380],
    paperTrace:['Reset','refresh-cw',380],wake:['Reset','refresh-cw',350]};
  const roots={sampler:['rootNote','C4'],macroOscillator:['rootNote','C4'],operatorFm:['rootNote','C4'],
    loom:['stringRoot','C3'],slide:['stringRoot','C3'],wake:['wakeRoot','C3'],strata:['strataRoot','C4']};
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
      if(roots[kind]){
        const [key,note]=roots[kind],field=panel.querySelector('input[data-param='+key+']');
        const readout=field?.closest('.noteValue')?.querySelector('.sampleNoteName');
        const macro=kind==='macroOscillator',caption=field?.closest('.modNumber')?.querySelector('.modCaption');
        if(field?.getAttribute('aria-label')!=='Root'||(macro?caption||!field.closest('.macroStatus'):caption?.textContent!=='Root')||
           !readout||Boolean(readout.getClientRects().length)===macro||readout.textContent!==note||field.getAttribute('aria-valuetext')!==note+' · MIDI '+field.value||
           getComputedStyle(field).webkitTextFillColor!=='rgba(0, 0, 0, 0)')throw Error('Expected Root note name for '+kind);
      }
      if(['Envelopes','LFO','Shaper'].includes(modKinds[kind].group)){
        const plot=panel.querySelector('.modWave > svg,.modWave .spectrumPlot > svg');
        const minHeight=kind==='transfer'||kind==='curve'?140:100;
        if(!plot||plot.clientHeight<minHeight)throw Error('Scope is too short for '+kind);
      }
      if(waveWidths[kind]){
        const plot=panel.querySelector('.modWave > svg,.samplePlot > svg');
        if(plot?.clientWidth!==waveWidths[kind]||plot.clientHeight!==104)
          throw Error('Unexpected waveform dimensions for '+kind);
      }
      if(kind==='textModulator'){
        const row=panel.querySelector('.textSeedRow');
        const controls=[...row.querySelectorAll('.modCaption,input[data-param=seed],button')];
        const boxes=controls.map(e=>e.getBoundingClientRect()),centerY=r=>(r.top+r.bottom)/2;
        if(node.offsetWidth!==252||boxes.length!==5||boxes.some((box,i)=>Math.abs(centerY(box)-centerY(boxes[0]))>1||
           (i>0&&box.left<boxes[i-1].right)))throw Error('Text Modulator must fit Seed and its actions on one row');
        const actions=[[controls[2],'Previous Seed','undo-2'],[controls[3],'Next Seed','redo-2'],[controls[4],'Randomize Seed','dice-5']];
        for(const [button,label,glyph] of actions){
          const icon=button.querySelector('i');
          if(button.textContent||button.title!==label||button.getAttribute('aria-label')!==label||
             icon?.getAttribute('aria-hidden')!=='true'||!icon.style.getPropertyValue('--icon').includes(glyph+'.svg'))
            throw Error('Missing accessible Seed icon for '+label);
        }
      }
      if(kind==='crystal'){
        const row=panel.querySelector('.crystalPitchRow');
        const reroll=row?.querySelector('button[aria-label="Re-roll Repeat Pitches"]');
        const icon=reroll?.querySelector('i');
        if(reroll?.textContent!==''||reroll.title!=='Re-roll Repeat Pitches'||
           icon?.getAttribute('aria-hidden')!=='true'||!icon.style.getPropertyValue('--icon').includes('dice-5.svg'))
          throw Error('Missing accessible Crystal Re-roll icon');
        const ping=reroll.nextElementSibling,pingIcon=ping?.querySelector('i');
        if(!reroll.hidden||!reroll.previousElementSibling?.querySelector('[data-param=crystalRepeatPitch]')||
           ping?.getAttribute('aria-label')!=='Ping')throw Error('Crystal Re-roll must sit between Repeat Pitch and Ping in Random mode');
        if(ping.textContent||ping.title!=='Ping'||pingIcon?.getAttribute('aria-hidden')!=='true'||
           !pingIcon.style.getPropertyValue('--icon').includes('play.svg'))throw Error('Missing accessible Crystal Ping icon');
      }
      if(kind==='strata'){
        const group=panel.querySelector('.modOptions > .strataTableActions');
        const [load,reset,clear,add]=group?.querySelectorAll('button')??[];
        if(node.offsetWidth!==592||group?.childElementCount!==4||load?.title!=='Load Wavetable'||
           reset?.title!=='Use Factory Table'||!reset.hidden||!clear?.disabled||add?.disabled!==false)
          throw Error('Unexpected Strata waypoint action layout or initial state');
        const drone=panel.querySelector('.modOptions > button[data-param=strataDrone]');
        const droneIcon=drone?.firstElementChild;
        if(!drone||drone.offsetWidth!==28||drone.offsetHeight!==28||
           drone.parentElement!==group.parentElement||drone.title!=='Drone'||
           drone.getAttribute('aria-label')!=='Drone'||drone.getAttribute('aria-pressed')!=='false'||
           droneIcon?.getAttribute('aria-hidden')!=='true'||
           !droneIcon.style.getPropertyValue('--icon').includes('play.svg'))
          throw Error('Unexpected Strata Drone button or initial state');
        for(const [control,label,glyph] of [[clear,'Clear Waypoints','trash-2'],[add,'Add Waypoint','plus']]){
          const symbol=control.querySelector('i');
          if(control.offsetWidth!==28||control.offsetHeight!==28||control.textContent||control.title!==label||
             control.getAttribute('aria-label')!==label||symbol?.getAttribute('aria-hidden')!=='true'||
             !symbol.style.getPropertyValue('--icon').includes(glyph+'.svg'))throw Error('Missing square Strata '+label+' icon');
        }
      }
      if(moduleActions[kind]){
        const [label,glyph,width]=moduleActions[kind];
        const trigger=panel.querySelector('.modOptions > button[aria-label="'+label+'"]'),icon=trigger?.querySelector('i');
        const next=trigger?.nextElementSibling;
        if(node.offsetWidth!==width||trigger?.offsetWidth!==28||trigger.offsetHeight!==28||trigger.textContent||
           trigger.title!==label||icon?.getAttribute('aria-hidden')!=='true'||
           !icon.style.getPropertyValue('--icon').includes(glyph+'.svg')||Boolean(next)!==(kind==='paperTrace'))
          throw Error('Missing square '+label+' button for '+kind);
        if(kind==='wake'){
          const fields=panel.querySelector('.nodeFields:not(.bankSelector,.bankControls)');
          const form=[...fields.children].map(e=>e.querySelector('input[type=number],select'));
          if(form.map(e=>e?.dataset.param).join('|')!=='wakeRoot|wakeScale|wakeGridSize|wakeSeed'||
             form.map(e=>e.tagName).join('|')!=='INPUT|SELECT|SELECT|INPUT')throw Error('Wake must keep all four settings on one row');
          const knobs=[...panel.querySelectorAll('.modKnobs > .modDial')];
          const keys=knobs.map(knob=>knob.querySelector('input[type=number]')?.dataset.param);
          if(keys.join('|')!=='wakeRate|wakeTrail|wakeRange|wakeGateLength|wakeRespawn'||
             knobs.some(knob=>!knob.querySelector('.controlFace')))
            throw Error('Wake must place Gate Length and Respawn to the right of Range with numeric inputs');
          const grid=panel.querySelector('.modOptions > .field > select[data-param=wakeShape]');
          const wrap=grid?.parentElement.nextElementSibling,score=wrap?.nextElementSibling;
          if(wrap?.dataset.param!=='wakeWrap'||score?.dataset.param!=='wakeLifetime'||score.nextElementSibling!==trigger)
            throw Error('Wake must place Wrap Edges and Lifetime Score between Grid and Reset');
          for(const [key,caption,glyph] of [['wakeWrap','Wrap Edges','repeat-2'],['wakeLifetime','Lifetime Score','trophy']]){
            const control=panel.querySelector('.modOptions > button[data-param="'+key+'"]'),symbol=control?.querySelector('i');
            if(control?.offsetWidth!==28||control.offsetHeight!==28||control.textContent||control.title!==caption||
               control.getAttribute('aria-label')!==caption||control.getAttribute('aria-pressed')!=='false'||
               symbol?.getAttribute('aria-hidden')!=='true'||!symbol.style.getPropertyValue('--icon').includes(glyph+'.svg'))
              throw Error('Missing square Wake toggle for '+caption);
          }
          const cycle=panel.querySelector('.bankSelector select[aria-label=Cycle]');
          const row=cycle?.closest('.bankSelector'),controls=row?.querySelectorAll(':scope > :not([hidden])');
          if(controls?.length!==4||controls[0]!==cycle.parentElement||!controls[1].querySelector('select[data-param=wakeStyle1]')||
             !controls[2].querySelector('input[data-param=wakeDivision1]')||!controls[2].querySelector('.controlFace'))
            throw Error('Wake must place Cycle, Style and Division before the power toggle');
          const enable=controls[3],power=enable?.querySelector('i');
          if(enable?.dataset.param!=='wakeEnable1'||enable.offsetWidth!==28||enable.offsetHeight!==28||enable.textContent||
             enable.title!=='Cycle 1 Enable'||enable.getAttribute('aria-label')!=='Cycle 1 Enable'||
             enable.getAttribute('aria-pressed')!=='true'||power?.getAttribute('aria-hidden')!=='true'||
             !power.style.getPropertyValue('--icon').includes('power.svg'))throw Error('Missing Wake power toggle beside Style');
        }
        if(kind==='paperTrace'){
          const run=panel.querySelector('.modOptions button[data-param=traceRun]');
          const reverse=panel.querySelector('.modOptions button[data-param=traceReverse]');
          if(run?.nextElementSibling!==reverse||reverse?.nextElementSibling!==trigger)
            throw Error('Trace must place Run and Reverse before Reset');
          for(const [control,caption,glyph,pressed] of [[run,'Run','pause','true'],[reverse,'Reverse','arrow-up','false']]){
            const symbol=control.querySelector('i');
            if(control.offsetWidth!==28||control.offsetHeight!==28||control.textContent||control.title!==caption||
               control.getAttribute('aria-label')!==caption||control.getAttribute('aria-pressed')!==pressed||
               symbol?.getAttribute('aria-hidden')!=='true'||!symbol.style.getPropertyValue('--icon').includes(glyph+'.svg'))
              throw Error('Missing square Trace '+caption+' toggle');
          }
          const eraser=next.querySelector('i');
          if(next.offsetWidth!==28||next.offsetHeight!==28||next.textContent||next.title!=='Erase'||
             next.getAttribute('aria-label')!=='Erase'||next.getAttribute('aria-pressed')!=='false'||
             eraser?.getAttribute('aria-hidden')!=='true'||!eraser.style.getPropertyValue('--icon').includes('eraser.svg'))
            throw Error('Missing square Trace Erase toggle after Reset');
          const lane=panel.querySelector('.bankSelector > .field > select');
          const row=lane?.closest('.bankSelector'),actions=row?.querySelectorAll(':scope > button:not([hidden])');
          const clear=actions?.[2],trash=clear?.querySelector('i');
          if(actions?.length!==3||actions[0].dataset.param!=='traceStepped1'||actions[1].dataset.param!=='traceUnipolar1')
            throw Error('Trace must place Stepped and Unipolar between Lane and Clear Lane');
          if(clear?.offsetWidth!==28||clear.offsetHeight!==28||clear.textContent||clear.title!=='Clear Lane'||
             clear.getAttribute('aria-label')!=='Clear Lane'||trash?.getAttribute('aria-hidden')!=='true'||
             !trash.style.getPropertyValue('--icon').includes('trash-2.svg'))
            throw Error('Missing square Trace Clear Lane icon beside Lane selector');
          for(const [key,caption,glyph] of [['traceStepped1','Lane 1 Stepped','stepped'],['traceUnipolar1','Lane 1 Unipolar','unipolar']]){
            const control=row.querySelector('button[data-param="'+key+'"]'),symbol=control?.querySelector('i');
            if(control?.offsetWidth!==28||control.offsetHeight!==28||control.textContent||control.title!==caption||
               control.getAttribute('aria-label')!==caption||control.getAttribute('aria-pressed')!=='false'||
               symbol?.getAttribute('aria-hidden')!=='true'||!symbol.style.getPropertyValue('--icon').includes(glyph+'.svg'))
              throw Error('Missing square Trace toggle for '+caption);
          }
        }
      }
      if(modKinds[kind].group==='Shaper'&&kind!=='curve'){
        const toggle=panel.querySelector('.modKnobs > .shaperToggle');
        const dial=panel.querySelector('.modKnobs > .modDial');
        const buttonBox=toggle?.getBoundingClientRect(),dialBox=dial?.getBoundingClientRect();
        if(!buttonBox||!dialBox||buttonBox.right>dialBox.left||Math.abs(buttonBox.top-dialBox.top)>1)
          throw Error('Shaper toggle must share the knob row for '+kind);
        if(kind==='transfer'){
          const row=toggle.parentElement.getBoundingClientRect();
          const range=panel.querySelector('.modKnobs > .field > select[data-param=inputRange]');
          const rangeBox=range?.parentElement.getBoundingClientRect();
          if(!rangeBox||rangeBox.left<dialBox.right||Math.abs(rangeBox.top-dialBox.top)>1||
             Math.abs((dialBox.left+dialBox.right)-(row.left+row.right))>1)
            throw Error('Transfer must place Range to the right of the centered Drive knob');
        }
      }
      for(const modulation of [false,true]){
        const port=modulation?(fixed&&!sharesModulationInput(kind)?'parameter':'target'):'mapping';
        if(!node.querySelector('.port.input[data-port="'+port+'"]')||
           !(await destinationParameters(id,modulation)).some(p=>p.key==='@enabled'))
          throw Error('Missing On/Off input for '+kind);
      }
      if(sharesModulationInput(kind)&&node.querySelectorAll(':scope > .port.input[data-signal=mod]').length!==1)
        throw Error('Expected one shared modulation input for '+kind);
      for(const {key,legacy} of builtinControlCatalog[kind]??[]){
        const selector=key==='point'?'[data-point]':key==='cut'?'[data-cut]':'[data-param="'+key+'"]';
        if(!!panel.querySelector(selector)===!!legacy)throw Error(kind+' has incorrect node coverage for '+key);
      }
      if(modKinds[kind].group==='Oscillators'){
        const [octave,fine]=[...panel.querySelectorAll('.modKnobs .modDial input[type=number]')];
        if(octave?.dataset.param!=='pitchOctave'||octave.step!=='1'||octave.getAttribute('aria-label')!=='Octave (oct)'||
           fine?.dataset.param!=='pitchCents'||fine.step!=='any'||fine.getAttribute('aria-label')!=='Fine (ct)'||
           Math.abs(octave.getBoundingClientRect().top-fine.getBoundingClientRect().top)>1)
          throw Error(kind+' must put Octave and Fine side by side before the other knobs');
      }
      if(kind==='tinySampler'||kind==='utility'){
        const controls=kind==='tinySampler'?[['invertPolarity','Invert Polarity','']]:[['invertL','Invert L','L'],['invertR','Invert R','R']];
        for(const [key,label,text] of controls){
          const button=panel.querySelector('button[data-param="'+key+'"]'),icon=button?.querySelector('i');
          if(button?.textContent!==text||button.getAttribute('aria-label')!==label||!button.title||
             icon?.getAttribute('aria-hidden')!=='true'||!icon.style.getPropertyValue('--icon').includes('polarity-invert.svg'))
            throw Error('Missing accessible polarity icon for '+kind+' '+key);
        }
      }
      if(kind==='gain'){
        const fader=panel.querySelector('.sliderFace.vertical'),slider=fader?.querySelector('input[type=range]');
        const slot=fader?.querySelector('.faderSlot'),level=fader?.querySelector('.faderAudioLevel');
        if(slider?.getAttribute('aria-orientation')!=='vertical'||!slot||!level||panel.querySelector('.modDial')||
           fader.querySelectorAll('.scaleTick').length!==15||!fader.querySelector('.zeroTick'))
          throw Error('Missing VCA fader or gain scale');
        if(panel.querySelector('.verticalFader .modCaption')||slider.getAttribute('aria-label')!=='Gain (dB)'||
           panel.querySelector('input[data-param=gainDb]').getAttribute('aria-label')!=='Gain (dB)')
          throw Error('VCA gain label should be accessible without a visible caption');
        node.modPanel.showActivity(modById(id),{},true,0,{peak:.5});
        if(level.getAttribute('visibility')!=='visible'||level.getAttribute('x1')!==slot.getAttribute('x1')||
           level.getAttribute('x2')!==slot.getAttribute('x2')||level.getAttribute('y1')!==slot.getAttribute('y1'))
          throw Error('VCA meter must share the fader slot');
        node.modPanel.showActivity(null,{},false,Infinity);
        if(level.getAttribute('visibility')!=='hidden')throw Error('VCA meter must clear when idle');
      }
      if(kind==='cistern'&&(panel.querySelectorAll('.nodeFader input[type=range]').length!==9||
          panel.querySelectorAll('.modDial').length!==6||panel.querySelectorAll('button[data-param]').length!==3))
        throw Error('Expected six knobs, three switches and nine room position faders');
      const bank=panel.querySelector('.bankSelector select');
      if(bank){
        for(const option of bank.options){
          bank.value=option.value;bank.dispatchEvent(new Event('change'));
          const shown=[...panel.querySelectorAll(':is(.bankSelector,.bankControls) [data-param]')].filter(e=>e.getClientRects().length);
          if(!shown.length||shown.some(e=>!e.dataset.param.endsWith(option.value)))
            throw Error('Incorrect bank for '+kind+' '+option.value);
        }
      }
    }
  }
  selectNodes([]);
  return kinds.length;
})()
