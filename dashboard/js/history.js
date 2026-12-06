// MozTrap dashboard - History section: summary from Supabase rpc/moztrap_history() (supabase/schema.sql)
const HIST_STALE=180000;   // fetched every 60 s; older than 3 min = Supabase not answering
let lastHist=0;
const hourLbl=ms=>new Date(ms).toLocaleTimeString('en-GB',{hour:'2-digit',minute:'2-digit',hourCycle:'h23'});
const dayLbl=s=>{const d=new Date(s+'T00:00:00');return isNaN(d)?'':[d.toLocaleDateString('en-GB',{weekday:'short'}),String(d.getDate())];};   // two-line axis label
const arr=(a,n,lo,hi)=>Array.isArray(a)&&a.length===n?a.map(v=>num(v,lo,hi)):null;   // untrusted -> n numbers or null

const barOpts=unit=>(o=>{o.interaction={mode:'index',intersect:false};o.scales.y.beginAtZero=true;o.scales.y.ticks={precision:0};
  o.plugins.tooltip.callbacks={label:c=>(c.parsed.y==null?NA:c.parsed.y)+' '+unit};return o;})(baseOpts());
const cHour=new Chart($('cHour'),{type:'bar',data:{labels:[],datasets:[{data:[],borderRadius:5,borderSkipped:'start',barPercentage:.8,categoryPercentage:.9}]},
  plugins:[crosshair],options:barOpts('detections')});
const cDay=new Chart($('cDay'),{type:'bar',data:{labels:[],datasets:[{data:[],borderRadius:6,borderSkipped:'start',barPercentage:.7}]},
  options:(o=>{o.scales.x.ticks={autoSkip:false,maxRotation:0};return o;})(barOpts('detections'))});   // show all 7 days
const cEnv=new Chart($('cEnv'),{type:'line',data:{labels:[],datasets:[
    {label:'CO₂',data:[],yAxisID:'y',borderWidth:2.5,pointRadius:0,pointHoverRadius:6,tension:.35,spanGaps:true},
    {label:'Room',data:[],yAxisID:'y1',borderWidth:2,borderDash:[6,5],pointRadius:0,pointHoverRadius:6,tension:.35,spanGaps:true}]},
  plugins:[crosshair],
  options:(o=>{o.plugins.tooltip.displayColors=true;
    o.scales.y1={position:'right',grid:{drawOnChartArea:false},ticks:{}};
    o.plugins.tooltip.callbacks={label:c=>c.dataset.label+': '+(c.parsed.y==null?NA:c.datasetIndex?c.parsed.y.toFixed(1)+' °C':Math.round(c.parsed.y)+' ppm')};
    return o;})(baseOpts())});
charts.push(cHour,cDay,cEnv);

const recolorBase=recolor;
recolor=function(){   // theme colors for the history charts, then the shared recolor
  const line=css('--accent-line'),band=css('--band'),t2=css('--temp2');
  const nowIdx=cHour.data.labels.length-1;
  cHour.data.datasets[0].backgroundColor=cHour.data.labels.map((_,i)=>i===nowIdx?line:rgba(line,.55));
  cHour.data.datasets[0].hoverBackgroundColor=line;
  cDay.data.datasets[0].backgroundColor=cDay.data.labels.map((_,i)=>i===cDay.data.labels.length-1?line:band);
  cDay.data.datasets[0].hoverBackgroundColor=line;
  const [co2,rt]=cEnv.data.datasets;co2.borderColor=co2.backgroundColor=line;rt.borderColor=rt.backgroundColor=t2;
  recolorBase();
};

