# SPDX-License-Identifier: AGPL-3.0-or-later
"""Local administrator actions for a single, explicitly pinned GL-RM10."""
from pathlib import Path
import ipaddress
import json
import re
import subprocess
import threading
import time

BASE = Path(__file__).resolve().parent
HOME = Path.home() / 'Library/Application Support/Prizma Admin'
READ = (BASE/'read.sh').read_text()
DIAGNOSTICS = (BASE/'diagnostics.sh').read_text()
DIAG_COUNTS = ('csi','vblank','isp_timeout','rejected','mpp_timeout','reset','tx_error',
               'starts','no_signal_samples')
DIAG_TIMES = ('irq_to_sample_us','isp_wait_us','cif_wait_us')
DIAG_WINDOW = ('first_us','last_us','lines')
DIAG_STAMPS = tuple('at_'+k for k in DIAG_COUNTS if k not in ('starts','no_signal_samples'))
START_FIELDS = ('start_state','first_live_us','primer_us','timing_lead_us')
PROFILES = ('online60','online5994','qft60','qft5994','fhd120','wide60','wide5994','1080p60')
FP = r'[a-f0-9]{64}'
TICKET = r'[a-f0-9]{8}-(?:[a-f0-9]{4}-){3}[a-f0-9]{12}'
UUID = re.compile(TICKET)
ALLOW_ROLES = ('view','control')

class DeviceError(Exception):
    def __init__(self, text, status=409):
        self.status = status
        super().__init__(text)

def require(ok, message='Некорректные параметры команды.', code=400):
    if not ok:
        raise DeviceError(message, code)

class SSH:
    def __init__(self, addr, identity, known_hosts):
        self.addr = str(ipaddress.IPv4Address(addr))
        known = Path(known_hosts).expanduser().resolve(strict=True)
        key = Path(identity).expanduser().resolve(strict=True)
        require(known.is_file() and key.is_file(), 'Проверьте файлы SSH.')
        # No password, ssh-agent, automatic host registration or forwarding.
        self.argv = ['/usr/bin/ssh','-F','/dev/null','-T','-oBatchMode=yes',
            '-oIdentitiesOnly=yes','-oIdentityAgent=none','-oStrictHostKeyChecking=yes',
            '-oGlobalKnownHostsFile=/dev/null','-oClearAllForwardings=yes',
            '-oForwardAgent=no','-oConnectTimeout=4','-oServerAliveInterval=3',
            '-oServerAliveCountMax=2','-oLogLevel=ERROR','-oUserKnownHostsFile="'+str(known)+'"',
            '-i',str(key),'root@'+self.addr]
    def __call__(self, script):
        try:
            p=subprocess.run(self.argv+['sh -se'],input=script.encode(),capture_output=True,timeout=14)
        except (OSError,subprocess.TimeoutExpired):
            raise DeviceError('Нет ответа по SSH. Проверьте питание и сеть.',503) from None
        if p.returncode:
            if b'HOST IDENTIFICATION HAS CHANGED' in p.stderr or b'Host key verification failed' in p.stderr:
                raise DeviceError('SSH не подтвердил устройство. Сверьте ключ на локальной консоли.',503)
            if p.returncode==255:
                raise DeviceError('Плата недоступна по SSH. Проверьте сеть и доступ по ключу.',503)
            if p.returncode==40:
                raise DeviceError('Эта система не поддерживается.',409)
            if p.returncode==43:
                raise DeviceError('Журнал ядра недоступен.',503)
            raise DeviceError('Устройство отклонило запрос. Обновите состояние.',409)
        require(len(p.stdout)<=32768,'Слишком большой ответ устройства.',502)
        return p.stdout.decode('utf-8','replace')

def parse_lines(text):
    data={}
    for row in text.splitlines():
        k,sep,v=row.partition('=')
        require(sep and re.fullmatch(r'[a-zA-Z0-9._-]+',k) and k not in data,
                'Не удалось прочитать состояние платы.',502)
        data[k]=v.strip()
    require(data.get('system') in ('stock','daily','trial','lab') and
            UUID.fullmatch(data.get('boot','')), 'Проверьте модель и версию системы.',502)
    return data

def uint(v,default=None):
    return int(v) if isinstance(v,str) and re.fullmatch('[0-9]{1,19}',v) else default

