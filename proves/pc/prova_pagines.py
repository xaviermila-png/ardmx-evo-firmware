"""Prova les pàgines de proves/ a Chrome sense finestra, contra el firmware
compilat al PC. Abans cal haver executat prova.py (compila el simulador).

    python proves/pc/prova_pagines.py [carpeta per a les captures]
"""
import http.server, json, pathlib, subprocess, sys, tempfile, threading, time
from concurrent.futures import ThreadPoolExecutor
from prova import Evo, OBRA

PROVES = pathlib.Path(__file__).resolve().parent.parent
CHROME = r'C:\Program Files\Google\Chrome\Application\chrome.exe'

PONT = r'''<script>
const pont=(u,b)=>fetch(u,{method:'POST',body:b}).then(r=>r.text()),nt={startNotifications:async()=>{}},dc0=new TextDecoder();
const dmx=async(a,b)=>JSON.parse(await pont('/val',a+' '+b)),evo=t=>pont('/ble','!V'+t+'$');
const wrc={async writeValueWithResponse(b){const r=new TextEncoder().encode(await pont('/ble',dc0.decode(b)));setTimeout(()=>{for(let i=0;i<r.length;i+=20)nt.oncharacteristicvaluechanged({target:{value:r.slice(i,i+20)}})})}};
const dev0={name:'SIM',gatt:{connected:false,async connect(){this.connected=true;return{getPrimaryService:async()=>({getCharacteristic:async u=>u.startsWith('dd2')?nt:wrc})}},disconnect(){this.connected=false;dev0.ongattserverdisconnected()}}};
Object.defineProperty(navigator,'bluetooth',{value:{requestDevice:async()=>dev0}});window.confirm=()=>true;
const out=[],ok=(n,c,x='')=>out.push([!!c,n,String(x)]),w=ms=>new Promise(r=>setTimeout(r,ms)),M=()=>$('msg').textContent;
const fins=async(t,ms=6000)=>{for(let i=0;i<ms/15;i++){if(await t())return true;await w(15)}return false};
const posa=(el,v,ev='input')=>{el.value=v;el.dispatchEvent(new Event(ev,{bubbles:true}))};
const con=async()=>{$('con').click();return fins(()=>M().startsWith('Connectat a'))};
</script>'''

DESCOD = r'''
ok('connecta',await con(),M());
$('afegeix').click();await w(30);$('posa').click();await fins(()=>M().includes('ja coneix'));
const s=(g,k)=>$('gr').querySelectorAll(`[data-g="${g}"] input[type=range]`)[k];
posa(s(0,0),200);ok('escena negra: moure el vermell encén',await fins(async()=>(await dmx(1,3))+''=='200,0,0'),await dmx(1,3));
posa(s(0,1),100);posa(s(0,2),50);await fins(async()=>(await dmx(1,3))+''=='200,100,50');ok('valors finals',(await dmx(1,3))+''=='200,100,50',await dmx(1,3));
posa($('gr').querySelector('[data-g="1"] input[type=color]'),'#0a141e');await fins(async()=>(await dmx(4,6))+''=='10,20,30');ok('selector de color',(await dmx(1,6))+''=='200,100,50,10,20,30',await dmx(1,6));
$('msg').textContent='';$('llegeix').click();await fins(()=>M().startsWith('Llegit'));ok('en rellegir, valors finals',s(0,0).value==200&&s(0,2).value==50&&s(1,2).value==30&&!$('tau').textContent.includes('undefined'),s(0,0).value+' '+s(1,2).value);
const b=(g,f)=>$('gr').querySelector(`[data-g="${g}"] [data-f="${f}"]`);
b(0,'obre').click();b(0,'separa').click();await fins(()=>M().startsWith('Separat'));ok('separa: es veu igual',(await dmx(1,6))+''=='200,100,50,10,20,30'&&s(0,1).value==100);
posa(s(0,1),77);await fins(async()=>(await dmx(2,2))[0]==77);ok('llum sol',(await dmx(1,3))+''=='200,77,50');
b(0,'ajunta').click();await fins(()=>M().startsWith('Ajuntat'));ok('ajunta: es veu igual',(await dmx(1,3))+''=='200,77,50'&&s(0,0).value==200,await dmx(1,3));
$('adr').value=100;$('posa').click();await fins(()=>M().startsWith('Adreça'));ok('adreça',(await dmx(100,105))+''=='200,77,50,10,20,30');
posa(s(0,0),5);ok('edita a l’adreça nova',await fins(async()=>(await dmx(100,102))+''=='5,77,50'),await dmx(100,102));
'''