function onHistory(d){
  const det=arr(d.hours&&d.hours.det,24,0,1e6),start=num(d.hours&&d.hours.start,0,1e14);
  if(!det||start===null){log('history','err','Invalid history format');return;}
  lastHist=num(d.ts,0,1e14)||Date.now();

  tile('h-today',num(d.today,0,1e9),0,'since midnight (Bangkok)');
  tile('h-week',num(d.week,0,1e9),0,'detections');
  const since=num(d.since,0,1e14);
  tile('h-total',num(d.total,0,1e9),0,since?'since '+new Date(since).toLocaleDateString('en-GB',{day:'numeric',month:'short'}):'');
  const r=num(d.delivery&&d.delivery.recv,0,1e9),e=num(d.delivery&&d.delivery.exp,0,1e9);
  tile('h-deliv',e?r/e*100:null,e&&r/e<.9995?2:1,e?r+' / '+e+' packets':'no seq data yet');

  cHour.data.labels=det.map((_,i)=>hourLbl(start+i*3600000));
  cHour.data.datasets[0].data=det;
  const peak=det.reduce((b,v,i)=>v>det[b]?i:b,0);
  $('peakHour').textContent=det[peak]?'peak '+cHour.data.labels[peak]+' · '+det[peak]:'peak –';
  $('eHour').style.display=det.some(v=>v)?'none':'';
  $('eHour').firstChild.textContent='No detections in the last 24 h';

  const dd=arr(d.days&&d.days.det,7,0,1e6),dl=Array.isArray(d.days&&d.days.labels)&&d.days.labels.length===7?d.days.labels.map(s=>dayLbl(str(s,10))):null;
  cDay.data.labels=dl||[];cDay.data.datasets[0].data=dd&&dl?dd:[];
  $('eDay').style.display=dd&&dd.some(v=>v)?'none':'';
  $('eDay').firstChild.textContent='No detections in the last 7 days';

  const co2=arr(d.hours.co2,24,0,40000),rt=arr(d.hours.temp,24,-40,125);
  cEnv.data.labels=cHour.data.labels.slice();
  cEnv.data.datasets[0].data=co2||[];cEnv.data.datasets[1].data=rt||[];
  const anyEnv=(co2||[]).some(isNum)||(rt||[]).some(isNum);
  $('eEnv').style.display=anyEnv?'none':'';
  $('eEnv').firstChild.textContent='No room data in the last 24 h';

  recolor();
  log('history','',`history · today ${num(d.today,0,1e9)??NA} · 7 days ${num(d.week,0,1e9)??NA}`+(e?` · delivery ${(r/e*100).toFixed(1)}%`:''));
}

setInterval(()=>{if(lastHist)fresh($('histSeen'),lastHist,HIST_STALE);},1000);

/* ---------- Supabase: POST /rest/v1/rpc/moztrap_history with the anon (public, read-only) key ---------- */
// The anon key can only run moztrap_history() (see supabase/schema.sql), so it is fine to keep in localStorage.
const HIST_POLL_MS=60000;
let sbTimer=0;
['sbUrl','sbKey'].forEach(k=>{try{const v=localStorage.getItem('mt_'+k);if(v)$(k).value=v;}catch(e){}});
async function loadHistory(){
  const url=$('sbUrl').value.trim().replace(/\/+$/,''),key=$('sbKey').value.trim();
  if(!/^https:\/\/[a-z0-9-]+\.supabase\.co$/i.test(url)||!key){log('supabase','err','Set the Supabase project URL (https://….supabase.co) and anon key');return;}
  try{
    const r=await fetch(url+'/rest/v1/rpc/moztrap_history',{method:'POST',headers:Object.assign({'apikey':key,'Content-Type':'application/json'},key.startsWith('eyJ')?{'Authorization':'Bearer '+key}:{}),body:'{}'});
    const txt=await r.text();
    if(!r.ok){log('supabase','err','History request failed: HTTP '+r.status+' '+txt.slice(0,120));return;}
    if(txt.length>MAX_BYTES*4){log('supabase','err','History too large, skipped');return;}
    const d=JSON.parse(txt);
    if(!d||typeof d!=='object'||Array.isArray(d)){log('supabase','err','Invalid history format');return;}
    onHistory(d);
  }catch(e){log('supabase','err','History request failed: '+String(e&&e.message||e).slice(0,120));}
}
function startHistory(){clearInterval(sbTimer);loadHistory();sbTimer=setInterval(loadHistory,HIST_POLL_MS);}
$('fsb').addEventListener('submit',e=>{
  e.preventDefault();
  ['sbUrl','sbKey'].forEach(k=>{try{localStorage.setItem('mt_'+k,$(k).value.trim());}catch(err){}});
  startHistory();
});
if($('sbUrl').value&&$('sbKey').value)startHistory();   // saved settings: load history right away, no MQTT needed
