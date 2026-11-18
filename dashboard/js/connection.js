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
  if(len>MAX_BYTES){log(short,'err','Message over 4 KB ('+len+' bytes), skipped');return;}
  const s=buf.toString();
  if(s.length>MAX_BYTES){log(short,'err','Message over 4 KB, skipped');return;}
  if(topic==='moztrap/gateway/online'){setGw(s.trim()==='1');return;}
  let d;try{d=JSON.parse(s);}catch(e){log(short,'err','Invalid JSON ('+s.length+' bytes)');return;}
  if(!d||typeof d!=='object'||Array.isArray(d)){log(short,'err','Invalid data format');return;}
  if(topic==='moztrap/gateway/env')onEnv(d);
  else if(parts.length===3&&parts[2]==='status')onStatus(node,d);
  else if(parts.length===3&&parts[2]==='event')onEvent(node,d);
  else log(short,'','Message '+s.length+' bytes (unknown topic)');
}
$('f').addEventListener('submit',e=>{
  e.preventDefault();
  ['host','port','user'].forEach(k=>{try{localStorage.setItem('mt_'+k,$(k).value.trim());}catch(e){}});   // password is never stored
  if(client)client.end(true);
  setMqtt('wait','MQTT connecting…');gwUnknown();
  client=mqtt.connect(`wss://${$('host').value.trim()}:${$('port').value.trim()}/mqtt`,{username:$('user').value.trim(),password:$('pass').value,reconnectPeriod:3000,connectTimeout:10000});
  client.on('connect',()=>{setMqtt('on','MQTT connected');setConn(false);client.subscribe('moztrap/#');log('mqtt','on','Connected to broker · subscribed to moztrap/#');});
  client.on('reconnect',()=>setMqtt('wait','MQTT reconnecting…'));
  client.on('close',()=>{gwUnknown();if(!client.connected&&$('pMqtt').classList.contains('on'))setMqtt('off','MQTT disconnected');});
  client.on('offline',()=>{gwUnknown();setMqtt('off','MQTT disconnected');});
  client.on('error',err=>{gwUnknown();setMqtt('off','MQTT error');setConn(true);log('mqtt','err','Connection failed: '+String(err&&err.message||'error').slice(0,120));});
  client.on('message',(topic,buf)=>{
    try{onMessage(topic,buf);}
    catch(err){try{log(String(topic).split('/').slice(1).join('/').slice(0,32),'err','Invalid data format');}catch(e){}}
  });
});
setConn(true);   // not connected yet: settings open
applyTheme();