CICLE = r'''
for(const t of['80=1|1|12|m|Cova','81=1|1|Tira 1|R:1|G:2|B:3','81=1|2|Foc|I:4','81=1|3|Riu|R:5|G:6|B:7|W:8','81=1|4|Focus|I:9|R:10|G:11|B:12','79=1|2|200|100|50|255'])await evo(t);
ok('connecta',await con(),M());
const g=i=>$('gr').querySelector(`[data-i="${i}"]`),q=(i,s)=>g(i).querySelector(s),I=i=>q(i,'[data-a=I]'),es=(t,ms)=>fins(async()=>(await dmx(1,3))+''==t,ms);
ok('elements i controls',EL.length==4&&!!q(0,'[type=color]')&&!q(1,'[type=color]')&&!!q(2,'[data-a=W]')&&g(0).querySelectorAll('[data-a]').length==1,$('gr').textContent);
ok('escena negra: blanc amb intensitat 0',q(0,'[type=color]').value=='#ffffff'&&I(0).value==0);
posa(I(0),50);ok('intensitat 50 %',await es('128,128,128'),await dmx(1,3));
posa(q(0,'[type=color]'),'#800000');ok('un vermell fosc es desa com a vermell ple',await es('128,0,0')&&(await evo('82=1|1|1')).includes('R:255|G:0|B:0|I:128'),await evo('82=1|1|1'));
posa(q(0,'[type=color]'),'#000000');await w(150);ok('el negre es refusa',M().includes('negre')&&(await dmx(1,1))[0]==128,M());
posa(I(0),0);await es('0,0,0');posa(I(0),100);ok('intensitat 0 i 100: el color torna',await es('255,0,0'));
posa(I(1),100);await fins(async()=>(await dmx(4,4))[0]==255);ok('llum monocrom',(await dmx(4,4))[0]==255);
for(let v=1;v<=60;v++)posa(I(0),v);ok('arrossegar: arriba l’últim valor',await es('153,0,0'),await dmx(1,3));
const esc1=n=>[...$('fases').children].find(b=>b.dataset.s==n).click();
M()&&($('msg').textContent='');esc1(2);await fins(()=>M().startsWith('Es veu'));ok('ensenya l’escena 2',(await dmx(1,4))+''=='200,100,50,255'&&I(0).value==78&&q(0,'[type=color]').value=='#ff8040',(await dmx(1,4))+' '+I(0).value+q(0,'[type=color]').value);
// transicions
esc1(1);await fins(()=>M().includes('Escena 1'));
posa(q(0,'[data-t=inici]'),30);posa(q(0,'[data-t=fi]'),60);await fins(async()=>(await evo('83=1|1|1')).includes('|0|30|60'));ok('inici i final',(await evo('83=1|1|1'))=='!V83=1|1|1|0|30|60$',await evo('83=1|1|1'));
posa(q(0,'[data-t=inici]'),80);await w(150);ok('l’inici empeny el final',(await evo('83=1|1|1')).includes('|0|80|80')&&q(0,'[data-t=fi]').value==80,await evo('83=1|1|1'));
posa(q(0,'[data-t=corba]'),1);await w(150);ok('salt',(await evo('83=1|1|1')).includes('|1|80|80')&&!!q(0,'[data-t=salt]'),await evo('83=1|1|1'));
posa(q(0,'[data-t=corba]'),0);await w(150);ok('de salt a lineal: 0-100',(await evo('83=1|1|1')).includes('|0|0|100'),await evo('83=1|1|1'));
// escenes
$('nom').value='Nit';$('durada').value='0.6';$('trans').value='1.5';$('durada').dispatchEvent(new Event('change',{bubbles:true}));await fins(()=>M()=='Escena desada.');ok('nom i durades',(await evo('84=1'))=='!V84=1|Nit|6|15$',await evo('84=1'));
$('durada').value='0';$('durada').dispatchEvent(new Event('change',{bubbles:true}));await fins(()=>M().includes('0,1'));ok('durada 0 es refusa',(await evo('84=1'))=='!V84=1|Nit|6|15$'&&$('durada').value=='0.6',M());
$('durada').value='5000';$('durada').dispatchEvent(new Event('change',{bubbles:true}));await fins(()=>M().includes('70 minuts'));ok('més de 70 minuts es refusa',$('durada').value=='0.6',M());
posa($('nombre'),8,'change');await fins(()=>M().startsWith('8 escenes'));ok('8 escenes',$('fases').children.length==8&&(await evo('84=?'))=='!V84=0|8|8$'&&(await evo('84=1')).includes('Nit'));
posa($('nombre'),2,'change');await fins(()=>M().startsWith('2 escenes'));ok('2 escenes',$('fases').children.length==2&&$('cap').textContent.includes('la 2'));
// cicle: escena 1 0,6 s + 1,5 s, escena 2 5 s + 5 s
$('engega').click();await fins(()=>estat=='marxa');ok('engega',await fins(async()=>{const r=(await dmx(1,1))[0];return r>153&&r<200})&&$('fase').textContent.length>8,$('fase').textContent);
$('pausa').click();await fins(()=>estat=='pausa');const a=(await dmx(1,1))[0];await w(500);ok('pausa: es queda quiet',a==(await dmx(1,1))[0]&&$('pausa').textContent=='Continua',a);
$('pausa').click();ok('continua fins a l’escena 2',await fins(async()=>(await dmx(1,3))+''=='200,100,50')&&await fins(()=>$('fase').textContent.startsWith('Escena 2')),$('fase').textContent);
const f0=$('barra').value;ok('barra',f0>0&&f0<1,f0);
$('atura').click();await fins(()=>M().startsWith('Es veu'));ok('atura i torna a l’escena triada',(await dmx(1,3))+''=='153,0,0'&&(await evo('12=?')).includes('0.00')&&$('fase').textContent=='Aturat',await dmx(1,3));
dev0.gatt.disconnect();ok('desconnecta',$('m').hidden);ok('torna a connectar',await con()&&I(0).value==60,M());
'''


