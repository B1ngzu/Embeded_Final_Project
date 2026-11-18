// MozTrap dashboard - sidebar nav, settings panel, theme, flow bar, tiles, gauge
/* ---------- sidebar nav ---------- */
$('navtoggle').onclick=()=>{const o=$('side').classList.toggle('open');$('navtoggle').setAttribute('aria-expanded',o);};
const navLinks=[...document.querySelectorAll('nav a')];
navLinks.forEach(a=>a.addEventListener('click',()=>{$('side').classList.remove('open');$('navtoggle').setAttribute('aria-expanded','false');}));
if('IntersectionObserver' in window){
  const io=new IntersectionObserver(es=>{es.forEach(e=>{if(e.isIntersecting)navLinks.forEach(a=>a.classList.toggle('active',a.getAttribute('href')==='#'+e.target.id));});},{rootMargin:'-30% 0px -60% 0px'});
  document.querySelectorAll('main section').forEach(s=>io.observe(s));
}

/* ---------- settings panel ---------- */
function setConn(open){$('conn').hidden=!open;$('cfgBtn').setAttribute('aria-expanded',String(open));}
$('cfgBtn').onclick=()=>setConn($('conn').hidden);

/* ---------- theme ---------- */
const THEMES=['auto','light','dark'], THEME_TH={auto:'อัตโนมัติ',light:'สว่าง',dark:'มืด'};
let theme='auto';try{theme=localStorage.getItem('mt_theme')||'auto';}catch(e){}
if(!THEMES.includes(theme))theme='auto';
function applyTheme(){
  if(theme==='auto')document.documentElement.removeAttribute('data-theme');else document.documentElement.setAttribute('data-theme',theme);
  $('themeTxt').textContent='ธีม: '+THEME_TH[theme];recolor();
}
$('theme').onclick=()=>{theme=THEMES[(THEMES.indexOf(theme)+1)%3];try{localStorage.setItem('mt_theme',theme);}catch(e){}applyTheme();};
matchMedia('(prefers-color-scheme: dark)').addEventListener('change',()=>recolor());
const css=n=>getComputedStyle(document.documentElement).getPropertyValue(n).trim();
function rgba(hex,a){const h=String(hex||'').replace('#','');if(h.length!==6)return 'transparent';const n=parseInt(h,16);return `rgba(${n>>16&255},${n>>8&255},${n&255},${a})`;}

/* ---------- flow bar ---------- */
const RM=matchMedia('(prefers-reduced-motion: reduce)');
const SEG_MS=400;   // 3 segments × 400 ms ≈ 1.2 s from Node to Web
let dotsInFlight=0;
const hotT=[],pingT=[];
function hot(i,ms){const L=$('fl-'+i);L.classList.add('hot');clearTimeout(hotT[i]);hotT[i]=setTimeout(()=>L.classList.remove('hot'),ms);}
function ping(i){const n=$('fn-'+i);n.classList.add('ping');clearTimeout(pingT[i]);pingT[i]=setTimeout(()=>n.classList.remove('ping'),250);}
function flowPulse(start){   // start: 0 = message from Node, 1 = message from Gateway
  if(document.hidden)return;
  const segs=[0,1,2].slice(start);
  ping(start);
  if(RM.matches){segs.forEach(i=>hot(i,700));ping(3);return;}   // reduced motion: simple flash, no travelling dot
  if(dotsInFlight>24)return;   // message burst: skip extra dots
  segs.forEach((i,k)=>{
    const d=document.createElement('i');d.className='fdot';d.style.animationDelay=(k*SEG_MS)+'ms';
    let done=false;const end=()=>{if(done)return;done=true;d.remove();dotsInFlight--;ping(i+1);};
    d.addEventListener('animationstart',()=>hot(i,SEG_MS+150));
    d.addEventListener('animationend',end);
    setTimeout(end,(k+1)*SEG_MS+800);   // fallback if animationend never fires
    dotsInFlight++;$('fl-'+i).appendChild(d);
  });
}
function sdot(i,cls){$('sd-'+i).className='sdot'+(cls?' '+cls:'');}

/* ---------- tiles ---------- */
function flash(t){t.classList.add('flash');requestAnimationFrame(()=>requestAnimationFrame(()=>t.classList.remove('flash')));}
// val: finite number (formatted with toFixed), label('...') for our own strings; anything else shows NA
function tile(id,val,dp,sub){
  const t=$(id),v=t.querySelector('.v');
  t.classList.remove('pending');
  let s=null;
  if(isNum(val))s=val.toFixed(dp);
  else if(val&&typeof val==='object'&&typeof val.label==='string')s=val.label;
  if(s===null){t.classList.add('na');v.textContent=NA;}
  else{t.classList.remove('na');if(v.textContent!==s){v.textContent=s;flash(t);}}
  if(sub!==undefined){const e=t.querySelector('.sub');if(e)e.textContent=sub;}
}

/* ---------- gauge (mosq_ratio only) ---------- */
function gauge(r){
  const arc=$('gArc'),gv=$('gVal');
  if(r===null){gv.className='gv pending';gv.textContent=WAIT_FFT;arc.setAttribute('stroke-dasharray','0 200');arc.style.opacity=0;return;}
  const pct=r*100;gv.className='gv';gv.textContent=Math.round(pct)+'%';
  arc.setAttribute('stroke-dasharray',pct.toFixed(1)+' 200');arc.style.opacity=pct>0.5?1:0;
}
