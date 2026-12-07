// MozTrap dashboard - per-node state, packet loss from seq and per-topic message handlers
/* ---------- nodes: every node is tracked; the detail panel shows the selected one ---------- */
const MAX_NODES=16;    // ignore more than this many node IDs (keeps the page safe from junk topics)
const nodes=new Map(); // topic segment -> {id,nid,first,last,got,det,seen,temp,snd,lastDet}
let selNode=null;
function nodeOf(node){
  if(!nodes.has(node)){
    if(nodes.size>=MAX_NODES)return null;
    nodes.set(node,{id:node,nid:node,first:null,last:null,got:0,det:0,seen:0,temp:null,snd:null,lastDet:null});
    if(selNode===null)selectNode(node);
    log(node,'on','new node seen ('+nodes.size+' node'+(nodes.size>1?'s':'')+')');
  }
  return nodes.get(node);
}

/* ---------- packet loss from seq (per node) ---------- */
// The node numbers telemetry (/status) and detections (/event) with ONE seq counter,
// so both topics must go through trackSeq or every detection shows up as a lost packet.
const seqOf=d=>isNum(d.seq)&&Number.isInteger(d.seq)&&d.seq>=0&&d.seq<=4294967295?d.seq:null;
const lossOf=n=>{const exp=n.first===null?0:n.last-n.first+1;return {exp,lost:Math.max(0,exp-n.got)};};
function trackSeq(n,seq){
  if(seq===null)return;
  if(n.last!==null&&seq<n.last){log(n.id,'err','seq reset ('+n.last+' → '+seq+'), node rebooted');n.first=null;n.got=0;}
  if(n.first===null)n.first=seq;
  n.last=seq;n.got++;
  if(n.id===selNode)showSeq(n);
}
function showSeq(n){
  const {exp,lost}=lossOf(n);
  tile('t-loss',exp>0?lost/exp*100:null,1,exp>0?'lost '+lost+' / '+exp:'');
  tile('t-seq',n.last,0,n.last===null?'':'received '+n.got);
}
function showDet(n){tile('t-det',n.det,0,n.lastDet?'last '+n.lastDet:'since page opened');}

function selectNode(node){
  const n=nodes.get(node);if(!n)return;
  selNode=node;
  document.querySelectorAll('.nodeName').forEach(e=>e.textContent='('+n.nid+')');
  // charts and tiles restart for the newly selected node
  cSnd.data.labels=[];cSnd.data.datasets[0].data=[];cSnd.update();
  cTemp.data.labels=[];cTemp.data.datasets.forEach(s=>s.data=[]);cTemp.update();
  showSeq(n);showDet(n);
  tile('t-snd',n.snd,1);tile('t-temp',n.temp,1);if(n.pres!==undefined)tile('t-pres',n.pres===null?null:label(n.pres));
  lastStatus=n.seen;
  renderNodes();
}

// node chips above the detail panel (shown once a 2nd node appears)
function renderNodes(){
  const box=$('nodeList');if(!box)return;
  box.hidden=nodes.size<2;
  if(box.hidden)return;
  const count=document.createElement('span');count.className='ncount';count.textContent=nodes.size+' nodes';
  box.replaceChildren(count,...[...nodes.values()].map(n=>{
    const on=n.seen&&Date.now()-n.seen<=NODE_STALE,{exp,lost}=lossOf(n);
    const b=document.createElement('button');b.type='button';
    b.className='nchip '+(on?'on':'stale')+(n.id===selNode?' sel':'');
    b.setAttribute('aria-pressed',String(n.id===selNode));
    const dot=document.createElement('i');
    const name=document.createElement('b');name.textContent=n.nid;
    const info=document.createElement('span');
    info.textContent=(on?'online':'no data')+' · loss '+(exp?(lost/exp*100).toFixed(1)+'%':'–')+' · 🦟 '+n.det;
    b.append(dot,name,info);
    b.addEventListener('click',()=>selectNode(n.id));
    return b;
  }));
}
setInterval(renderNodes,2000);   // online/no data changes with time, not only with messages

