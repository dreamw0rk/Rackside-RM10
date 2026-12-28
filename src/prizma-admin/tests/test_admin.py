# SPDX-License-Identifier: AGPL-3.0-or-later
"""No network outside this process. No shell is started and no USB devices are used."""
import http.client
import json
import sys
import subprocess
import threading
import unittest
from pathlib import Path
from unittest.mock import Mock

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from device import Device, DeviceError, build_command, snapshot, READ, DIAGNOSTICS, DIAG_COUNTS, diagnostics
from server import Panel

BOOT='12345678-1234-4567-89ab-123456789abc'
FP='a'*64
ID='b'*16
TICKET='b456abcd-1234-4567-89ab-123456789abc'
COMMON=f'boot={BOOT}\nkernel=6.12.69\ntemp=63210\nuptime=45.1 10.3\n'
STOCK=COMMON+'system=stock\nslot=booted=b active=b\nlast_mode=2304x1440p59.94 (2464x1481)\nlevel=204\nmaximum=255\nlight_control=1\n'
DAILY=COMMON+f'system=daily\nrelease=Prizma OS GL-RM10 2Q.7 hw13\ninput=enabled\nprofile=online60\nvideo=observer=locked limit_kbps=25000\nlimit_support=1\npaired=devices {FP}:{ID}:view\nticket=pending {TICKET} {ID} {FP}\n'
TRIAL=DAILY.replace('system=daily','system=trial')
FRONT=TRIAL.replace('2Q.7 hw13','2Q.12 hw15')+"""screen=180,456
screen_bpp=32
sensor=spd2010
touch=1
level=64
actual=64
maximum=255
dsi=connected
dsi_enabled=enabled
service.prizma-panel=active
restarts=0
privacy=open
front=v=1 layout=456x180 rotation=ccw touch=1 brightness=64 dark=0 service=1 mode=2304x1440 signal_generation=3 frames=181 rendered=33 trial=1
"""

def build(text,op,**args):
    return build_command(snapshot(text,'127.0.0.1'),dict(boot=BOOT,action=op,**args))

