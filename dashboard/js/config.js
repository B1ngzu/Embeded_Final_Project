// MozTrap dashboard - constants and small helpers for untrusted MQTT values
const $=id=>document.getElementById(id);
const BANDS=[['100','250'],['250','350'],['350','500'],['500','650'],['650','800'],['800','1.2k'],['1.2k','2k'],['2k','4k']];   // two-line axis labels
const MOSQ_BAND=[false,false,true,true,true,false,false,false];
const SND_POINTS=30, TEMP_POINTS=300;   // 30×2 s = 60 s of sound, 300 points ≈ 10 min of temperature
const SOUND_THRESHOLD_DBFS=-30;         // dashed reference line on the sound chart (dBFS); change here to move it
const MAX_BYTES=4096, NODE_STALE=10000, ENV_STALE=15000;
const NA='Not connected', WAIT_FFT='Waiting for FFT data';
const FONT='"IBM Plex Sans Thai","IBM Plex Sans Thai Looped",system-ui,sans-serif';
const timeStr=d=>d.toLocaleTimeString('en-GB',{hourCycle:'h23',hour:'2-digit',minute:'2-digit',second:'2-digit'});
const isNum=v=>typeof v==='number'&&isFinite(v);
const clamp=(v,a,b)=>Math.max(a,Math.min(b,v));
const has=(o,k)=>Object.prototype.hasOwnProperty.call(o,k);
// untrusted MQTT field -> finite number inside [min,max], else null (counts as "not connected")
const num=(v,min,max)=>isNum(v)&&v>=min&&v<=max?v:null;
const str=(v,n)=>typeof v==='string'?v.slice(0,n):'';
const label=s=>({label:s});   // our own short strings for tile()
$('thrTxt').textContent=(SOUND_THRESHOLD_DBFS<0?'−':'')+Math.abs(SOUND_THRESHOLD_DBFS);
