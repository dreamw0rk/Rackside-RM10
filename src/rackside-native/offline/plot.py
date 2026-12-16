# SPDX-License-Identifier: GPL-3.0-or-later
"""Produce a portable frame-by-frame comparison of the validated pairs."""
from collections import defaultdict
import json
from pathlib import Path
import sys

def plot(root, output):
    base=Path(root)
    data={}
    group='Полный экран' if json.loads((base/'plan.json').read_text())['size']=='space' else 'Окно'
    for r in json.loads((base/'results.json').read_text())['runs']:
        name=f"{group} · {r['timing']} · пара {1+int(r['phase']>0)}"
        events=defaultdict(dict)
        for line in (base/r['name']).read_text().splitlines():
            k,i,t,v=line.split()
            events[k][int(i)]=(int(t),int(v))
        readings=[]
        for i in range(121,121+r['frames']):
            time=lambda k:events[k][i][0]
            mode=0 if i not in events['f'] or not time('f') else 1 if i not in events['y'] else 2+events['j'][i][1]
            timing=[time('v')-time('f') if mode and i in events['v'] else None,
                    time('t')-time('j') if mode>=2 else None,time('y')-time('t') if mode>=2 else None]
            readings.append([time('P')-time('R') if i in events['P'] else None,
                             time('G')-time('R') if i in events['G'] else None,
                             time('I')-events['I'][i-1][0],time('a')-time('A') if i in events['a'] else None, mode, time('P')-time('G') if i in events['P'] else None, *timing])
        data.setdefault(name,{})[r['policy']]=[readings,r['observed_fps'],*r['display_ms'][:3],r['stalls_1ms'],r.get('manual',0),r['dropped']]
    for a in data.values():
        assert [v[2] for v in a['fixed'][0]]==[v[2] for v in a['predict'][0]]
    page="""<!doctype html><html lang=ru><meta charset=utf-8>
<meta name=viewport content="width=device-width, initial-scale=1">
<title>Rackside Native · Сравнение по кадрам</title>
<style>
:root{color-scheme:dark;--muted:#aab7c9;--line:#34404f;--blue:#6de2eb;--amber:#ffc276}
*{box-sizing:border-box}body{margin:0;background:#0d131b;color:#f0f4fc;font:16px/1.5 system-ui;font-variant-numeric:tabular-nums}
main{width:min(1080px,94%);margin:40px auto}strong{color:#bed0e3;font-size:13px;letter-spacing:.08em}
h1{font-size:clamp(25px,4vw,38px);letter-spacing:-.03em;line-height:1.15;margin:.3em 0}
p{color:var(--muted);margin:10px 0 20px}select,button{max-width:100%;font:inherit;border:1px solid #556377;background:#17212e;color:inherit;padding:7px;border-radius:7px}
table{width:100%;border-collapse:collapse;text-align:right;margin:16px 0}th,td{border-bottom:1px solid var(--line);padding:8px 3px}td:first-child,th:first-child{text-align:left}
th{font-weight:500;color:var(--muted)}tr:first-child td:first-child{color:var(--blue)}tr+tr td:first-child{color:var(--amber)}
svg{display:block;width:100%;touch-action:pan-y;cursor:crosshair}input{accent-color:var(--blue);width:100%;display:block}
figure{margin:20px 0;padding:12px;background:#121b26;border:1px solid var(--line);border-radius:10px}
#detail{color:#dce5ef}small{color:var(--muted)}@media(max-width:540px){body{font-size:13px}main{margin:18px auto}figure{padding:4px}table{display:block;overflow:auto}th{min-width:55px}}
</style>
<main><strong>RACKSIDE NATIVE &nbsp; / &nbsp; 2304 × 1440 &nbsp; / &nbsp; HEVC</strong>
<h1>Задержка каждого кадра</h1>
<p>Два режима получают одинаковые кадры по одному расписанию. Выберите этап и проведите по графику, чтобы увидеть задержку кадра в миллисекундах.</p>
<label>Серия &nbsp;<select id=pick></select></label>
<label>Этап &nbsp;<select id=stage><option value="0">Приём HEVC → показ</option><option value="3">Ожидание буфера</option><option value="5">После GPU</option></select></label>
<p id=kind></p>
<table><thead><tr><th>Показ</th><th>FPS</th><th>p50, мс</th><th>p95, мс</th><th>p99, мс</th><th>Буфер &gt; 1 мс</th><th>Вызовы по прогнозу</th><th>Пропуски</th></tr></thead><tbody id=stats></tbody></table>
<figure><svg viewBox="0 0 1000 320" id=plot role=img aria-label="Задержка в миллисекундах по номеру кадра"></svg>
<input id=cursor type=range min=0 step=1 aria-label="Выбор кадра"></figure>
<button id=next>Следующий вызов по прогнозу</button><div id=detail></div>
<table><thead><tr><th>Показ</th><th>Режим</th><th>Буфер</th><th>До готовности GPU</th><th>После GPU</th><th>Всего</th></tr></thead><tbody id=point></tbody></table>
<p id=mode></p><small>Красная линия отмечает пропуск, пунктир соответствует одному периоду источника, 16,68 мс. Затенённые области показывают кадры с ручным вызовом present(). Время до готовности GPU уже включает ожидание буфера. Процентили в таблице всегда относятся ко всему пути от HEVC до показа. Сеть, HDMI, ввод и отклик пикселей в измерение не входят.</small></main>
<script>
const data=DATA_HERE;
const el=id=>document.getElementById(id), pick=el('pick'), cursor=el('cursor'), plot=el('plot');
const fmt=n=>n.toFixed(2).replace('.',','), labels=['0.4 · Сразу','0.10 · Прогноз'], colors=['#6de2eb','#ffc276'];
let trials,px,py,idx=0;
function table(id,rows){el(id).innerHTML=rows.map((r,i)=>'<tr><td>'+labels[i]+'</td>'+r.map(x=>'<td>'+x+'</td>').join('')+'</tr>').join('')}
function focusFrame(){
 const i=Number(cursor.value), row=trials.map(t=>t[0][i]), flag=row[1][4];
 el('track').setAttribute('transform','translate('+px(i)+' 0)');
 row.forEach((v,k)=>el('dot'+k).setAttribute('cy',v[idx]===null?-50:py(v[idx])));
 el('detail').textContent='Кадр №'+(121+i)+' · Интервал подачи '+fmt(row[0][2]/1000)+' мс';
 table('point',row.map(v=>[['Сразу','Оценка','По таймеру','Полпериода'][v[4]],...[v[3],v[1],v[5],v[0]].map(t=>t===null?'—':fmt(t/1000)+' мс')]));
 const [err,wait,slip]=row[1].slice(6);
 const note=flag>=2?' · План вызова через '+fmt(wait/1000)+' мс · Отклонение вызова '+fmt(slip/1000)+' мс':'';
 el('mode').textContent=(err===null?'Нет сравнимой пары прогноза и показа':'Показ относительно прогноза '+(err>0?'+':'')+fmt(err/1000)+' мс')+note;
 el('next').disabled=!trials[1][0].some(r=>r[4]>=2);

}
function draw(){
 idx=Number(el('stage').value||0);
 el('kind').textContent='Одинаковые интервалы подачи HEVC. Опрос экрана выключен.';
 const d=data[pick.value];trials=[d.fixed,d.predict];
 const last=trials[0][0].length-1, high=Math.ceil(Math.max(idx===3?1000:25000,...trials.flatMap(t=>t[0].map(v=>v[idx])))/1000);
 px=i=>58+922*i/last;py=y=>284-266*y/(high*1000);
 table('stats',trials.map(t=>[...t.slice(1,5).map(fmt),...t.slice(5)]));
 let svg='',txt=(x,y,s)=>'<text x="'+x+'" y="'+y+'" fill="#adbed0" font-size="16">'+s+'</text>';
 trials[1][0].forEach((a,i)=>{if(a[4]>=2)svg+='<rect x="'+px(i)+'" y="18" width="'+(922/last+.2)+'" height="266" fill="#624829" opacity=".5"/>'});
 for(let v=0;v<=high;v+=Math.max(1,Math.ceil(high/6)))svg+='<path d="M58 '+py(v*1000)+'h922" stroke="#334050"/>'+txt(8,py(v*1000)+5,v);
 for(let v=0;v<=4;v++){const n=Math.round(last*v/4);svg+=txt(px(n)-15,309,n+121)}
 svg+='<path d="M58 '+py(16683)+'h922" stroke="#d2dce7" stroke-dasharray="5 6"/>';
 trials.forEach((t,k)=>svg+='<polyline fill="none" stroke-width="1.35" stroke-opacity=".87" stroke="'+colors[k]+'" points="'+t[0].map((v,i)=>v[idx]===null?'':px(i)+','+py(v[idx])).join(' ')+'"/>');
 trials.forEach((t,k)=>t[0].forEach((v,i)=>{if(v[0]===null)svg+='<path stroke="#ff607e" d="M'+px(i)+' 10V284"/>'}));
 plot.innerHTML=svg+'<g id="track"><path d="M0 12V284" stroke="white"/><circle id="dot0" r="5" fill="#6de2eb"/><circle id="dot1" r="5" fill="#ffc276"/></g>';
 cursor.max=last;cursor.value=Math.max(0,trials[1][0].findIndex(r=>r[4]>=2));focusFrame();
}
Object.keys(data).forEach(name=>pick.add(new Option(name,name)));
pick.selectedIndex=0;pick.onchange=el('stage').onchange=draw;cursor.oninput=focusFrame;
plot.onpointermove=plot.onpointerdown=e=>{const r=plot.getBoundingClientRect();cursor.value=Math.round(((e.clientX-r.left)*1000/r.width-58)/922*cursor.max);focusFrame()};
el('next').onclick=()=>{const rows=trials[1][0];for(let k=1;k<=rows.length;k++){const i=(Number(cursor.value)+k)%rows.length;if(rows[i][4]>=2){cursor.value=i;break}}focusFrame()};
draw();
</script></html>"""
    Path(output).write_text(page.replace("DATA_HERE",json.dumps(data,ensure_ascii=False,separators=(',',':'))))

if __name__=='__main__':
    plot(sys.argv[1],sys.argv[2])