def diagnostics(text,boot):
    error='Не удалось проверить счётчики ядра.'
    allowed=set(DIAG_COUNTS+DIAG_TIMES+DIAG_WINDOW+DIAG_STAMPS)
    values={}
    rows=text.splitlines()
    require(rows and rows[0]=='boot='+boot,'Система сменилась. Обновите страницу.',409)
    for row in rows[1:]:
        name,eq,v=row.partition('=')
        n=uint(v)
        require(name in allowed and eq and name not in values and n is not None,error,502)
        if name in DIAG_TIMES:require(0<n<=5000000,error,502)
        elif name in ('first_us','last_us')+DIAG_STAMPS:require(n<2**53,error,502)
        else:require(n<=10000000,error,502)
        values[name]=n
    require(set(DIAG_COUNTS)<=values.keys(),error,502)
    out=dict(sampled=int(time.time()*1000),counters=values)
    # Older dmesg formats may not include parseable timestamps. Their
    # counters are useful, but cannot reliably be compared across reads.
    if set(DIAG_WINDOW) & values.keys():
        require(set(DIAG_WINDOW)<=values.keys() and values['lines']>0 and
                values['first_us']<=values['last_us'],error,502)
        out['window']={k:values.pop(k) for k in DIAG_WINDOW}
    stamps={}
    for name in DIAG_STAMPS:
        if name in values:
            key=name[3:]
            require(values[key]>0,error,502)
            stamps[key]=values.pop(name)
    if stamps:out['last_event_us']=stamps
    return out

def decode_owner(data):
    pairs=[]
    tokens=data.get('paired','').split()
    if tokens[:1]==['devices']:
        for tok in tokens[1:]:
            m=re.fullmatch('('+FP+r'):([A-Za-z0-9_.-]{1,96}):(view|control)',tok)
            require(m,'Неизвестный формат реестра клиентов.',502)
            pairs.append(dict(fingerprint=m[1],name=m[2],role=m[3]))
    task=None
    parts=data.get('ticket','').split()
    if len(parts)==4 and parts[0]=='pending' and UUID.fullmatch(parts[1]) and re.fullmatch(FP,parts[3]):
        task=dict(ticket=parts[1],name=parts[2][:96],fingerprint=parts[3])
    return pairs,task

def panel_status(data,level):
    service=data.get('service.prizma-panel')
    if not service or data['system']=='stock':
        return None
    info=dict(state='missing',restarts=uint(data.get('restarts')),touch=False)
    if service!='active':
        info['state']='starting' if service=='activating' else 'stopped'
        return info
    # Parse only the documented status file, never pass an unknown line to HTTP.
    m=re.fullmatch(r'v=1 layout=456x180 rotation=ccw touch=([01]) brightness=([0-9]{1,3}) '
        r'dark=([01]) service=([01]) mode=(off|[0-9]{3,4}x[0-9]{3,4}) '
        r'signal_generation=([0-9]{1,20}) frames=([0-9]{1,20}) rendered=([0-9]{1,20}) trial=([01])',
        data.get('front',''))
    if not m or (m[9]=='1')!=(data['system']=='trial') or int(m[2])>255 or int(m[8])==0:
        return info
    dark=m[3]=='1'
    info.update(layout='456×180',touch=m[1]=='1' and data.get('touch')=='1',
                stream=m[4]=='1',rendered=int(m[8]),mode=m[5])
    if data.get('dsi_enabled')!='enabled' or data.get('dsi')!='connected':
        info['state']='disconnected'
    elif level!=int(m[2]) or uint(data.get('actual'))!=level or (level==0)!=dark or (dark and not info['touch']):
        info['state']='inconsistent'
    else:
        info['state']='sleep' if dark else 'ready'
    return info

VIDEO_TEXT={
    'observer':{'starting','locked','stale','qualifying','off','retry','unavailable','unsupported'},
    'path':{'idle','switching','pending','neutral','dvbm','rkcif','full'},
    'client':{'idle','view','control'},
    'handoff':{'closing','warming','none'},
    'last_error':{'none','read','timeout','spawn','oversize','eof','bad-record','invalid','changed'},
}
VIDEO_NUMBERS=set('healthy rate_mhz pixel_hz vblank_us generation losses attempts faults age_ms retry_ms capture_faults source_idrs last_idr_generation recoveries last_recovery_generation last_recovery_ms input_paused retaining reused cancelled frames limit_kbps target_kbps max_kbps'.split())