/* ---------- handlers ---------- */
function onStatus(node,d){
  const nid=str(d.node_id,32)||node;
  const seq=seqOf(d);
  // FFT widgets are hidden (CSS) until the node actually sends FFT fields
  if(has(d,'peak_hz')||has(d,'mosq_ratio')||has(d,'bands'))document.body.classList.add('has-fft');
  const snd=num(d.sound_dbfs,-160,20);
  const temp=num(d.temp_c,-40,125);
  const peak=num(d.peak_hz,0,24000);
  const r=num(d.mosq_ratio,0,1);

  let msg='seq '+(seq===null?NA:seq)+' · '+lv(snd,0,'dBFS','sound');
  if(has(d,'peak_hz'))msg+=' · '+lv(peak,0,'Hz','peak');
  msg+=' · '+lv(temp,1,'°C','temp');
  const pr=d.presence, pres=pr===null||pr===undefined?null:((pr===1||pr===true)?'Yes':'No');   // LD2410C on the node
  if(has(d,'presence'))msg+=' · person '+(pres===null?NA:pres.toLowerCase());

  const n=nodeOf(node);
  if(!n){log(node,'err','too many nodes, ignored');return;}
  if(n.nid!==nid){n.nid=nid;if(node===selNode)document.querySelectorAll('.nodeName').forEach(e=>e.textContent='('+nid+')');}
  n.seen=Date.now();n.temp=temp;n.snd=snd;if(has(d,'presence'))n.pres=pres;
  trackSeq(n,seq);
  if(node!==selNode){log(node,'',msg);return;}   // other nodes: counted and listed, detail panel stays

  lastStatus=n.seen;sdot(0,'ok');
  if(seq===null)tile('t-seq',null,0,'');
  tile('t-snd',snd,1);
  $('sndBar').style.width=snd===null?'0':clamp((snd+80)/80*100,0,100)+'%';
  $('sndNow').textContent=snd===null?NA:snd.toFixed(1);$('sndNow').className=snd===null?'na':'';
  tile('t-temp',temp,1);
  if(has(d,'presence'))tile('t-pres',pres===null?null:label(pres));
  const inMosq=peak!==null&&peak>=350&&peak<=800;
  tile('t-peak',peak===null?null:Math.round(peak),0,inMosq?'✓ In mosquito range':(peak!==null?'Outside mosquito range':''));
  $('t-peak').querySelector('.sub').classList.toggle('hit',inMosq);
  tile('t-mosq',r===null?null:r*100,0);
  $('mosqBar').style.width=r===null?'0':(r*100)+'%';

  gauge(r);
  $('gSub').textContent=r===null?'Share of sound energy in 350–800 Hz':(peak!==null?'peak '+Math.round(peak)+' Hz · '+(inMosq?'in mosquito range':'outside mosquito range'):'range 350–800 Hz');

  const lbl=timeStr(new Date());
  push(cSnd,lbl,[snd===null?null:clamp(snd,-80,0)],SND_POINTS);cSnd.update();
  const anySnd=cSnd.data.datasets[0].data.some(isNum);
  $('eSnd').style.display=anySnd?'none':'';
  if(!anySnd){$('eSnd').firstChild.textContent=NA;$('eSnd').classList.add('na');}
  if(envStale())roomTemp=null;
  push(cTemp,lbl,[temp,roomTemp],TEMP_POINTS);tempScale();cTemp.update();
  $('eTemp').style.display=cTemp.data.datasets.some(d=>d.data.some(isNum))?'none':'';

  const ok=Array.isArray(d.bands)&&d.bands.length===8;
  cSpec.data.datasets[0].data=ok?d.bands.map(v=>{const b=num(v,-150,0);return b===null?null:[-100,clamp(b,-100,0)];}):BANDS.map(()=>null);
  cSpec.update();
  $('eSpec').style.display=cSpec.data.datasets[0].data.some(v=>v)?'none':'';
  $('peakTxt').textContent=peak!==null?'peak '+Math.round(peak)+' Hz':'peak –';

  log(node,'',msg);
}
function onEvent(node,d){
  const ev=str(d.event,40);
  const n=nodeOf(node);
  if(!n){log(node,'err','too many nodes, ignored');return;}
  trackSeq(n,seqOf(d));
  if(ev==='detect'){
    const c=num(d.confidence,0,1);
    n.det++;n.lastDet=timeStr(new Date())+(c!==null?' · '+Math.round(c*100)+'%':'');
    if(node===selNode)showDet(n);
    renderNodes();
    addRecent(n.nid,c);
    toast('Mosquito detected at '+n.nid+'!'+(c!==null?' confidence '+Math.round(c*100)+'%':''));
    log(node,'ev','Mosquito detected'+(c!==null?' · conf '+Math.round(c*100)+'%':''));
  }else log(node,'ev','event '+(ev||'unknown'));
}
function onEnv(d){
  lastEnv=Date.now();
  const co2=num(d.co2_ppm,0,40000),t=num(d.temp_c,-40,125),rh=num(d.rh,0,100),lux=num(d.lux,0,200000);
  tile('t-co2',co2,0);tile('t-rt',t,1);tile('t-rh',rh,0);tile('t-lux',lux,0);
  roomTemp=t;
  const parts=[],miss=[];
  co2===null?miss.push('CO₂'):parts.push('CO₂ '+co2.toFixed(0)+' ppm');
  t===null?miss.push('°C'):parts.push(t.toFixed(1)+' °C');
  rh===null?miss.push('RH'):parts.push('RH '+rh.toFixed(0)+'%');
  lux===null?miss.push('lux'):parts.push('lux '+lux.toFixed(0));
  log('gateway','env','env · '+parts.concat(miss.length?[NA+': '+miss.join(', ')]:[]).join(' · '));
}
function setGw(on){
  $('pGw').textContent='Gateway '+(on?'online':'offline');$('pGw').className='pill '+(on?'on':'off');sdot(1,on?'ok':'bad');
  log('gateway',on?'on':'off',on?'online (LWT)':'offline (LWT)');
}
function gwUnknown(){$('pGw').textContent='Gateway ?';$('pGw').className='pill';sdot(1,'');}   // LWT state unknown without a broker
