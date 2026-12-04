'use strict';

// The native editor needs only the SVG operations used by Forge's artwork.
// Keep one tree per visible control so a moving meter never rebuilds its face.
class PanelSvgElement {
  constructor(tag){
    this.tag=tag;this.attributes={};this.children=[];
    this.classList={toggle:(name,on)=>{if(on)this.attributes.class=name;else delete this.attributes.class;}};
  }
  setAttribute(key,value){this.attributes[key]=value;}
  append(child){child.parent=this;this.children.push(child);}
  remove(){this.parent.children=this.parent.children.filter(n=>n!==this);}
  xml(){
    const attrs={...this.attributes};
    if(attrs.class==='modIndicator')return '';
    // JUCE positions SVG text on its alphabetic baseline.
    if(attrs['dominant-baseline']==='central')attrs.y+=.36*attrs['font-size'];
    for(const key of ['fill','stroke']){
      if(/^#[0-9a-f]{8}$/i.test(attrs[key])){
        attrs[key+'-opacity']=parseInt(attrs[key].slice(7),16)/255;attrs[key]=attrs[key].slice(0,7);
      }
    }
    const properties=Object.entries(attrs).map(([key,v])=>' '+key+'="'+v+'"').join('');
    // All text in these drawings is generated from numeric scales.
    return '<'+this.tag+properties+'>'+(this.textContent??'')+this.children.map(n=>n.xml()).join('')+'</'+this.tag+'>';
  }
}
const document={createElementNS:(_,tag)=>new PanelSvgElement(tag)};
const bridgeFaces=new Map();
function bridgeFaceCreate(id,c,w,h,theme){
  const svg=new PanelSvgElement('svg');
  svg.panelPaint=surfacePaint(c,theme);
  faceAttrs(svg,{xmlns:svgNS,viewBox:'0 0 '+w+' '+h,width:w,height:h});
  addSurfaceMaterials(svg,theme);
  const draw=c.type==='slider'?drawFader:c.type==='knob'?drawKnob:drawButton;
  bridgeFaces.set(id,{svg,paint:draw(svg,c,w,h)});
}
function bridgeFaceValue(id,t){
  const {svg,paint}=bridgeFaces.get(id);paint(t);return svg.xml();
}
function bridgeFaceMeter(id,reading){
  const {svg,paint}=bridgeFaces.get(id);
  paint.meter(reading);
  const group=svg.children.find(n=>n.attributes.class==='modIndicator');
  return group?group.children.map(n=>n.attributes):null;
}
function bridgeFaceRemove(id){bridgeFaces.delete(id);}
function bridgeFaderTrack(vertical,w,h){return faderTrack(vertical,w,h);}
function bridgeModTrace(model,theme){
  const svg=modTrace(model,surfacePaint({},theme));
  faceAttrs(svg,{xmlns:svgNS,width:106,height:32});
  return svg.xml();
}
