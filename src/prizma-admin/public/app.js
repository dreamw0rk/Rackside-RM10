// SPDX-License-Identifier: AGPL-3.0-or-later
'use strict';
const $=id=>document.getElementById(id);
const icons={
 home:'M3 3h7v9H3z M14 3h7v5h-7z M3 16h7v5H3z M14 12h7v9h-7z',
 video:'M3 5h18v12H3z M8 21h8 M12 17v4 M9 9l3 2-3 2Z',
 access:'M15 20v-2a4 4 0 0 0-4-4H7a4 4 0 0 0-4 4v2 M9 3a4 4 0 1 0 0 8 4 4 0 1 0 0-8 M17 9l2 2 3-4',
 screen:'M5 4h14q3 0 3 3v10q0 3-3 3H5q-3 0-3-3V7q0-3 3-3Z M6 8h12 M6 12h7 M6 16h2',
 system:'M3 3h18v7H3z M3 14h18v7H3z M6 6.5h1 M6 17.5h1 M16 6.5h2 M16 17.5h2',
 refresh:'M20 10a8.2 8.2 0 1 0-1.1 6M20.5 4v6H15',
 moon:'M21 14A9 9 0 0 1 10 3a9.1 9.1 0 1 0 11 11Z',
 sun:'M16 12a4 4 0 1 0-8 0 4 4 0 1 0 8 0 M12 2v2m0 16v2M2 12h2m16 0h2M5 5l1 1m12 12 1 1M5 19l1-1M18 6l1-1',
 lock:'M6 10h12q2 0 2 2v7q0 2-2 2H6q-2 0-2-2v-7q0-2 2-2 M7 10V7a5 5 0 0 1 10 0v3 M12 14v3',
 arrow:'M4 12h16m-6-6 6 6-6 6',
 signal:'M3 12h3l3-8 5 16 3-8h4',
 network:'M7 17V4m-4 4 4-4 4 4m6-1v13m-4-4 4 4 4-4',
 clock:'M21 12a9 9 0 1 0-18 0 9 9 0 1 0 18 0 M12 7v5l3 2',
 cpu:'M5 5h14v14H5z M9 9h6v6H9z M9 3v2m6-2v2M9 19v2m6-2v2M3 9h2m-2 6h2m14-6h2m-2 6h2',
 temp:'M9 14V5a3 3 0 1 1 6 0v9a5 5 0 1 1-6 0 M12 8v9m0 1h.01',
 memory:'M3 6h18v11H3zM7 9v4m5-4v4m5-4v4M6 17v2m4-2v2m4-2v2m4-2v2',
 info:'M21 12a9 9 0 1 0-18 0 9 9 0 0 0 18 0 M12 11v5m0-9v.5',
 copy:'M9 9h11v12H9z M6 16H4V3h11v3',
 check:'M4 12l5 5L20 6',right:'M9 6l6 6-6 6'
};
const icon=n=>'<svg class="icon" viewBox="0 0 24 24" aria-hidden="true"><path d="'+icons[n]+'"/></svg>';
const nativeApp=!!window.webkit?.messageHandlers?.ownerLogin;
window.addEventListener('hashchange',()=>{if(/^#[a-zA-Z0-9_-]{43}$/.test(location.hash))location.reload()});
const integrated=nativeApp && window.prizmaDevice===true;
if(integrated)document.documentElement.dataset.prizma='mac';
if(nativeApp && !integrated){
 $('external').hidden=false;
 $('external').onclick=()=>window.webkit.messageHandlers.external.postMessage('open');
}
const pages={home:'Обзор',video:'Видео',access:'Доступ',screen:'Экран',system:'Система'};
const names={stock:'Штатная система',trial:'Пробная загрузка',daily:'Prizma OS',lab:'Стенд QEMU'};
const localized={active:'Работает',inactive:'Остановлена',activating:'Запуск',failed:'Ошибка',unknown:'Нет данных',disabled:'Выключен',enabled:'Включён',configured:'Подключён',connected:'Подключён',disconnected:'Отключён',locked:'Сигнал есть',stale:'Нет обновлений',unavailable:'Недоступен',qualifying:'Синхронизация',retry:'Повторный запуск',starting:'Запуск',off:'Нет сигнала',dvbm:'DVBM',rkcif:'RKCIF (прямой)',full:'Полный кадр',idle:'Ожидание',neutral:'Нейтральный кадр',switching:'Переключение',pending:'Ожидание захвата',view:'Просмотр',control:'Управление',none:'Нет','qualified-wide':'Широкий режим проверен','qualified-qft':'Широкий QFT проверен','qualified-fhd':'Full HD проверен','qualified-fhd120':'Full HD 120 Гц проверен','qualified-vga':'VGA проверен','compatibility-wide':'Совместимый режим','no-signal':'Нет сигнала',rechecking:'Проверяем новый сигнал',unstable:'Сигнал нестабилен','receiver-unavailable':'Приёмник недоступен','check-failed':'Ошибка проверки','fallback-no-signal':'Нет сигнала в совместимом режиме','compatibility-fhd':'Совместимый Full HD','compatibility-vga':'Совместимый VGA'};
const profiles={online60:'2304 × 1440 · 60 Гц',online5994:'2304 × 1440 · 59,94 Гц',qft60:'2304 × 1440 · QFT 60 Гц',qft5994:'2304 × 1440 · QFT 59,94 Гц',fhd120:'1920 × 1080 · 120 Гц',wide60:'Совместимый · 60 Гц',wide5994:'Совместимый · 59,94 Гц','1080p60':'1920 × 1080 · 60 Гц'};
const esc=x=>String(x??'—').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const tr=s=>Object.hasOwn(localized,s)?localized[s]:s||'—';
const fmt=(v,n=0)=>v==null||!Number.isFinite(+v)?'—':Number(v).toLocaleString('ru-RU',{maximumFractionDigits:n});
const unit=(v,s,n=0)=>fmt(v,n)==='—'?'—':fmt(v,n)+' '+s;
const dims=v=>v&&v!=='unknown'&&v!=='off'?v.replace('x',' × '):'—';
const at=t=>new Date(t).toLocaleTimeString('ru-RU',{hour12:false});
function age(t){let m=Math.floor(t/60),h=Math.floor(m/60),d=Math.floor(h/24);return (d?d+' д ':'')+(h?h%24+' ч ':'')+(m%60)+' мин';}
const stateDot=(key,text)=>'<span class="badge '+key+'"><i></i>'+esc(text)+'</span>';
const lines=(rows,cls='')=>'<dl class="'+cls+'">'+rows.map(([key,value])=>'<div class="line"><dt>'+esc(key)+'</dt><dd>'+esc(value)+'</dd></div>').join('')+'</dl>';
const link=(label,route)=>'<button class="text" data-page="'+route+'">'+label+icon('right')+'</button>';
const title=(name,html='')=>'<div class="row"><h2>'+name+'</h2>'+html+'</div>';
const notice=(message,warn=false)=>'<div class="notice'+(warn?' important':'')+'">'+icon('info')+'<div>'+esc(message)+'</div></div>';
const btn=(label,action,kind='primary',extra='')=>'<button class="'+kind+'" data-act="'+action+'" '+extra+'>'+label+'</button>';
let current='home',state=null,session='',historyRows=[],last=null,cpu=null,tx=null,rx=null,online=false,stopped=false,busy=false,requesting=false,timer=0;
const changes=[],draft={},toasts={};
let journal=null,previousJournal=null,scanning=false;
const can=op=>state?.capabilities.includes(op);
const release=s=>s.release?'Prizma OS '+s.release:names[s.system];
function collect(s){
 if(last?.boot!==s.boot||last?.system!==s.system||last?.release!==s.release){journal=previousJournal=null;last=null;historyRows=[];cpu=tx=rx=null;Object.keys(draft).forEach(k=>delete draft[k]);}
 if(last&&s.sampled>last.sampled){
  const seconds=(s.sampled-last.sampled)/1000,delta=s.cpu.map((x,i)=>x-last.cpu[i]),sum=delta.reduce((x,y)=>x+y,0);
  cpu=sum>0&&delta.length>=5?Math.max(0,Math.min(100,100*(1-(delta[3]+delta[4])/sum))):null;
  const rate=k=>s[k]!=null&&last[k]!=null&&s[k]>=last[k]?(s[k]-last[k])*8/seconds/1e6:null;
  tx=rate('tx');rx=rate('rx');
  if(seconds>65)historyRows=[];
  if(tx!=null&&rx!=null)historyRows=[...historyRows.slice(-39),{tx,rx,t:s.sampled}];
 }
 last=s;state=s;
}
function waves(){
 const paths=Array.from({length:25},(_,i)=>'<path d="M-5 '+(120+i*5.4)+' C110 '+(202-i*2.7)+', 159 '+(-56+i*8.8)+', 266 '+(67+i*4)+' S385 '+(131-i*4)+', 485 '+(16+i*3.9)+'"/>').join('');
 return '<svg class="waves" viewBox="0 0 480 232" preserveAspectRatio="none" aria-hidden="true"><defs><linearGradient id="trace"><stop stop-color="#49dcbd" stop-opacity="0"/><stop offset=".56" stop-color="#46e2bf" stop-opacity=".46"/><stop offset="1" stop-color="#99efd1" stop-opacity=".87"/></linearGradient></defs><g stroke="url(#trace)" stroke-width="1" fill="none">'+paths+'</g></svg>';
}
function signal(s){
 const stock=s.system==='stock',v=s.video;
 const mode=stock?s.stock_mode:v.mode,rate=stock?s.stock_rate:(v.rate_mhz>0?+v.rate_mhz/1000:null);
 return {stock,v,mode,rate,label:stock?'HDMI · последний режим':'Вход HDMI',resolution:mode&&mode!=='off'?dims(mode):(mode==='off'?'Нет сигнала':'Нет данных')};
}
function services(s){
 return '<dl>'+Object.entries(s.services).map(([k,v])=>'<div class="line"><dt class="mono">'+esc(k)+'</dt><dd class="state '+(v==='active'?'active':v==='failed'?'failed':'')+'"><i></i>'+esc(tr(v))+'</dd></div>').join('')+'</dl>';
}
function meter(name,symbol,val,small,percent){
 const bar=percent==null?'':'<progress class="meter" max="100" value="'+Math.max(0,Math.min(percent,100))+'" aria-label="'+name+'"></progress>';
 return '<div class="metric"><div class="iconlabel">'+name+icon(symbol)+'</div><b>'+esc(val)+'</b><small class="sub">'+esc(small)+'</small>'+bar+'</div>';
}
function stats(s){
 const ram=s.available!=null&&s.memory?100-100*s.available/s.memory:null;
 return '<div class="stats">'+meter('Процессор','cpu',unit(cpu,'%'),cpu===null?'Нужен 2-й замер':'Загрузка CPU',cpu)+meter('Температура','temp',unit(s.temperature,'°C',1),'Датчик SoC',s.temperature)+meter('Память','memory',unit(ram,'%'),ram!=null?fmt((s.memory-s.available)/1024)+' из '+fmt(s.memory/1024)+' МиБ':'Нет данных',ram)+'</div>';
}
function network(s){
 const xs=historyRows;
 let chart='<div class="empty"><p>Для графика нужны два интервала измерений.</p></div>';
 if(xs.length>1){
  const peak=Math.max(.001,...xs.flatMap(x=>[x.tx,x.rx]));
  const points=k=>xs.map(a=>[2+496*(a.t-xs[0].t)/(xs.at(-1).t-xs[0].t),94-85*a[k]/peak].map(x=>x.toFixed(2)).join(',')).join(' ');
  chart='<svg class="chart" viewBox="0 0 500 103" preserveAspectRatio="none" role="img" aria-label="Трафик интерфейса Ethernet за '+Math.round((xs.at(-1).t-xs[0].t)/1000)+' секунд"><path d="M0 9h500M0 51h500M0 94h500" stroke="var(--stroke)" stroke-dasharray="4 5" fill="none"/><polygon points="2,94 '+points('tx')+' 498,94" fill="#13b192" opacity=".11"/><polyline points="'+points('rx')+'" fill="none" stroke="#7791ea" stroke-width="2.1" stroke-linejoin="round" vector-effect="non-scaling-stroke"/><polyline points="'+points('tx')+'" stroke-linecap="round" fill="none" stroke="#13b192" stroke-width="2.4" stroke-linejoin="round" vector-effect="non-scaling-stroke"/></svg>';
 }
 const bitrate=v=>v==null?'—':v<1?unit(1000*v,'Кбит/с',1):unit(v,'Мбит/с',2);
 return '<section class="card">'+title('Сеть',s.speed?'<small>Ethernet · '+unit(s.speed,'Мбит/с')+'</small>':'')+chart+'<div class="legend"><span><i></i>Отдача <b>'+bitrate(tx)+'</b></span><span><i></i>Приём <b>'+bitrate(rx)+'</b></span></div></section>';
}
// The receiver may already have locked while the client still sees black.
function videoPhase(v){
 if(v.handoff==='closing')return 'Освобождение захвата';
 if(v.handoff==='warming')return 'Прогрев источника';
 if(v.retaining==='1')return 'Ожидание сигнала';
 return tr(v.path);
}
function videoInput(s){
 const v=s.video;
 if(s.system==='trial'||v.client==='view')return 'Только просмотр';
 if(s.input==='disabled')return 'Выключен';
 if(v.client==='idle')return 'Нет сеанса';
 if(v.input_paused==='1')return 'Приостановлен';
 if(v.client==='control'&&v.input_paused==='0'&&s.input==='enabled')return 'Разрешён';
 return 'Нет данных';
}
function videoNotice(s){
 const v=s.video;
 if(s.system==='stock'||!v.observer||v.client==='idle')return '';
 let text='';
 if(v.handoff==='closing')text='Сервер завершает предыдущий захват. До возврата видео клиент видит нейтральный кадр.';
 else if(v.handoff==='warming')text='Источник синхронизируется. Передача изображения начнётся с нового ключевого кадра.';
 else if(v.retaining==='1')text='Сервер проверяет сигнал HDMI. Кодировщик продолжает работать.';
 else if(v.input_paused==='1'&&v.mode==='off')text='Нет подтверждённого сигнала HDMI. Клиент видит нейтральный кадр.';
 if(videoInput(s)==='Приостановлен')text+=(text?' ':'')+'Ввод приостановлен. Нажатия во время паузы отбрасываются.';
 return text?notice(text,true):'';
}
function overview(s){
 const a=signal(s);const mode=a.stock?names[s.system]:release(s);
 const screen=s.screen;
 const hero='<section class="hero">'+waves()+'<div class="iconlabel">'+icon('video')+a.label+'</div><div><div class="data">'+esc(a.resolution)+'</div><div class="caption"><span>'+unit(a.rate,'Гц',2)+'</span><span>'+esc(a.stock?'GL-RM10':videoPhase(a.v))+'</span></div></div><button data-page="video">Видеосигнал '+icon('arrow')+'</button></section>';
 const sys='<section class="card compact">'+title('Устройство',link('Система','system'))+lines([['Модель','GL-RM10'],['Прошивка',mode],['Слот',s.slot],['В работе',age(s.uptime)]])+'</section>';
 const detail='<section class="card">'+title('Службы',link('Подробнее','system'))+services(s)+'</section>';
 const usb='<section class="card">'+title('Передняя панель',link('Экран','screen'))+lines([['Дисплей',screen.panel?frontState(screen):screen.size||tr(screen.dsi)],['Подсветка',unit(screen.brightness,'%')],['Касания',(screen.panel?screen.panel.touch:screen.touch)?'SPD2010':'Нет данных']])+'</section>';
 const access='<section class="card">'+title('Подключения',link('Доступ','access'))+lines([['USB',tr(s.usb.state)],['Управление',a.stock?(s.usb.driver||'—'):tr(s.input)],[a.stock?'Скорость USB':'Сеанс',a.stock?s.usb.speed:tr(a.v.client)]])+'</section>';
 const req=s.pending?'<div class="notice">'+icon('access')+'<div>Клиент '+esc(s.pending.name)+' запрашивает доступ.</div>'+link('Открыть','access')+'</div>':'';
 return req+videoNotice(s)+'<div class="grid">'+hero+sys+'</div>'+stats(s)+'<div class="pair">'+network(s)+detail+'</div><div class="pair">'+access+usb+'</div>';
}
function rangeControl(id,caption,value,min,max,step,disabled,suffix){
 const v=draft[id]??value;
 return '<div class="row"><label for="'+id+'">'+caption+'</label><output id="'+id+'Value" for="'+id+'">'+unit(v,suffix)+'</output></div><input type="range" id="'+id+'" min="'+min+'" max="'+max+'" step="'+step+'" value="'+Number(v)+'"'+(disabled?' disabled':'')+'><div class="row"><small>'+unit(min,suffix)+'</small><small>'+unit(max,suffix)+'</small></div>';
}
function firstFrame(s){
 const v=s.video;
 if(s.system==='stock'||!v.start_state||v.start_state==='idle')return '';
 const done=v.start_state==='ready',cancelled=v.start_state==='cancelled';
 const label=done?(v.client==='idle'?'Последнее подключение':'Текущий сеанс'):cancelled?'Прервано':'Ожидание';
 const delay=x=>x==='unknown'?'—':unit(Number(x)/1000,'мс',2);
 const cells=[['Первый кадр HDMI',delay(v.first_live_us)],['Чёрный кадр прогрева',delay(v.primer_us)],['Подготовка до захвата',delay(v.timing_lead_us)]];
 const notes=done?'Для каждого кадра RM10 измеряет время от согласования потока до постановки в очередь. Передача по сети, декодирование и показ на клиенте сюда не входят.':
  cancelled?'Сеанс завершился до передачи первого живого кадра.':
  v.mode==='off'?'Плата ожидает подтверждения HDMI.':'Плата готовит захват. Первый живой кадр ещё не отправлен.';
 const timing=v.timing_lead_us==='unknown'?'':' Подготовка HDMI идёт параллельно с подключением. Складывать эти интервалы нельзя.';
 return '<section class="card startup">'+title('Начало сеанса',stateDot(done?'ok':cancelled?'attention-badge':'',label))+
   '<dl class="start-grid">'+cells.map(([k,x])=>'<div><dt>'+esc(k)+'</dt><dd>'+esc(x)+'</dd></div>').join('')+
   '</dl><p class="caption">'+esc(notes+timing)+'</p></section>';
}
// The kernel ring is finite. Never turn a truncated window or a reset into
// an apparent improvement, and never compare across a change of boot ID.
function compareSamples(before,after,keys){
 if(!before)return null;
 const a=before.window,b=after.window;
 if(!a||!b||before.sampled>=after.sampled||a.first_us!==b.first_us||b.last_us<a.last_us||b.lines<a.lines)return null;
 const changes={};
 for(const key of keys){
  const n=after.counters[key]-before.counters[key];
  if(!Number.isSafeInteger(n)||n<0||n>b.lines-a.lines)return null;
  changes[key]=n;
 }
 return changes;
}
function diagnosticPanel(s){
 const stock=s.system==='stock';
 let entry='<section class="card diagnostics">'+title('Диагностика захвата',
  btn(scanning?'Проверяю…':journal?'Проверить снова':'Проверить журнал','inspect','', 'id="inspect"'));
 if(!journal)return entry+'<p>По запросу RM10 подсчитает предупреждения и ошибки в доступной части журнала ядра. На Mac поступят только числа.</p></section>';
 const j=journal.counters;
 const stats=[['csi','Ошибки CSI-2'],['vblank','Предупреждения VBlank'],['isp_timeout','Тайм-ауты ISP'],['mpp_timeout','Тайм-ауты MPP'],['reset','Сбросы кодировщика']];
 if(!stock)stats.splice(3,0,['rejected','Отказы DVBM'],['tx_error','Ошибки TX']);
 const counts=[...stats.map(([key])=>key),...(stock?[]:['starts','no_signal_samples'])];
 const changes=compareSamples(previousJournal,journal,counts);
 const changed=changes&&counts.some(k=>changes[k]>0);
 const difference=key=>changes&&changes[key]>0?'<span class="delta">+'+fmt(changes[key])+'</span>':'';
 const lastIssue=key=>{
  const us=journal.last_event_us?.[key];
  if(!Number.isSafeInteger(us)||us<0)return '';
  return '<small>'+unit(us/1e6,'с',3)+' от загрузки</small>';
 };
 const items=stats.map(([k,label])=>'<div'+((changes?changes[k]:j[k])?' class="issue"':'')+'><dt>'+esc(label)+'</dt><dd>'+fmt(j[k])+difference(k)+'</dd>'+lastIssue(k)+'</div>');
 const waits=[['irq_to_sample_us','От прерывания до замера'],['isp_wait_us','Ожидание ISP'],['cif_wait_us','Ожидание CIF']]
   .filter(([key])=>j[key]!=null).map(([key,label])=>[label,unit(j[key]/1000,'мс',3)]);
 if(!stock)items.push('<div><dt>Запуски TX</dt><dd>'+fmt(j.starts)+difference('starts')+'</dd></div>');
 let info=[];
 if(journal.last_event_us)info.push('Время под счётчиком относится к последней записи этого типа.');
 if(!stock&&j.no_signal_samples)info.push('Измерения без сигнала включают запуск и переключения HDMI ('+fmt(j.no_signal_samples)+(changes&&changes.no_signal_samples?' · +'+fmt(changes.no_signal_samples):'')+').');
 if(j.rejected||j.mpp_timeout||j.reset)info.push('Отказ задания, тайм-аут и сброс могут относиться к одному кадру.');
 if(j.irq_to_sample_us)info.push('Интервал до замера включает предусмотренную драйвером задержку.');
 const comparison=changes
  ? (changed?'Изменения с '+at(previousJournal.sampled)+' отмечены знаком «+».':'С '+at(previousJournal.sampled)+' счётчики без изменений.')
  : previousJournal?'Состав журнала изменился или не хватает отметок времени. Сравнение недоступно.':
    journal.window?'Проверьте снова, чтобы увидеть прирост счётчиков.':'В журнале нет границ для сравнения.';
 return entry+'<p class="caption">Снимок в '+esc(at(journal.sampled))+' · '+esc(release(s))+'. Доступная часть журнала ядра.</p><dl class="diag-counts'+(stock?' stock':'')+'">'+items.join('')+'</dl>'+
  '<p class="comparison">'+esc(comparison)+'</p>'+
  (waits.length?lines(waits):'')+(info.length?'<p class="caption">'+esc(info.join(' '))+'</p>':'')+'</section>';
}
async function inspectVideo(){
 if(scanning||!online||!state||busy||stopped)return;
 const boot=state.boot;
 clearTimeout(timer);scanning=busy=true;render();
 try{
  const fresh=await api('diagnostics',{boot});
  if(!stopped&&state?.boot===boot){previousJournal=journal;journal=fresh;}
 }catch(err){
  if(!stopped)message(err.message,true);
 }finally{
  scanning=busy=false;render();schedule();
  if(journal&&current==='video'&&state?.boot===boot)document.querySelector('.diagnostics')?.scrollIntoView({block:'center'});
 }
}
function videoPage(s){
 const {stock,v,mode,rate,resolution}=signal(s);
 const info=stock?notice('Штатная система сообщает последний режим HDMI. Настройки захвата и битрейта доступны при загрузке Prizma OS.'):!v.observer?notice('Служба Prizma Stream ещё не сообщила состояние.',true):'';
 let inRows=[[stock?'Последний режим':'Активная область',resolution],['Частота',unit(rate,'Гц',3)]];
 if(!stock)inRows.push(['Полный растр',dims(v.total)],['Частота пикселей',unit(v.pixel_hz/1e6,'МГц',3)],['Гашение VBlank',unit(v.vblank_us,'мкс')],['Наблюдатель',tr(v.observer)],['Проверка',tr(s.guard)]);
 const sessions=stock?network(s):'<section class="card">'+title('Передача')+lines([['Клиент',tr(v.client)],['Захват',videoPhase(v)],['Ввод в сеансе',videoInput(s)],['Целевой битрейт',v.target_kbps>0?unit(v.target_kbps,'Кбит/с'):'—'],['Кадры сеанса',fmt(v.frames)],['Ошибки захвата',fmt(v.capture_faults)],['Новые ключевые кадры',fmt(v.source_idrs)],['Поколение сигнала',fmt(v.generation)]])+'</section>';
 let output=info+videoNotice(s)+'<div class="pair"><section class="card">'+title('Сигнал HDMI',stateDot(mode&&mode!=='off'?'ok':'',stock?'Последний вход':tr(v.observer)))+lines(inRows)+'</section>'+sessions+'</div>';
 output+=firstFrame(s);
 if(can('limit')){
   output+='<section class="card">'+title('Лимит битрейта')+'<p>Ограничивает верхнюю границу потока до перезапуска службы. Фактический битрейт зависит от клиента и доступной полосы.</p><div class="form">'+rangeControl('limit','Битрейт HEVC',Number(v.limit_kbps),500,v.max_kbps==='150000'?150000:25000,100,false,'Кбит/с')+'<div class="row"><small>На плате '+unit(v.limit_kbps,'Кбит/с')+'</small>'+btn('Задать лимит','limit')+'</div></div></section>';
 }
 if(can('profile')){
   const val=draft.profile??s.profile;
   output+='<section class="card">'+title('Профиль HDMI при запуске')+'<p>Плата предложит этот режим источнику через EDID при следующей загрузке. Текущий сеанс продолжится.</p><div class="form"><label for="profile">Предпочтительный режим</label><select id="profile">'+Object.entries(profiles).map(([id,name])=>'<option value="'+id+'" '+(id===val?'selected':'')+'>'+esc(name)+'</option>').join('')+'</select><div class="row"><small>Сохранён '+esc(s.profile)+'</small>'+btn('Сохранить профиль','profile')+'</div></div></section>';
 }
 if(s.system==='trial')output+=notice('В разовой загрузке профиль EDID меняет только испытательный сценарий. Лимит действует на текущую службу.');
 if(!stock)output+='<section class="card">'+title('Восстановление сигнала')+lines([['Потери сигнала',fmt(v.losses)],['Восстановления',fmt(v.recoveries)],['С сохранением захвата',fmt(v.reused)],['Отменено быстрых возвратов',fmt(v.cancelled)],['Последний сбой наблюдателя',tr(v.last_error)],['Поколение последнего возврата',v.last_recovery_generation>0?fmt(v.last_recovery_generation):'—'],['До ключевого кадра',unit(v.last_recovery_ms,'мс')]])+'<p>Таймер на плате отсчитывает время от обнаружения потери до передачи нового ключевого кадра в очередь.</p></section>';
 return output+diagnosticPanel(s);
}
function clientId(r){return '<div class="identity"><h3>'+esc(r.name)+'</h3><span class="fp mono">'+esc(r.fingerprint)+'</span></div>'}
function accessPage(s){
 const editable=can('approve'),input=s.input==='enabled';
 let text=editable?videoNotice(s):'';
 if(s.privacy==='locked')text+=notice('На устройстве включена блокировка доступа. Новые подключения приостановлены. Снять блокировку можно на передней панели.',true);
 else if(!editable)text+=notice(s.system==='stock'?'Сейчас работает штатный KVM. Реестр клиентов Prizma появится после загрузки Prizma OS.':s.system==='trial'?'В пробной системе разрешён только просмотр. Выдача прав, сопряжение и USB-ввод в панели отключены.':'Служба сопряжения пока недоступна.');
 const usb=lines([['Контроллер USB',tr(s.usb.state)],['Режим',s.usb.driver??'—'],['Скорость',s.usb.speed??'—']]);
 text+='<section class="card">'+title('Клавиатура и мышь',s.system==='stock'?'':stateDot(input?'ok':'',tr(s.input)));
 if(can('input'))text+='<p>USB-ввод разрешается отдельно от прав клиента. Выключение останавливает службу ввода и отпускает зажатые клавиши.</p><div class="buttons about">'+btn(input?'Выключить ввод':'Включить ввод','input',input?'danger':'primary')+'</div>';
 else text+=usb;
 text+='</section>';
 if(s.system==='stock')return text+'<section class="card">'+title('Подключение к плате')+lines([['Способ доступа','SSH по ключу'],['Адрес',s.address],['Проверка устройства','Доверенный ключ SSH']])+'</section>';
 text+='<section class="card">'+title('Заявки на подключение');
 if(s.pending){
  text+='<div class="sectionline">'+clientId(s.pending);
  if(editable) text+='<div class="buttons">'+btn('Отклонить','deny','danger')+btn('Просмотр','approve-view')+(input?btn('Управление','approve-control',''):'')+'</div>';
  text+='</div>';
 }else text+='<div class="empty">'+icon('access')+'<h3>Новых заявок нет</h3><p>'+(editable?'Для сопряжения откройте Prizma на клиенте и выберите эту плату.':'Новые заявки здесь не принимаются.')+'</p></div>';
 text+='</section><section class="card">'+title('Сопряжённые клиенты','<span class="badge">'+s.clients.length+'</span>');
 if(!s.clients.length)text+='<p>У этого экземпляра Prizma OS пока нет зарегистрированных клиентов.</p>';
 s.clients.forEach((r,i)=>{
   const edit=r.role==='control'?'view':'control',key='data-client="'+i+'"';
   text+='<div class="sectionline">'+clientId(r)+'<div class="buttons">'+stateDot(r.role==='control'?'ok':'',tr(r.role));
   if(can('role')&&can('revoke'))text+=btn(edit==='view'?'Только просмотр':'Дать управление','role','',key+(edit==='control'&&!input?' disabled':''))+btn('Отозвать','revoke','danger',key);
   text+='</div></div>';
 });
 return text+'</section>';
}
function face(s){
 const a=signal(s),tag=s.video.client==='control'?'Управление':s.video.client==='view'?'Просмотр':'Состояние';
 return '<div class="facebox"><div class="face"><svg viewBox="0 0 456 180" role="img" aria-label="Предварительный макет панели по данным платы"><rect width="456" height="180" fill="#0b2128"/><path d="M30 16 16 42h10Z" fill="#6ce4bc"/><path d="M30 16 26 42h18Z" fill="#27b09e"/><g font-family="-apple-system,Arial,sans-serif" fill="#f3f9fa"><text x="55" y="38" font-size="23" font-weight="600">Prizma</text><circle cx="319" cy="30" r="5" fill="#77edbf"/><text x="334" y="36" fill="#9be9cf" font-size="16">'+tag+'</text><text x="18" y="100" font-size="41" font-weight="600">'+esc(s.address)+'</text><path d="M18 122h420" stroke="#30505a"/><text x="18" y="157" font-size="20" fill="#c3d5da">'+esc(a.resolution)+'</text><text x="438" y="157" text-anchor="end" font-size="20" fill="#8af0d2">'+unit(a.rate,'Гц',2)+'</text></g></svg></div></div>';
}
function frontState(a){
 const state=a.panel?.state;
 return {ready:'Работает',sleep:'В режиме сна',starting:'Запускается',stopped:'Служба остановлена',disconnected:'DSI неактивен',missing:'Нет телеметрии',inconsistent:'Проверка подсветки'}[state]||'Нет данных';
}
function screenPage(s){
 const a=s.screen,p=a.panel,stock=s.system==='stock';
 const valid=p?['ready','sleep'].includes(p.state):a.dsi==='connected'&&a.enabled!=='disabled';
 const label=p?frontState(a):a.enabled==='disabled'?'DSI выключен':valid?'Подключён':a.size?'Обнаружен':'Нет данных';
 const dsi=a.dsi==='connected'&&a.enabled==='enabled'?'Активен':a.enabled==='disabled'?'Выключен':tr(a.dsi);
 const touch=p?.touch?'Готов к работе':a.touch?(p?'Драйвер загружен':'SPD2010 подключён'):'Не обнаружен';
 const rows=[['Системный буфер',a.size],['Глубина цвета',unit(a.bpp,'бит')],['Интерфейс DSI',dsi],['Сенсорный ввод',touch],['Подсветка',unit(a.brightness,'%')]];
 if(p)rows.splice(1,0,['Интерфейс Prizma',p.layout]);
 const pic=p?'<div class="facebox"><img class="screen-sample" src="/front.png" alt="Образец главного экрана с кнопками Видео, Доступ и Экран" width="456" height="180"></div>':face(s);
 let output='<div class="pair"><section class="card">'+title('Передняя панель',stateDot(valid?'ok':'attention-badge',label))+lines(rows)+'</section><section class="card">'+title(p?'Главный экран Prizma':'Макет для экрана')+pic+'<p class="caption">'+(p?'Пример из прошивки 2Q.12 с демонстрационными данными. Содержимое дисплея остаётся на устройстве.':'Предпросмотр по данным платы. На физический дисплей этот макет не выводится.')+'</p></section></div>';
 if(p){
   const lock=s.privacy==='locked'?'Заблокирован':s.privacy==='open'?'Открыт':'Нет данных';
   output+='<section class="card">'+title('Служба экрана',stateDot(s.services['prizma-panel']==='active'?'ok':'attention-badge',tr(s.services['prizma-panel'])))+lines([['Перезапуски',fmt(p.restarts)],['Отрисованные кадры',fmt(p.rendered)],['Связь с видеослужбой',p.stream==null?'Нет данных':p.stream?'Есть':'Ожидание'],['Доступ к KVM',lock]])+'</section>';
   if(!valid)return output+notice('Состояние дисплея не подтверждено. Проверьте службу prizma-panel, питание DSI и подсветку.',true);
   if(!p.touch)return output+notice('Изображение подготовлено, сенсор пока недоступен. Автоматический сон отключён.',true);
   return output+notice(p.state==='sleep'?'Подсветка выключена. Первое касание только разбудит экран.':'Яркость и время до сна меняются на самой RM10 в разделе «Экран».');
 }
 if(can('brightness'))output+='<section class="card">'+title('Подсветка дисплея')+'<p>Изменяется текущая яркость экрана на устройстве. Штатная служба может восстановить своё значение после сна или перезапуска.</p><div class="form">'+rangeControl('brightness','Яркость',a.brightness,10,100,1,false,'%')+'<div class="row"><small>Сейчас '+unit(a.brightness,'%')+'</small>'+btn('Изменить яркость','brightness')+'</div></div></section>';
 return output+notice(stock?'Экраном и сенсором управляет штатная служба rm10-screen.':'В этой сборке нет данных службы экрана Prizma.');
}
function systemPage(s){
 const hist=changes.length?'<div class="history">'+changes.map(x=>'<div class="line"><span>'+esc(x.text)+'</span><time>'+esc(at(x.t))+'</time></div>').join('')+'</div>':'<p>Изменений через эту вкладку пока нет.</p>';
 return '<div class="pair"><section class="card">'+title('GL-RM10',stateDot(online?'ok':'attention-badge',online?'SSH':'Нет связи'))+lines([['Панель',integrated?'Встроенная · 0.31':'Prizma Admin 0.31'],['Прошивка',release(s)],['Версия ядра',s.kernel],['Загрузка',names[s.system]],['Слот',s.slot],['Ревизия',s.revision],['Время работы',age(s.uptime)]])+'</section><section class="card">'+title('Проводная сеть')+lines([['Адрес устройства',s.address],['MAC',s.mac],['Скорость',unit(s.speed,'Мбит/с')],['Отправлено',s.tx==null?'—':unit(s.tx/1048576,'МиБ',1)],['Получено',s.rx==null?'—':unit(s.rx/1048576,'МиБ',1)]])+'<div class="buttons about">'+btn('Копировать адрес','copy','')+'</div></section></div><section class="card">'+title('Системные службы')+services(s)+'</section><section class="card">'+title('Журнал изменений')+hist+'</section><section class="card">'+title('Сводка диагностики')+'<p>Содержит версию системы, состояние видео, экрана и служб. Адреса, ключи и сведения о клиентах исключены.</p><div class="buttons about">'+btn('Скопировать сводку','diagnose','')+'</div></section>';
}
const view={home:overview,video:videoPage,access:accessPage,screen:screenPage,system:systemPage};
function render(){
 $('title').textContent=pages[current];
 document.title=pages[current]+(integrated?' · Prizma':' · Prizma Admin');
 for(const nav of $('nav').children){
   if(nav.dataset.page===current)nav.setAttribute('aria-current','page');else nav.removeAttribute('aria-current');
   nav.classList.toggle('attention',!!state?.pending&&nav.dataset.page==='access');
 }
 $('status').className='badge '+(online?'ok':'attention-badge');
 $('status').textContent=online?'В сети':stopped?'Закрыто':'Нет связи';
 $('dot').classList.toggle('on',online);
 $('view').classList.toggle('stale',!online);
 $('logout').hidden=!session;
 $('refresh').disabled=busy||requesting||stopped;
 if(stopped||!state){
    $('view').className='stack';
    $('view').innerHTML='<section class="card lock"><img src="/mark.svg" width="42" height="42" alt=""><h2>'+(stopped?'Сеанс закрыт':'Плата недоступна')+'</h2><p>'+(stopped?(integrated?'Нажмите «Новый сеанс», чтобы продолжить.':'Откройте новую вкладку через Prizma Admin на Mac. Ссылки входа действуют одну минуту и только один раз.'):'Проверьте питание устройства, проводную сеть и доступ по SSH.')+'</p>'+(stopped?'':btn('Повторить','retry'))+'</section>';
    if(stopped&&nativeApp){
      const login=document.createElement('button');
      login.className='primary';login.textContent='Новый сеанс';
      login.onclick=()=>window.webkit.messageHandlers.ownerLogin.postMessage('open');
      $('view').querySelector('.lock').appendChild(login);
    }
    $('stamp').textContent='';$('addr').textContent=stopped?'Нет сеанса':'Нет связи';$('platform').textContent='';return;
 }
 $('addr').textContent=state.address;
 $('platform').textContent=state.system==='trial'?'Пробная '+state.release:release(state);
 $('stamp').textContent=(online?'Обновлено ':'Последние данные ')+at(state.sampled)+' · '+(state.system==='stock'?'Слот '+(state.slot||'—'):names[state.system])+' · '+state.address;
 const focus=document.activeElement?.id;
 $('view').className='stack'+(!online?' stale':'');
 $('view').innerHTML=view[current](state);
 for(const b of $('view').querySelectorAll('[data-act], input, select'))if(!online||busy)b.disabled=true;
 if(focus&&$(focus)&&$('view').contains($(focus)))$(focus).focus({preventScroll:true});
}
function message(text,fail=false){
 clearTimeout(toasts.timer);
 $('toast').hidden=false;$('toast').textContent=text;
 $('toast').classList.toggle('problem',fail);
 toasts.timer=setTimeout(()=>$('toast').hidden=true,fail?6000:3300);
}
function logout(){
 stopped=true;online=false;journal=previousJournal=null;state=last=null;session='';historyRows=[];changes.length=0;
 sessionStorage.removeItem('session');clearTimeout(timer);$('warn').hidden=true;
 $('modal').close();render();
}
async function api(path,body){
 const headers={'X-Prizma-Session':session};
 const o={method:body?'POST':'GET',headers,cache:'no-store',redirect:'error'};
 if(body){headers['Content-Type']='application/json';o.body=JSON.stringify(body);}
 const abort=new AbortController(),timeout=setTimeout(()=>abort.abort(),47000);
 try{
   const res=await fetch('/api/'+path,{...o,signal:abort.signal});
   const data=await res.json();
   if(res.status===401)logout();
   if(!res.ok)throw new Error(data.error||'Проверьте соединение с устройством.');
   return data;
 }catch(e){
   if(e instanceof TypeError||e.name==='AbortError')throw new Error(integrated?'Откройте раздел «Устройство» ещё раз.':'Локальный сервер не отвечает. Перезапустите Prizma Admin на Mac.');
   throw e;
 }finally{clearTimeout(timeout);}
}
function schedule(){
 clearTimeout(timer);
 if(!stopped&&+interval.value>0&&!document.hidden)timer=setTimeout(()=>refresh(),Number(interval.value)*1000);
}
async function refresh(force=false){
 if(stopped||busy||requesting)return;
 clearTimeout(timer);
 if($('modal').open||moving){schedule();return;}
 requesting=true;$('refresh').disabled=true;
 try{
  const snapshot=await api(force?'state?refresh=1':'state');
  if(stopped)return;
  collect(snapshot);online=true;$('warn').hidden=true;
 }catch(err){
  if(stopped)return;
  online=false;$('warn').hidden=false;$('warn').textContent=err.message;
 }finally{
  requesting=false;
  if(!$('modal').open&&!moving)render();
  schedule();
 }
}
function go(page){
 if(!Object.hasOwn(pages,page))return;
 current=page;render();window.scrollTo(0,0);
}
function ask(titleText,reason,label,danger=false,withPin=false){
 return new Promise(resolve=>{
   const box=$('modal'),input=$('pin');
   $('prompt').textContent=titleText;$('reason').textContent=reason;
   $('submit').textContent=label;$('submit').className='primary'+(danger?' danger':'');
   $('pair').hidden=!withPin;input.disabled=!withPin;input.required=withPin;input.value='';
   box.returnValue='';box.onclose=()=>{
     const answer=box.returnValue==='yes'?(withPin?input.value:true):false;
     input.value='';box.onclose=null;resolve(answer);
   };
   box.showModal();(withPin?input:$('dismiss')).focus();
 });
}
$('dismiss').onclick=()=>$('modal').close('no');
$('confirm').onsubmit=e=>{e.preventDefault();$('modal').close('yes');};
async function act(b){
 const op=b.dataset.act;
 if(op==='retry'){await refresh(true);return;}
 if(!online||busy||stopped||!state)return;
 if(op==='inspect'){await inspectVideo();return;}
 if(op==='copy'||op==='diagnose'){
    const {address,boot,clients,pending,mac,...safe}=state;
    if(journal)safe.capture={sampled:journal.sampled,counters:journal.counters,last_event_us:journal.last_event_us};
    const value=op==='copy'?address:JSON.stringify(safe,null,2);
    try{await navigator.clipboard.writeText(value);message('Скопировано');}
    catch{await ask('Скопируйте текст',value,'Готово');}
    return;
 }
 if(requesting){message('Получаю свежие данные. Повторите через секунду.');return;}
 const s=state,obj={action:op,boot:s.boot},task=s.pending;
 const r=s.clients[Number(b.dataset.client)];
 let label,desc,danger=false,withPin=false,result;
 if(op==='limit'){
    obj.value=+$('limit').value;label='Задать лимит';desc='Ограничить поток до '+unit(obj.value,'Кбит/с')+'? Изменение действует до перезапуска службы.';result='Лимит изменён на '+unit(obj.value,'Кбит/с');
 }else if(op==='profile'){
    obj.value=$('profile').value;label='Сохранить профиль';desc=profiles[obj.value]+'. Режим будет применён при следующей загрузке. Плата сейчас не перезагрузится.';result='Сохранён профиль '+obj.value;
 }else if(op==='brightness'){
    obj.value=+$('brightness').value;label='Изменить яркость';desc='Установить яркость физического экрана на '+unit(obj.value,'%')+'?';result='Яркость экрана '+unit(obj.value,'%');
 }else if(op==='input'){
    const enable=s.input!=='enabled';obj.value=enable?'enable':'disable';danger=true;label=enable?'Включить ввод':'Выключить ввод';desc=enable?'Подключить USB-клавиатуру и мышь к целевому компьютеру? Управление доступно только клиентам с соответствующими правами.':'Остановить USB-ввод для всех клиентов этого устройства?';result=enable?'USB-ввод включён':'USB-ввод отключён';
 }else if(task&&['deny','approve-control','approve-view'].includes(op)){
    obj.ticket=task.ticket;obj.fingerprint=task.fingerprint;label='Отклонить';desc='Отклонить заявку '+task.name+'?';danger=true;result='Заявка отклонена';
    if(op!=='deny'){
        obj.action='approve';obj.role=op==='approve-view'?'view':'control';danger=obj.role==='control';withPin=true;label='Разрешить';desc=task.name+' · '+tr(obj.role)+'. Сверьте отпечаток клиента. '+task.fingerprint;result='PIN передан. Ожидаем завершения сопряжения.';
    }
 }else if(r&&['role','revoke'].includes(op)){
    obj.fingerprint=r.fingerprint;danger=true;
    if(op==='revoke'){label='Отозвать доступ';desc='Удалить '+r.name+' из реестра? Активный сеанс этого клиента будет закрыт.';result='Доступ отозван';}
    else{obj.role=r.role==='view'?'control':'view';label='Изменить права';desc='Новая роль для '+r.name+' — '+tr(obj.role)+'. Текущий сеанс клиента завершится.';result='Права клиента изменены';}
 }else return;
 if(!can(obj.action))return;
 const answer=await ask(label,desc,label,danger,withPin);
 if(!answer||stopped){schedule();return;}
 if(withPin)obj.pin=answer;
 busy=true;render();
 try{
    const data=await api('change',obj);
    if(stopped)return;
    collect(data);delete draft[op];online=true;$('warn').hidden=true;
    changes.unshift({t:Date.now(),text:result});changes.length=Math.min(changes.length,12);
    message(result);
 }catch(err){message(err.message,true);}
 finally{delete obj.pin;busy=false;render();schedule();}
}
let moving=false;
$('view').addEventListener('pointerdown',e=>{if(e.target.type==='range')moving=true;});
for(const name of ['pointerup','pointercancel','blur'])window.addEventListener(name,()=>{moving=false;});
$('view').addEventListener('input',e=>{
 const {id,value}=e.target;
 if(id==='profile')draft.profile=value;
 if(id==='limit'||id==='brightness'){
   draft[id]=Number(value);$(id+'Value').textContent=unit(value,id==='limit'?'Кбит/с':'%');
 }
});
document.addEventListener('click',e=>{
 const button=e.target.closest('button');
 if(!button||button.disabled||stopped)return;
 if(button.dataset.page)go(button.dataset.page);
 if(button.dataset.act)act(button);
});
$('nav').innerHTML=Object.entries(pages).map(([key,v])=>'<button data-page="'+key+'">'+icon(key)+v+'</button>').join('');
$('local').innerHTML=icon('lock')+'Локально через SSH';
$('refresh').innerHTML=icon('refresh');$('refresh').onclick=()=>refresh(true);
$('logout').onclick=async()=>{
 if(busy||!session)return;
 if(!await ask('Завершить сеанс панели?',integrated?'Видеосеанс продолжит работать. Войти снова можно в этом окне.':'Подключения к KVM продолжат работать. Для нового входа откройте Prizma Admin на Mac.','Выйти'))return;
 try{await api('logout',{});}catch{}logout();
};
const interval=$('interval');
interval.value=localStorage.getItem('period')||'5';
interval.onchange=()=>{localStorage.setItem('period',interval.value);schedule();};
document.addEventListener('visibilitychange',()=>{if(!document.hidden&&+interval.value)refresh();else schedule();});
function theme(dark){
 document.documentElement.dataset.theme=dark?'dark':'light';$('theme').innerHTML=icon(dark?'sun':'moon');
}
const appearance=matchMedia('(prefers-color-scheme: dark)');
const applyAppearance=()=>theme(localStorage.getItem('mode')==='dark' ||
 (integrated && !localStorage.getItem('mode') && appearance.matches));
applyAppearance();
if(integrated)appearance.addEventListener('change',applyAppearance);
$('theme').onclick=()=>{const d=document.documentElement.dataset.theme!=='dark';localStorage.setItem('mode',d?'dark':'light');theme(d);};
(async()=>{
 const ticket=location.hash.slice(1);
 if(ticket)history.replaceState(null,'','/');
 try{
   if(ticket){session=(await api('session',{ticket})).token;sessionStorage.setItem('session',session);}
   else session=sessionStorage.getItem('session')||'';
   if(!session){logout();return;}
   await refresh(true);
 }catch(e){logout();message(e.message,true);}
})();
