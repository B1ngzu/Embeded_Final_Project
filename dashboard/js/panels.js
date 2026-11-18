// MozTrap dashboard - event log, recent detections, toast, freshness timers
/* ---------- event log ---------- */
function log(src,cls,msg){
  const tb=$('log');const none=tb.querySelector('tr.none');if(none)none.remove();
  const tr=document.createElement('tr');tr.className='new';
  const t=document.createElement('td');t.className='t';t.textContent=timeStr(new Date());
  const g=document.createElement('td');const sp=document.createElement('span');sp.className='tag'+(cls?' '+cls:'');
  const tg=String(src).slice(0,32);sp.textContent=tg;sp.title=tg;g.appendChild(sp);
  const m=document.createElement('td');m.className='m';m.textContent=String(msg).slice(0,200);
  tr.append(t,g,m);tb.prepend(tr);while(tb.children.length>80)tb.lastChild.remove();
  $('logCount').textContent=tb.children.length+' entries';
}
const lv=(v,dp,u,name)=>v===null?name+' '+NA:v.toFixed(dp)+' '+u;

/* ---------- recent detections + toast ---------- */
let toastT=0;
function toast(msg){$('toastTxt').textContent=msg;$('toast').classList.add('show');clearTimeout(toastT);toastT=setTimeout(()=>$('toast').classList.remove('show'),4000);}
function addRecent(node,conf){
  const ul=$('recent');$('recentEmpty').style.display='none';
  const li=document.createElement('li');li.dataset.t=Date.now();li.dataset.base=timeStr(new Date())+' · '+node;
  const b=document.createElement('span');b.className='badge b-red';
  b.innerHTML='<svg class="i"><use href="#i-bug"/></svg>';   // static markup only, no message content
  const rt=document.createElement('div');rt.className='rt';
  const h=document.createElement('b');h.textContent='Mosquito detected';
  const s=document.createElement('small');s.textContent=li.dataset.base+' · just now';
  rt.append(h,s);
  const c=document.createElement('span');c.className='conf'+(isNum(conf)?'':' na');c.textContent=isNum(conf)?Math.round(conf*100)+'%':'no confidence';
  li.append(b,rt,c);ul.prepend(li);while(ul.children.length>12)ul.lastChild.remove();
}

/* ---------- freshness ---------- */
let lastAny=0,lastStatus=0,lastEnv=0;   // lastStatus: status messages only (detect events do not count)
const ago=t=>{const s=Math.round((Date.now()-t)/1000);return s<60?s+' s ago':Math.floor(s/60)+' min ago';};
const envStale=()=>!lastEnv||Date.now()-lastEnv>ENV_STALE;
function fresh(el,last,limit){
  const stale=Date.now()-last>limit;
  el.textContent=(stale?'⚠ Connection lost · ':'● ')+'Updated '+ago(last);
  el.className='fresh '+(stale?'stale':'ok');
  return stale;
}
setInterval(()=>{
  if(lastAny)$('seen').textContent=ago(lastAny)+' ('+timeStr(new Date(lastAny))+')';
  if(lastStatus)sdot(0,fresh($('nodeSeen'),lastStatus,NODE_STALE)?'bad':'ok');
  if(lastEnv){fresh($('gwSeen'),lastEnv,ENV_STALE);if(envStale())roomTemp=null;}
  document.querySelectorAll('#recent li').forEach(li=>{li.querySelector('small').textContent=li.dataset.base+' · '+ago(+li.dataset.t);});
},1000);