def prova(nom, codi, captures):
    d = pathlib.Path(tempfile.mkdtemp(dir=OBRA))
    evo, pany, fet, res = Evo('nova', d / 'nvs'), threading.Lock(), threading.Event(), []
    ultim = [time.monotonic()]
    html = (PROVES / nom).read_text(encoding='utf-8')
    html = html.replace('<script>', PONT + '<script>', 1).replace('</body>', "<script>(async()=>{try{" + codi + "}catch(e){ok('excepció',0,e.stack)}pont('/res',JSON.stringify(out))})()</script></body>")

    class H(http.server.BaseHTTPRequestHandler):
        def log_message(self, *a): pass
        def respon(self, b, t='text/plain'):
            self.send_response(200); self.send_header('Content-Type', t + '; charset=utf-8'); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
        def do_GET(self): self.respon(html.encode() if self.path == '/' else b'', 'text/html')
        def do_POST(self):
            cos = self.rfile.read(int(self.headers['Content-Length'])).decode()
            if self.path == '/res':
                res.extend(json.loads(cos)); self.respon(b''); fet.set(); return
            with pany:
                ara = time.monotonic(); evo.run(max(.004, ara - ultim[0])); ultim[0] = ara
                r = evo.o('tx ' + cos) if self.path == '/ble' else str(evo.val(*map(int, cos.split())))
                evo.run(.004)
            self.respon(r.encode())

    srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    url = f'http://127.0.0.1:{srv.server_port}/'
    args = [CHROME, '--headless=new', '--disable-gpu', '--no-first-run', f'--user-data-dir={d / "perfil"}', '--window-size=420,900', '--remote-debugging-port=0', url]
    ch = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if not fet.wait(60): res.append([False, 'la pàgina no ha acabat en 60 s', ''])
    ch.terminate(); ch.wait()
    if captures:
        html = html.replace(codi, "await con();await w(300);document.activeElement.blur();")
        subprocess.run([CHROME, '--headless=new', '--disable-gpu', '--no-first-run', '--hide-scrollbars', f'--user-data-dir={d / "perfil2"}', '--window-size=500,2300',
                        '--virtual-time-budget=20000', f'--screenshot={pathlib.Path(captures).resolve() / (nom[:-5] + ".png")}', url],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60)
    srv.shutdown(); evo.mata()
    return nom, res


if __name__ == '__main__':
    captures = sys.argv[1] if len(sys.argv) > 1 else None
    with ThreadPoolExecutor(2) as x: tot = list(x.map(lambda a: prova(*a, captures), [('prova_descodificador.html', DESCOD), ('prova_cicle.html', CICLE)]))
    errors = 0
    for nom, res in tot:
        print(nom)
        for be, que, detall in res:
            errors += not be
            print(('  bé     ' if be else '  ERROR  ') + que + ('' if be else '   ' + detall[:400]))
    print(f'\n{sum(len(r) for _, r in tot)} comprovacions, {errors} errors')
    sys.exit(bool(errors))