def video_fields(text):
    # An SSH status extension should never introduce arbitrary text into a
    # copied support summary. Keep the known counters and enums only.
    raw={}
    duplicates=set()
    for word in text.split():
        name,sep,value=word.partition('=')
        if name in raw:duplicates.add(name)
        if sep:raw[name]=value
    view={}
    for key,value in raw.items():
        if key in duplicates:continue
        if key in VIDEO_TEXT and value in VIDEO_TEXT[key]:
            view[key]=value
        elif key in VIDEO_NUMBERS and (value=='unknown' or uint(value,2**53)<2**53):
            view[key]=value
        elif key in ('mode','total') and re.fullmatch(r'(?:unknown|off|[0-9]{3,5}x[0-9]{3,5})',value):
            view[key]=value
    phase=raw.get('start_state')
    if set(START_FIELDS) & duplicates or phase not in ('idle','waiting','ready','cancelled'):
        return view
    values=[]
    for key in START_FIELDS[1:]:
        v=raw.get(key)
        n=uint(v)
        if v!='unknown' and (n is None or n>=2**53):return view
        values.append(n)
    first,prime,lead=values
    if (phase=='ready')!=(first is not None):return view
    if phase=='idle' and any(n is not None for n in values):return view
    if first is not None and prime is not None and prime>first:return view
    if lead is not None and lead>4000000:return view
    if phase=='waiting' and view.get('client') not in ('view','control'):return view
    if phase=='cancelled' and view.get('client')!='idle':return view
    view.update({k:raw[k] for k in START_FIELDS})
    return view

def snapshot(text,address):
    data=parse_lines(text)
    pairs,ticket=decode_owner(data)
    system=data['system']
    tm=uint(data.get('temp'))
    max_level=uint(data.get('maximum'))
    level=uint(data.get('level'))
    brightness=round(100*level/max_level) if max_level and level is not None and level<=max_level else None
    privacy=data.get('privacy') if system!='stock' and data.get('privacy') in ('open','locked') else None
    video=video_fields(data.get('video','')) if system!='stock' else {}
    is_live=video.get('observer') is not None
    raw_slot=data.get('slot','')
    slot=re.search(r'(?:^| )(?:booted|running)=([A-Za-z])\b',raw_slot)
    revision=re.search(r'\brevision=([0-9]+)\b',raw_slot)
    release=re.search(r'\b2Q(?:\.\d+)?\b',data.get('release',''))
    stock=re.search(r'(\d+x\d+)p([\d.]+)',data.get('last_mode',''))
    cpu=[uint(x,0) for x in data.get('cpu','').split()[1:9]]
    uptime=data.get('uptime','0').split('.')[0].split()[0]
    control=system in ('daily','lab')
    caps=[]
    if control:
        if data.get('profile') in PROFILES:caps.append('profile')
        if data.get('input') in ('enabled','disabled'):caps.append('input')
        if is_live and data.get('paired','').split()[:1]==['devices']:
            if privacy!='locked':caps.extend(('approve','deny'))
            caps.extend(('role','revoke'))
    if is_live and system!='stock' and data.get('limit_support')=='1':caps.append('limit')
    if system=='stock' and brightness is not None and data.get('light_control')=='1' and max_level==255:
        caps.append('brightness')
    return dict(system=system,boot=data['boot'],address=address,kernel=data.get('kernel',''),
        release=release[0] if release else None,slot=slot[1].upper() if slot else None,
        revision=revision[1] if revision else None,temperature=round(tm/1000,1) if tm is not None else None,
        uptime=uint(uptime,0),memory=uint(data.get('memory')),available=uint(data.get('available')),
        rx=uint(data.get('rx')),tx=uint(data.get('tx')),speed=uint(data.get('speed')),cpu=cpu,
        mac=data.get('mac'),screen=dict(size=data.get('screen','').replace(',','×') or None,
            bpp=uint(data.get('screen_bpp')),dsi=data.get('dsi'),brightness=brightness,
            sensor=data.get('sensor'),touch=data.get('touch')=='1',enabled=data.get('dsi_enabled'),
            panel=panel_status(data,level)),
        usb=dict(state=data.get('usb'),driver=data.get('function'),speed=data.get('usb_speed')),
        services={k[8:]:v for k,v in data.items() if k.startswith('service.')},
        input=data.get('input'),guard=data.get('guard'),profile=data.get('profile'),privacy=privacy,
        video=video,stock_mode=stock[1] if stock else None,stock_rate=stock[2] if stock else None,
        clients=pairs,pending=ticket,capabilities=caps)