class DeviceTests(unittest.TestCase):
    def test_kernel_counter_extraction(self):
        script=DIAGNOSTICS.split("dmesg 2>/dev/null | awk '",1)[1].rstrip()
        self.assertTrue(script.endswith("'"))
        data="""[   0.03] ramoops: unrelated info, name, address, serial
[   1.11] LT6911C observe irq=1 entry_ns=2000000000 delay_ms=100
[   1.21] m00_f_LT6911C 1-002b: observe read=1 begin_ns=2105000000 end_ns=2116000000
[   1.23] m00_f_LT6911C 1-002b: sample epoch=1 gate_us=2500 reads=1 status=ff/00 rc=-67
[   1.24] m00_f_LT6911C 1-002b: tx=on epoch=1 gate_us=3300 status=55 ctl=00/00 queries=711 rc=0
[   1.32] m00_f_LT6911C 1-002b: observe read=1 begin_ns=2410000000 end_ns=2412000000
[   1.40] m00_f_LT6911C 1-002b: tx=off epoch=2 gate_us=3000 status=00 ctl=00/00 queries=725 rc=-11
[   1.57] rkisp-vir0: rkisp_stream_stop id:0 timeout
[   1.58] prizma observe isp begin_ns=2100000111 end_ns=2602001444 enabled=0/1 streaming=1
[   1.60] prizma observe cif begin_ns=2602001444 end_ns=3102001444 capture=1 dma=0 mask=0
[   2.00] prizma dvbm unarmed fresh=0 seq=51/53
[   2.03] rk_vcodec: mpp_task_timeout_work:558: session 16:76 task 5530 processing time out!
[   2.04] mpp_rkvenc2 21f40000.rkvenc: resetting...
[   2.05] mpp_rkvenc2 21f40000.rkvenc: reset done
[   2.10] WARNING: vblank need 1000us
[   2.11] MIPI_CSI2 ERR1
"""
        def extract(d):
            return subprocess.run(['awk',script[:-1]],text=True,input=d,capture_output=True,timeout=4)
        got=extract(data)
        self.assertEqual(got.returncode,0,got.stderr)
        self.assertNotIn('serial',got.stdout)
        expected=dict.fromkeys(DIAG_COUNTS,1)
        expected.update(irq_to_sample_us=105000,isp_wait_us=502001,cif_wait_us=500000)
        self.assertEqual(diagnostics('boot='+BOOT+'\n'+got.stdout,BOOT)['counters'],expected)
        self.assertNotIn('irq_to_sample_us',extract(data.replace('read=1','read=2')).stdout)
        self.assertEqual(extract('').returncode,43)

    def test_diagnostic_time_window(self):
        awk=DIAGNOSTICS.split("dmesg 2>/dev/null | awk '",1)[1].rstrip()[:-1]
        def read(lines):
            ran=subprocess.run(['awk',awk],input=lines,capture_output=True,text=True,check=True,timeout=3)
            self.assertNotIn('private',ran.stdout)
            return diagnostics('boot='+BOOT+'\n'+ran.stdout,BOOT)
        item=read('[    0.000000] private\n[  5.3325] next\n[  124.001002] vblank need 1000us\n')
        self.assertEqual(item['window'],dict(first_us=0,last_us=124001002,lines=3))
        self.assertEqual(item['counters']['vblank'],1)
        self.assertEqual(item['last_event_us'],{'vblank':124001002})
        old=read('[   24.611080] MIPI_CSI2 ERR1:0x1000000 (crc,vc: 0)\n'
                 '[   27.122784] MIPI_CSI2 ERR1:0x1000000 (crc,vc: 0)\n'
                 '[   27.133422] vblank need 1000us\n')
        self.assertEqual(old['counters']['csi'],2)
        self.assertEqual(old['last_event_us'],{'csi':27122784,'vblank':27133422})
        self.assertNotIn('last_event_us',read('vblank need 1000us\n'))
        self.assertEqual(set(item['counters']),set(DIAG_COUNTS))
        self.assertEqual(read('<6>[200.5] private\n<3>[200.61] error\n')['window'],
                         dict(first_us=200500000,last_us=200610000,lines=2))
        for text in ['private\n', '[  2.00] a\nno clock\n','[ 2.05] now\n[ 1.05] past\n']:
            self.assertNotIn('window',read(text))
        head='boot='+BOOT+'\n'+''.join(f'{k}=0\n' for k in DIAG_COUNTS)
        for extra in ['at_csi=0','at_private=1800','at_vblank=-4','at_starts=123','first_us=0','first_us=2\nlast_us=1\nlines=30','first_us=0\nlast_us=1\nlines=0',
                      'first_us=0\nlast_us=9007199254740992\nlines=8']:
            with self.assertRaises(DeviceError):diagnostics(head+extra,BOOT)

    def test_first_live_frame(self):
        def video(record):
            data=TRIAL.replace('2Q.7 hw13','2Q.16 hw17').replace('limit_kbps=25000','limit_kbps=12000 '+record)
            result=snapshot(data,'127.0.0.1')
            self.assertEqual(result['capabilities'],['limit'])
            return result['video']
        fields='client=idle start_state=ready first_live_us=488251 primer_us=42143 timing_lead_us=174288'
        self.assertEqual(video(fields)['first_live_us'],'488251')
        self.assertEqual(video(fields.replace('client=idle','client=view'))['primer_us'],'42143')
        pending=fields.replace('ready','waiting').replace('488251','unknown')
        self.assertEqual(video(pending.replace('idle','control'))['start_state'],'waiting')
        self.assertEqual(video(pending.replace('waiting','cancelled'))['start_state'],'cancelled')
        for bad in [pending,fields.replace('42143','999999'),fields.replace('ready','idle'),
                    fields.replace('488251','unknown'),fields.replace('174288','-2'),
                    fields.replace('174288','9007199254740992'),fields+' primer_us=1',
                    fields.replace('primer_us','misnamed')]:
            self.assertNotIn('start_state',video(bad))
        invalid=video(fields+' internal=private mystery=private mode=private path=private rate_mhz=private')
        self.assertNotIn('private',json.dumps(invalid))
        self.assertNotIn('start_state',snapshot(DAILY,'127.0.0.1')['video'])
        self.assertEqual(snapshot(STOCK+'video='+fields+'\n','127.0.0.1')['video'],{})

    def test_diagnostic_projection(self):
        data='boot='+BOOT+'\n'+''.join(f'{k}=0\n' for k in DIAG_COUNTS)
        for bad in [data+'private=secret\n',data+'isp_wait_us=-1\n',data+'csi=300\n',
                    data.replace('csi=0','csi=x'),data.replace('reset=0',''),data.replace(BOOT,'wrong')]:
            with self.assertRaises(DeviceError):diagnostics(bad,BOOT)
        runner=Mock(return_value=data)
        dev=Device(runner,'127.0.0.1')
        for invalid in [None,{},dict(boot='; echo'),dict(boot=BOOT,command='extra')]:
            with self.assertRaises(DeviceError):dev.diagnostics(invalid)
        self.assertFalse(runner.called)
        self.assertEqual(set(dev.diagnostics({'boot':BOOT})),{'sampled','counters'})
        runner.assert_called_once_with(DIAGNOSTICS)
    def test_panel_status_and_sleep(self):
        def read(text):
            row=snapshot(text,'127.0.0.1')
            self.assertEqual(row['capabilities'],['limit'])
            return row['screen']
        awake=read(FRONT)
        self.assertEqual(awake['panel'],dict(state='ready',restarts=0,touch=True,layout='456×180',
                                              stream=True,rendered=33,mode='2304x1440'))
        self.assertEqual(awake['brightness'],25)
        off=FRONT.replace('level=64','level=0').replace('actual=64','actual=0').replace('brightness=64 dark=0','brightness=0 dark=1')
        self.assertEqual(read(off)['panel']['state'],'sleep')
        self.assertEqual(read(off)['brightness'],0)
        self.assertEqual(read(off.replace('actual=0','actual=64'))['panel']['state'],'inconsistent')
        self.assertEqual(read(off.replace('touch=1','touch=0'))['panel']['state'],'inconsistent')
        self.assertEqual(read(FRONT.replace('enabled=enabled','enabled=disabled'))['panel']['state'],'disconnected')
        self.assertFalse(read(FRONT.replace('touch=1 brightness','touch=0 brightness'))['panel']['touch'])
        self.assertEqual(read(FRONT.replace('panel=active','panel=failed'))['panel']['state'],'stopped')
        self.assertEqual(read(FRONT.replace('restarts=0','restarts=3'))['panel']['restarts'],3)
        self.assertIsNone(read(TRIAL)['panel'])
    def test_direct_capture_path(self):
        for profile,mode,rate in [('fhd120','1920x1080',119998),('qft60','2304x1440',59999)]:
            sample=DAILY.replace('profile=online60','profile='+profile).replace(
                'observer=locked',f'observer=locked path=rkcif mode={mode} rate_mhz={rate}')
            video=snapshot(sample,'127.0.0.1')['video']
            self.assertEqual((video['path'],video['mode'],video['rate_mhz']),('rkcif',mode,str(rate)))
            for bad in ('rkcif<script>', 'rkcif path=dvbm'):
                self.assertNotIn('path',snapshot(sample.replace('rkcif',bad),'127.0.0.1')['video'])

    def test_telemetry_is_not_an_action_or_secret_channel(self):
        for marker in ['trial=0','trial=1 extra=hidden','trial=1 nonce='+TICKET,'trial=1<script>']:
            data=snapshot(FRONT.replace('trial=1',marker),'127.0.0.1')
            self.assertEqual(data['screen']['panel']['state'],'missing')
            self.assertNotIn('hidden',json.dumps(data))
            self.assertNotIn('nonce',json.dumps(data))
        locked=FRONT.replace('system=trial','system=daily').replace('trial=1','trial=0').replace('privacy=open','privacy=locked')
        data=snapshot(locked,'127.0.0.1')
        self.assertEqual(data['privacy'],'locked')
        self.assertTrue({'role','revoke'}.issubset(data['capabilities']))
        for action in ('unlock','approve','deny','brightness','front','end','wake'):
            with self.assertRaises(DeviceError):build(locked,action)
        self.assertNotIn('/dev/fb0',READ)
        self.assertNotIn('prizma-owner approve',READ)
        self.assertNotIn('front unlock',READ)
    def test_handoff_preserves_permissions_and_generation(self):
        for phase in ('closing','warming','none'):
            response=TRIAL.replace('2Q.7','2Q.10').replace('limit_kbps=25000',
                f'limit_kbps=12000 handoff={phase} input_paused=1 last_recovery_generation=2 generation=3')
            row=snapshot(response,'127.0.0.1')
            self.assertEqual(row['release'],'2Q.10')
            self.assertEqual(row['video']['handoff'],phase)
            self.assertEqual(row['video']['last_recovery_generation'],'2')
            self.assertEqual(row['video']['input_paused'],'1')
            self.assertEqual(row['capabilities'],['limit'])
        self.assertNotIn('handoff',snapshot(DAILY,'127.0.0.1')['video'])
        self.assertEqual(snapshot(STOCK,'127.0.0.1')['video'],{})

    def test_stock(self):
        s=snapshot(STOCK,'127.0.0.1')
        self.assertEqual((s['stock_mode'],s['stock_rate'],s['slot'],s['screen']['brightness']),('2304x1440','59.94','B',80))
        self.assertEqual(s['capabilities'],['brightness'])
        for n,level in [(10,26),(50,128),(80,204),(100,255)]:
            self.assertIn('echo '+str(level)+' > /sys/class/backlight/backlight/brightness',build(STOCK,'brightness',value=n))
        for n in (-1,0,9,101,True,'90',None,'80\n'):
            with self.assertRaises(DeviceError):build(STOCK,'brightness',value=n)
        with self.assertRaises(DeviceError):build(STOCK,'profile',value='online60')
    def test_temporary(self):
        self.assertEqual(snapshot(TRIAL,'127.0.0.1')['capabilities'],['limit'])
        for op in ('profile','input','role','approve','deny','revoke','brightness'):
            with self.assertRaises(DeviceError):build(TRIAL,op,value='enable')
        for n in (499,25001,True,None,12.1,'12000'):
            with self.assertRaises(DeviceError):build(TRIAL,'limit',value=n)
        for n in (500,12000,25000):
            self.assertTrue(build(TRIAL,'limit',value=n).endswith(f'prizma-owner limit {n}\n'))
    def test_limit_advertised_by_firmware(self):
        modern=DAILY.replace('limit_kbps=25000','limit_kbps=150000 max_kbps=150000')
        for rate in [60000,80000,100000,120000,150000]:
            self.assertTrue(build(modern,'limit',value=rate).endswith(f'prizma-owner limit {rate}\n'))
        for value in [150001,499,True,100.2]:
            with self.assertRaises(DeviceError):build(modern,'limit',value=value)
        for suffix in ['',' max_kbps=150001',' max_kbps=150000 max_kbps=150000']:
            old=DAILY.replace('limit_kbps=25000','limit_kbps=25000'+suffix)
            with self.assertRaises(DeviceError):build(old,'limit',value=150000)
    def test_stale(self):
        s=snapshot(DAILY,'127.0.0.1')
        with self.assertRaises(DeviceError):build_command(s,dict(boot='other',action='input',value='enable'))
        with self.assertRaises(DeviceError):build(DAILY,'deny',ticket=BOOT,fingerprint=FP)
        with self.assertRaises(DeviceError):build(DAILY,'role',fingerprint='b'*64,role='view')
        with self.assertRaises(DeviceError):snapshot(DAILY+'boot=123\n','127.0.0.1')
        with self.assertRaises(DeviceError):snapshot(DAILY.replace(BOOT,'not-an-id'),'127.0.0.1')
    def test_actions(self):
        for key in ['online60','online5994','qft60','qft5994','fhd120','wide60','wide5994','1080p60']:
            self.assertIn('prizma-display '+key,build(DAILY,'profile',value=key))
        self.assertIn('prizma-owner deny '+TICKET,build(DAILY,'deny',ticket=TICKET,fingerprint=FP))
        self.assertIn('prizma-owner approve '+TICKET+' view',build(DAILY,'approve',ticket=TICKET,fingerprint=FP,role='view',pin='0000'))
        self.assertIn('prizma-owner set '+FP+' control',build(DAILY,'role',fingerprint=FP,role='control'))
        self.assertIn('prizma-owner revoke '+FP,build(DAILY,'revoke',fingerprint=FP))
        self.assertIn('prizma-input disable',build(DAILY,'input',value='disable'))
        with self.assertRaises(DeviceError):build(DAILY.replace('input=enabled','input=disabled'),'role',fingerprint=FP,role='control')
        for wrong in ('abc','grant','online60\n',"wide60'",'input enable','',None):
            with self.assertRaises(DeviceError):build(DAILY,'profile',value=wrong)
            with self.assertRaises(DeviceError):build(DAILY,'approve',ticket=TICKET,fingerprint=FP,role='view',pin=wrong)
        with self.assertRaises(DeviceError):build(DAILY,'role',fingerprint=FP,role='admin')
        with self.assertRaises(DeviceError):build(DAILY,'limit',value=10000,key='invalid')
    def test_readback(self):
        runner=Mock(side_effect=[DAILY,'ok',DAILY,DAILY,'ok',DAILY.replace('25000','12000')])
        dev=Device(runner,'127.0.0.1')
        msg=dict(boot=BOOT,action='limit',value=12000)
        with self.assertRaises(DeviceError):dev.change(msg)
        self.assertEqual(dev.change(msg)['video']['limit_kbps'],'12000')
        self.assertEqual(runner.call_count,6)

