// MozTrap dashboard - packet loss from seq and per-topic message handlers
/* ---------- packet loss from seq ---------- */
let firstSeq=null,lastSeq=null,got=0,det=0;
function trackSeq(seq,src){
  if(seq===null)return;
  if(lastSeq!==null&&seq<lastSeq){log(src,'err','seq รีเซ็ต ('+lastSeq+' → '+seq+') node รีบูต');firstSeq=null;got=0;}
  if(firstSeq===null)firstSeq=seq;
  lastSeq=seq;got++;
  const exp=lastSeq-firstSeq+1,lost=Math.max(0,exp-got);
  tile('t-loss',exp>0?lost/exp*100:null,1,'หาย '+lost+' / '+exp);
  tile('t-seq',seq,0,'รับแล้ว '+got);
}

/* ---------- handlers ---------- */
let lockedNode=null;   // topic segment of the first node seen; other nodes are only logged
function onStatus(node,d){
  const nid=str(d.node_id,32)||node;
  const seq=isNum(d.seq)&&Number.isInteger(d.seq)&&d.seq>=0&&d.seq<=4294967295?d.seq:null;
  const snd=num(d.sound_dbfs,-160,20);
  const temp=num(d.temp_c,-40,125);
  const peak=num(d.peak_hz,0,24000);
  const r=num(d.mosq_ratio,0,1);

  let msg='seq '+(seq===null?NA:seq)+' · '+lv(snd,0,'dBFS','เสียง');
  if(has(d,'peak_hz'))msg+=' · '+lv(peak,0,'Hz','peak');
  msg+=' · '+lv(temp,1,'°C','อุณหภูมิ');

  if(lockedNode===null){lockedNode=node;document.querySelectorAll('.nodeName').forEach(e=>e.textContent='('+nid+')');}
  if(node!==lockedNode){log(node,'','(node อื่น ไม่แสดง) '+msg);return;}

  lastStatus=Date.now();sdot(0,'ok');
  trackSeq(seq,node);
  if(seq===null)tile('t-seq',null,0,'');
  tile('t-snd',snd,1);
  $('sndBar').style.width=snd===null?'0':clamp((snd+80)/80*100,0,100)+'%';
  $('sndNow').textContent=snd===null?NA:snd.toFixed(1);$('sndNow').className=snd===null?'na':'';
  tile('t-temp',temp,1);
  const inMosq=peak!==null&&peak>=350&&peak<=800;
  tile('t-peak',peak===null?null:Math.round(peak),0,inMosq?'✓ ในช่วงเสียงยุง':(peak!==null?'นอกช่วงยุง':''));
  $('t-peak').querySelector('.sub').classList.toggle('hit',inMosq);
  tile('t-mosq',r===null?null:r*100,0);
  $('mosqBar').style.width=r===null?'0':(r*100)+'%';

  gauge(r);
  $('gSub').textContent=r===null?'สัดส่วนพลังงานเสียงในช่วง 350–800 Hz':(peak!==null?'peak '+Math.round(peak)+' Hz · '+(inMosq?'อยู่ในช่วงยุง':'นอกช่วงยุง'):'ช่วง 350–800 Hz');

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
  if(lockedNode!==null&&node!==lockedNode){log(node,'ev','(node อื่น ไม่แสดง) '+(ev==='detect'?'ตรวจพบยุง':'event '+(ev||'ไม่ระบุ')));return;}
  if(ev==='detect'){
    const c=num(d.confidence,0,1);
    det++;tile('t-det',det,0,'ล่าสุด '+timeStr(new Date())+(c!==null?' · '+Math.round(c*100)+'%':''));
    addRecent(node,c);
    toast('ตรวจพบยุง!'+(c!==null?' confidence '+Math.round(c*100)+'%':''));
    log(node,'ev','ตรวจพบยุง'+(c!==null?' · conf '+Math.round(c*100)+'%':''));
  }else log(node,'ev','event '+(ev||'ไม่ระบุ'));
}
function onEnv(d){
  lastEnv=Date.now();
  const co2=num(d.co2_ppm,0,40000),t=num(d.temp_c,-40,125),rh=num(d.rh,0,100),lux=num(d.lux,0,200000);
  const p=d.presence;
  const pres=p===null||p===undefined?null:((p===1||p===true)?'มีคน':'ไม่มีคน');
  tile('t-co2',co2,0);tile('t-rt',t,1);tile('t-rh',rh,0);tile('t-lux',lux,0);
  tile('t-pres',pres===null?null:label(pres));
  roomTemp=t;
  const parts=[],miss=[];
  co2===null?miss.push('CO₂'):parts.push('CO₂ '+co2.toFixed(0)+' ppm');
  t===null?miss.push('°C'):parts.push(t.toFixed(1)+' °C');
  rh===null?miss.push('RH'):parts.push('RH '+rh.toFixed(0)+'%');
  lux===null?miss.push('lux'):parts.push('lux '+lux.toFixed(0));
  pres===null?miss.push('คน'):parts.push(pres);
  log('gateway','env','env · '+parts.concat(miss.length?[NA+': '+miss.join(', ')]:[]).join(' · '));
}
function setGw(on){
  $('pGw').textContent='Gateway '+(on?'ออนไลน์':'ออฟไลน์');$('pGw').className='pill '+(on?'on':'off');sdot(1,on?'ok':'bad');
  log('gateway',on?'on':'off',on?'online (LWT)':'offline (LWT)');
}
function gwUnknown(){$('pGw').textContent='Gateway ?';$('pGw').className='pill';sdot(1,'');}   // LWT state unknown without a broker