def build_command(s,request):
    require(isinstance(request,dict))
    op=request.get('action')
    require(request.get('boot')==s['boot'],'Система сменилась. Обновите страницу.',409)
    require(op in s['capabilities'],'Команда недоступна в этом режиме.',403)
    # Recheck the boot ID on the same connection as the action. Every command
    # is fixed, and values are bounded before ever entering the SSH input.
    script="set -eu\ntest \"$(cat /proc/sys/kernel/random/boot_id)\" = "+s['boot']+"\n"
    allowed={'action','boot'}
    value=request.get('value')
    if op=='brightness':
        require(type(value) is int and 10<=value<=100)
        allowed.add('value')
        script+='test "$(uname -r)" = 6.12.69-rm10-slice1\n'
        script+='test "$(cat /sys/class/backlight/backlight/max_brightness)" = 255\n'
        script+='echo '+str((value*255+50)//100)+' > /sys/class/backlight/backlight/brightness\n'
    else:
        script+='test -f /etc/prizma-daily-release\ngrep -qw prizma.daily /proc/cmdline\n'
        if op!='limit':
            script+='if grep -qw prizma.hid-trial /proc/cmdline; then exit 1; fi\n'
        if op=='limit':
            require(type(value) is int and 500<=value<=(150000 if s['video'].get('max_kbps')=='150000' else 25000))
            allowed.add('value')
            script+='prizma-owner limit '+str(value)+'\n'
        elif op=='profile':
            require(value in PROFILES)
            allowed.add('value')
            script+='prizma-display '+value+'\n'
        elif op=='input':
            require(value in ('enable','disable'))
            allowed.add('value')
            script+='prizma-input '+value+'\n'
        else:
            role=request.get('role','view')
            if op in ('approve','role'):
                require(role in ALLOW_ROLES)
                require(role!='control' or s['input']=='enabled','Сначала включите USB-ввод.',409)
                allowed.add('role')
            if op in ('approve','deny'):
                pending=s['pending']
                require(pending and request.get('ticket')==pending['ticket'] and
                    request.get('fingerprint')==pending['fingerprint'],'Заявка уже изменилась.',409)
                allowed.update(('ticket','fingerprint'))
                if op=='approve':
                    pin=request.get('pin')
                    require(isinstance(pin,str) and re.fullmatch('[0-9]{4}',pin),'Нужен четырёхзначный PIN.')
                    allowed.add('pin')
                    script+="printf '%s\\n' '"+pin+"' | prizma-owner approve "+pending['ticket']+' '+role+'\n'
                else:script+='prizma-owner deny '+pending['ticket']+'\n'
            elif op in ('role','revoke'):
                fp=request.get('fingerprint')
                require(isinstance(fp,str) and re.fullmatch(FP,fp) and
                    any(r['fingerprint']==fp for r in s['clients']),'Список клиентов изменился.',409)
                allowed.add('fingerprint')
                script+=('prizma-owner set '+fp+' '+role if op=='role' else 'prizma-owner revoke '+fp)+'\n'
            else:raise DeviceError('Команда не найдена.',404)
    require(allowed==set(request))
    return script

class Device:
    def __init__(self,transport,addr):
        self.transport=transport
        self.address=addr
        self.lock=threading.Lock()
        self.current=None
        self.last=0
    @classmethod
    def configured(cls,config=HOME/'device.json'):
        c=json.loads(config.read_text())
        link=SSH(c['address'],c['identity'],c['known_hosts'])
        return cls(link,link.addr)
    def _read(self,force):
        if not force and self.current and time.monotonic()-self.last<1.6:
            return self.current
        self.current=None
        result=snapshot(self.transport(READ),self.address)
        self.last=time.monotonic()
        result['sampled']=int(time.time()*1000)
        self.current=result
        return result
    def read(self,force=False):
        with self.lock:return self._read(force)
    def diagnostics(self,request):
        require(isinstance(request,dict) and set(request)=={'boot'})
        boot=request['boot']
        require(isinstance(boot,str) and UUID.fullmatch(boot))
        with self.lock:
            return diagnostics(self.transport(DIAGNOSTICS),boot)
    def change(self,request):
        with self.lock:
            state=self._read(True)
            script=build_command(state,request)
            self.current=None
            answer=self.transport(script).strip()
            op=request['action']
            require(answer=='ok' if op in ('approve','deny','role','revoke','limit') else
                    answer.startswith('Next boot EDID ') if op=='profile' else True,
                    'Плата не подтвердила команду. Обновите состояние.',409)
            changed=self._read(True)
            require(changed['boot']==state['boot'],'Плата перезагрузилась во время запроса.',409)
            value=request.get('value')
            if op=='limit':ok=uint(changed['video'].get('limit_kbps'))==value
            elif op=='profile':ok=changed['profile']==value
            elif op=='input':ok=changed['input']==('enabled' if value=='enable' else 'disabled')
            elif op=='brightness':ok=changed['screen']['brightness']==value
            elif op=='role':ok=any(c['fingerprint']==request['fingerprint'] and c['role']==request['role'] for c in changed['clients'])
            elif op=='revoke':ok=not any(c['fingerprint']==request['fingerprint'] for c in changed['clients'])
            else:ok=True
            require(ok,'Изменение отправлено, но состояние не подтвердилось.',409)
            return changed
