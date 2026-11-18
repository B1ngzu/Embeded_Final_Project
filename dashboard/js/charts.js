// MozTrap dashboard - Chart.js charts (sound, spectrum, temperature) and theme recolor
/* ---------- charts ---------- */
Chart.defaults.font.family=FONT;
Chart.defaults.animation=false;
const C={};   // colors re-read from CSS on theme change
const crosshair={id:'crosshair',afterDatasetsDraw(c){
  const a=c.tooltip&&c.tooltip.getActiveElements?c.tooltip.getActiveElements():[];if(!a.length||!C.fg2)return;
  const x=a[0].element.x,{top,bottom}=c.chartArea,ctx=c.ctx;
  ctx.save();ctx.setLineDash([4,4]);ctx.lineWidth=1.5;ctx.strokeStyle=C.fg2;ctx.beginPath();ctx.moveTo(x,top);ctx.lineTo(x,bottom);ctx.stroke();ctx.restore();}};
const threshold={id:'threshold',beforeDatasetsDraw(c){
  if(!C.thr)return;const y=c.scales.y.getPixelForValue(SOUND_THRESHOLD_DBFS),{left,right}=c.chartArea,ctx=c.ctx;
  ctx.save();ctx.setLineDash([7,5]);ctx.lineWidth=1.5;ctx.strokeStyle=C.thr;ctx.beginPath();ctx.moveTo(left,y);ctx.lineTo(right,y);ctx.stroke();
  ctx.fillStyle=C.thr;ctx.font='600 11px '+FONT;ctx.textAlign='right';ctx.textBaseline='bottom';
  ctx.fillText('threshold '+$('thrTxt').textContent+' dBFS',right-4,y-3);ctx.restore();}};
const mosqZone={id:'mosqZone',beforeDatasetsDraw(c){
  const xs=c.scales.x,{top,bottom}=c.chartArea,ctx=c.ctx;
  if(!xs||!C.line||!c.data.datasets[0].data.some(v=>v))return;   // no zone while there is no FFT data
  const w=(xs.getPixelForValue(1)-xs.getPixelForValue(0))/2;
  const x0=xs.getPixelForValue(2)-w,x1=xs.getPixelForValue(4)+w;
  ctx.save();ctx.fillStyle=rgba(C.line,.10);ctx.fillRect(x0,top,x1-x0,bottom-top);
  ctx.fillStyle=C.ink;ctx.font='600 11px '+FONT;ctx.textAlign='center';ctx.textBaseline='top';
  ctx.fillText('Mosquito range',(x0+x1)/2,top+4);ctx.restore();}};
const baseOpts=()=>({responsive:true,maintainAspectRatio:false,interaction:{mode:'index',intersect:false},
  plugins:{legend:{display:false},tooltip:{displayColors:false,padding:10,cornerRadius:10,borderWidth:1,titleFont:{weight:'500'},bodyFont:{weight:'600',size:13}}},
  scales:{x:{grid:{display:false},ticks:{maxTicksLimit:6,maxRotation:0,autoSkipPadding:16}},y:{grid:{}}}});

const cSnd=new Chart($('cSnd'),{type:'line',data:{labels:[],datasets:[{label:'dBFS',data:[],borderWidth:3,pointRadius:0,pointHoverRadius:7,pointHoverBorderWidth:3,tension:.4,cubicInterpolationMode:'monotone',fill:'start',
    backgroundColor:ctx=>{const ch=ctx.chart,a=ch.chartArea;if(!a||!C.line)return 'transparent';const g=ch.ctx.createLinearGradient(0,a.top,0,a.bottom);g.addColorStop(0,rgba(C.line,.45));g.addColorStop(1,rgba(C.line,0));return g;}}]},
  plugins:[threshold,crosshair],
  options:(o=>{o.scales.y.min=-80;o.scales.y.max=0;o.scales.y.ticks={stepSize:20};
    o.plugins.tooltip.callbacks={label:c=>c.parsed.y.toFixed(1)+' dBFS'};return o;})(baseOpts())});