class HTTPTests(unittest.TestCase):
    def test_manual_diagnostics(self):
        path='/api/diagnostics'
        self.assertEqual(self.request(path,dict(boot=BOOT))[0],401)
        token=self.request('/api/session',dict(ticket=self.server.enter().split('#')[1]))[1]['token']
        self.assertEqual(self.request(path,token=token)[0],404)
        self.assertEqual(self.request(path,dict(boot=BOOT),token,{'Origin':'null'})[0],403)
        self.assertFalse(self.handler.called)
        self.handler.return_value='boot='+BOOT+'\n'+''.join(f'{k}=1\n' for k in DIAG_COUNTS)
        code,data=self.request(path,dict(boot=BOOT),token)
        self.assertEqual(code,200)
        self.assertEqual(data['counters'],dict.fromkeys(DIAG_COUNTS,1))
        self.assertNotIn(BOOT,json.dumps(data))
        self.handler.assert_called_once_with(DIAGNOSTICS)
        self.assertEqual(self.request(path,dict(boot=TICKET),token)[0],409)
    def setUp(self):
        self.handler=Mock(return_value=STOCK)
        self.server=Panel(Device(self.handler,'127.0.0.1'))
        self.thread=threading.Thread(target=self.server.serve_forever,args=(.05,))
        self.thread.start()
    def tearDown(self):
        self.server.shutdown();self.thread.join();self.server.server_close()
    def request(self,path,body=None,token=None,override=None):
        h={'Content-Type':'application/json','Origin':self.server.origin}
        if token:h['X-Prizma-Session']=token
        h.update(override or {})
        c=http.client.HTTPConnection('127.0.0.1',self.server.server_port,timeout=2)
        c.request('GET' if body is None else 'POST',path,None if body is None else json.dumps(body),headers=h)
        r=c.getresponse()
        self.assertEqual(r.getheader('Cache-Control'),'no-store')
        self.assertIn("frame-ancestors 'none'",r.getheader('Content-Security-Policy'))
        data=r.read()
        c.close()
        return r.status,json.loads(data)
    def test_unlock(self):
        self.assertEqual(self.request('/api/state')[0],401)
        t=self.server.enter().split('#')[1]
        self.assertEqual(self.request('/api/session',dict(ticket=t),override={'Origin':'null'})[0],403)
        token=self.request('/api/session',dict(ticket=t))[1]['token']
        self.assertEqual(self.request('/api/session',dict(ticket=t))[0],401)
        for h in [{'Host':'other.test'},{'Sec-Fetch-Site':'cross-site'},{'Origin':'http://other.test'}]:
            self.assertEqual(self.request('/api/state',token=token,override=h)[0],403)
        self.assertEqual(self.request('/api/change',dict(action='limit',value=12000),token,{'Content-Type':'text/plain'})[0],415)
        self.assertEqual(self.request('/api/change',dict(action='input',value='x'*2050),token)[0],413)
        self.assertEqual(self.handler.call_count,0)
        self.assertEqual(self.request('/api/state',token=token)[1]['system'],'stock')
        self.assertEqual(self.request('/api/change',dict(action='input',value='enable',boot=BOOT),token)[0],403)
        self.assertEqual(self.request('/api/debug',token=token)[0],404)
        self.assertEqual(self.request('/api/logout',{},token)[0],200)
        self.assertEqual(self.request('/api/state',token=token)[0],401)
        for call in self.handler.call_args_list:self.assertEqual(call.args,(READ,))
    def test_expiry(self):
        self.server.tickets['expired']=0
        self.server.tokens['old']=0
        self.assertEqual(self.request('/api/session',dict(ticket='expired'))[0],401)
        self.assertEqual(self.request('/api/state',token='old')[0],401)
        self.assertFalse(self.handler.called)
if __name__=='__main__':unittest.main(verbosity=2)
