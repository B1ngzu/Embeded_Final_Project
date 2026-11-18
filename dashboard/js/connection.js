// MozTrap dashboard - MQTT over WSS: connect form, client events, startup
/* ---------- MQTT ---------- */
['host','port','user'].forEach(k=>{try{const v=localStorage.getItem('mt_'+k);if(v)$(k).value=v;}catch(e){}});
let client=null;
function setMqtt(cls,txt){$('pMqtt').className='pill '+cls;$('pMqtt').textContent=txt;sdot(2,cls==='on'?'ok':cls==='wait'?'wait':'bad');}
function onMessage(topic,buf){
  lastAny=Date.now();
  const parts=String(topic).split('/'),node=(parts[1]||'?').slice(0,32),short=parts.slice(1).join('/').slice(0,32);
  flowPulse(parts[1]==='gateway'?1:0);
  const len=buf&&buf.length!==undefined?buf.length:0;
  if(len>MAX_BYTES){log(short,'err','ข้อความใหญ่เกิน 4 KB ('+len+' bytes) ไม่ประมวลผล');return;}
  const s=buf.toString();
  if(s.length>MAX_BYTES){log(short,'err','ข้อความใหญ่เกิน 4 KB ไม่ประมวลผล');return;}
  if(topic==='moztrap/gateway/online'){setGw(s.trim()==='1');return;}
  let d;try{d=JSON.parse(s);}catch(e){log(short,'err','ไม่ใช่ JSON ที่ถูกต้อง ('+s.length+' bytes)');return;}
  if(!d||typeof d!=='object'||Array.isArray(d)){log(short,'err','ข้อมูลผิดรูปแบบ');return;}
  if(topic==='moztrap/gateway/env')onEnv(d);
  else if(parts.length===3&&parts[2]==='status')onStatus(node,d);
  else if(parts.length===3&&parts[2]==='event')onEvent(node,d);
  else log(short,'','ข้อความ '+s.length+' bytes (topic ที่ไม่รู้จัก)');
}
$('f').addEventListener('submit',e=>{
  e.preventDefault();
  ['host','port','user'].forEach(k=>{try{localStorage.setItem('mt_'+k,$(k).value.trim());}catch(e){}});   // password is never stored
  if(client)client.end(true);
  setMqtt('wait','MQTT กำลังเชื่อม…');gwUnknown();
  client=mqtt.connect(`wss://${$('host').value.trim()}:${$('port').value.trim()}/mqtt`,{username:$('user').value.trim(),password:$('pass').value,reconnectPeriod:3000,connectTimeout:10000});
  client.on('connect',()=>{setMqtt('on','MQTT เชื่อมแล้ว');setConn(false);client.subscribe('moztrap/#');log('mqtt','on','เชื่อมต่อ broker แล้ว · subscribe moztrap/#');});
  client.on('reconnect',()=>setMqtt('wait','MQTT กำลังเชื่อมใหม่…'));
  client.on('close',()=>{gwUnknown();if(!client.connected&&$('pMqtt').classList.contains('on'))setMqtt('off','MQTT หลุด');});
  client.on('offline',()=>{gwUnknown();setMqtt('off','MQTT หลุด');});
  client.on('error',err=>{gwUnknown();setMqtt('off','MQTT error');setConn(true);log('mqtt','err','เชื่อมต่อไม่สำเร็จ: '+String(err&&err.message||'error').slice(0,120));});
  client.on('message',(topic,buf)=>{
    try{onMessage(topic,buf);}
    catch(err){try{log(String(topic).split('/').slice(1).join('/').slice(0,32),'err','ข้อมูลผิดรูปแบบ');}catch(e){}}
  });
});
setConn(true);   // not connected yet: settings open
applyTheme();