const cSpec=new Chart($('cSpec'),{type:'bar',data:{labels:BANDS,datasets:[{data:BANDS.map(()=>null),borderRadius:6,borderSkipped:'start',barPercentage:.78,categoryPercentage:.9}]},
  plugins:[mosqZone],
  options:(o=>{o.interaction={mode:'nearest',intersect:false,axis:'x'};o.scales.y.min=-100;o.scales.y.max=0;o.scales.y.ticks={stepSize:25};
    o.scales.x.ticks={maxRotation:0,autoSkip:false,font:{size:10}};
    o.plugins.tooltip.callbacks={title:c=>BANDS[c[0].dataIndex].join('–')+' Hz',label:c=>{const r=c.raw;return r?r[1].toFixed(0)+' dB'+(MOSQ_BAND[c.dataIndex]?' · mosquito range':''):'';}};return o;})(baseOpts())});

const cTemp=new Chart($('cTemp'),{type:'line',data:{labels:[],datasets:[
    {label:'Node',data:[],borderWidth:2.5,pointRadius:0,pointHoverRadius:6,pointHoverBorderWidth:3,tension:.4,cubicInterpolationMode:'monotone',spanGaps:true},
    {label:'Room',data:[],borderWidth:2,borderDash:[6,5],pointRadius:0,pointHoverRadius:6,pointHoverBorderWidth:3,tension:.4,cubicInterpolationMode:'monotone',spanGaps:false}]},
  plugins:[crosshair],
  options:(o=>{o.plugins.tooltip.displayColors=true;o.plugins.tooltip.callbacks={label:c=>c.dataset.label+': '+(c.parsed.y==null?NA:c.parsed.y.toFixed(1)+' °C')};return o;})(baseOpts())});

const charts=[cSnd,cSpec,cTemp];
function recolor(){
  Object.assign(C,{fg:css('--fg'),fg2:css('--fg2'),muted:css('--muted'),grid:css('--grid'),line:css('--accent-line'),ink:css('--accent-ink'),
    band:css('--band'),t2:css('--temp2'),thr:css('--thr'),panel:css('--panel'),panel2:css('--panel2'),border:css('--line')});
  for(const c of charts){
    for(const ax of Object.values(c.options.scales)){ax.ticks.color=C.muted;ax.grid.color=C.grid;ax.border={color:C.grid,display:false};}
    const tt=c.options.plugins.tooltip;tt.backgroundColor=C.panel2;tt.titleColor=C.fg2;tt.bodyColor=C.fg;tt.borderColor=C.border;
  }
  const ds=cSnd.data.datasets[0];ds.borderColor=C.line;ds.pointHoverBackgroundColor=C.panel;ds.pointHoverBorderColor=C.line;
  cSpec.data.datasets[0].backgroundColor=MOSQ_BAND.map(m=>m?C.line:C.band);
  cSpec.data.datasets[0].hoverBackgroundColor=MOSQ_BAND.map(m=>m?C.line:C.muted);
  const [n,r]=cTemp.data.datasets;
  n.borderColor=n.backgroundColor=n.pointHoverBorderColor=C.line;r.borderColor=r.backgroundColor=r.pointHoverBorderColor=C.t2;
  n.pointHoverBackgroundColor=r.pointHoverBackgroundColor=C.panel;
  charts.forEach(c=>c.update());
}
if(document.fonts&&document.fonts.ready)document.fonts.ready.then(()=>charts.forEach(c=>c.update()));   // redraw canvas text once the web font is in
function push(chart,lbl,vals,max){
  chart.data.labels.push(lbl);vals.forEach((v,i)=>chart.data.datasets[i].data.push(v));
  while(chart.data.labels.length>max){chart.data.labels.shift();chart.data.datasets.forEach(d=>d.data.shift());}
}
function tempScale(){   // keep at least ~4 °C of y span so sensor noise does not look dramatic
  const all=cTemp.data.datasets.flatMap(d=>d.data).filter(isNum);
  const y=cTemp.options.scales.y;
  if(!all.length){delete y.suggestedMin;delete y.suggestedMax;return;}
  const mid=(Math.min(...all)+Math.max(...all))/2;y.suggestedMin=mid-2;y.suggestedMax=mid+2;
}
let roomTemp=null;   // latest gateway temp, merged into the temperature chart at node rate (null when env is stale)
