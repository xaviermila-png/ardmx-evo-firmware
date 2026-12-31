"""Proves del firmware al PC (Windows + Visual Studio Build Tools).

    python proves/pc/prova.py

Compila quatre firmwares sencers (v2.2, la v3.0 d'abans de les 8 escenes, la
v3.1 d'abans de V88 i l'actual) amb el maquinari simulat de simulat/ i els compara. No toca cap placa.
"""
import os, pathlib, random, re, subprocess, sys, tempfile, traceback
from concurrent.futures import ThreadPoolExecutor

AQUI = pathlib.Path(__file__).resolve().parent
ARREL = AQUI.parent.parent
OBRA = pathlib.Path(tempfile.gettempdir()) / 'ardmx_evo_prova_pc'
VELLA = 'v31'
VERSIONS = {'v22': 'ardmx-evo-v2.2', 'v30': '784314b', VELLA: '216a34d', 'nova': None}
VS = r'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'


def compila(nom):
    d = OBRA / nom
    d.mkdir(parents=True, exist_ok=True)
    ref = VERSIONS[nom]
    if ref:
        codi = subprocess.run(['git', 'show', ref + ':src/main.cpp'], cwd=ARREL, capture_output=True, check=True).stdout
    else:
        codi = (ARREL / 'src/main.cpp').read_bytes()
    # MSVC no admet matrius de mida zero.
    codi = codi.decode('utf-8').replace('personalities[] = {};', 'personalities[1] = {};')
    (d / 'main.cpp').write_text(codi, encoding='utf-8')
    defs = '/DNOVA' if nom in ('nova', VELLA) else ''
    bat = d / 'compila.bat'
    bat.write_text(f'@call "{VS}" >nul\n@cd /d "{d}"\n@cl /nologo /std:c++20 /O2 /EHsc /utf-8 /w /D_CRT_SECURE_NO_WARNINGS '
                   f'{defs} /DFIRMWARE=\\"main.cpp\\" /I"{AQUI / "simulat"}" /I"{d}" "{AQUI / "sim.cpp"}" /Fe:sim.exe\n')
    r = subprocess.run(['cmd', '/c', str(bat)], capture_output=True, text=True, errors='replace')
    if r.returncode:
        sys.exit(f'No compila {nom}:\n{r.stdout[-3000:]}')


class Evo:
    """Una placa: cada Evo() és una arrencada; la NVS es conserva al fitxer."""

    def __init__(self, versio, nvs, **entorn):
        self.p = subprocess.Popen([str(OBRA / versio / 'sim.exe'), str(nvs)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  text=True, encoding='utf-8', bufsize=1, env={**os.environ, **{k: str(v) for k, v in entorn.items()}})

    def o(self, text):
        try:
            self.p.stdin.write(text + '\n')
            self.p.stdin.flush()
        except OSError:
            pass  # el procés ja ha acabat (TALL): se'n llegeix l'última línia
        return self.p.stdout.readline().rstrip('\n')

    def v(self, trama):
        """v('84=1') -> el valor de la resposta"""
        r = self.o(f'tx !V{trama}$')
        m = re.fullmatch(r'!V\d+=(.*)\$', r)
        return m.group(1) if m else r

    def run(self, segons=0.05, a=2000, b=2000):
        self.o(f'run {int(segons * 1e6)} {a} {b}')

    def val(self, a, b):
        return [int(x) for x in self.o(f'val {a} {b}').split(',')]

    def dmx(self, a, b):
        return [int(x) for x in self.o(f'dmx {a} {b}').split(',')]

    def fi(self, desa=True):
        if desa:
            self.run(4)
        self.o('fi')
        self.p.wait()

    def mata(self):
        self.p.kill()
        self.p.wait()
        for f in (self.p.stdin, self.p.stdout):
            try:
                f.close()
            except OSError:
                pass


class Prova:
    def __init__(self):
        self.linies, self.errors, self.d = [], 0, pathlib.Path(tempfile.mkdtemp(dir=OBRA))

    def ok(self, cond, que, detall=''):
        self.linies.append(('  bé     ' if cond else '  ERROR  ') + que + ('' if cond else f'   {detall}'))
        self.errors += not cond

    def igual(self, a, b, que):
        self.ok(a == b, que, f'{str(a)[:300]} != {str(b)[:300]}')


def omple_v2(e, llavor, canals=510):
    """Una configuració variada feta amb els missatges de l'app v2."""
    r = random.Random(llavor)
    e.v('11=7'); e.v('50=4'); e.v(f'40={canals}'); e.v('00=3'); e.run(1)
    for c in range(1, canals + 1):
        vals = [r.choice([0, 0, 255, r.randrange(256)]) for _ in range(4)]
        trs = [x for _ in range(4) for x in (r.randrange(4), r.randrange(101))]
        e.v(f"71={c}|{'|'.join(map(str, vals + trs))}|n{c}")
    e.v('68=El meu pessebre'); e.v('69=Descripció amb accents')
    e.v('16=11'); e.v('77=2|3|4|1|7|99')
    e.v('50=1'); e.run()
    for f, t in enumerate([3, 8, 10, 25, 27, 30, 31, 46]):
        e.v(f'{21 + f}={t}'); e.run()
    e.run(1)


def foto_v2(e, canals=510):
    """Tot el que l'app v2 pot llegir. El salt% només compta si és un salt."""
    f = {i: e.v(f'{i:02d}=?') for i in [0, 11, 15, 16, 18, 21, 22, 23, 24, 25, 26, 27, 28, 40, 62 + 6, 69, 63]}
    f['ev'] = [e.v(f'77={i}') for i in range(10)]
    for c in range(1, canals + 1):
        p = e.v(f'71={c}').split('|')
        for t in range(4):
            if p[4 + t * 2] != '1':
                p[5 + t * 2] = '-'
        f[f'c{c}'] = p
    return f


def cicle_dmx(e, segons, pas, canals=510):
    e.v('11=7'); e.v('50=1'); e.run(); e.v('12=1')
    fotos = []
    e.run(0.002)
    for _ in range(int(segons / pas)):
        e.run(pas, 1000, 1000)
        fotos.append(e.val(1, canals))
    e.v('12=0'); e.run()
    return fotos


def prova_corbes(p):
    p.igual(Evo('nova', p.d / 'a').o('corbes'), Evo('v22', p.d / 'b').o('corbes'),
            'Corbes idèntiques a la v2.2: 1001 punts x 65536 parelles de valors, i salts de 0 a 100 %')


def prova_separa(p):
    n, errors = Evo('nova', p.d / 'a').o('separa').split()
    p.ok(errors == '0', f'Separar color i intensitat i tornar a multiplicar: {n} casos exactes, tots els valors i màxims', errors)


def prova_conversio_v22(p):
    e = Evo('v22', p.d / 'n'); omple_v2(e, 1); a = foto_v2(e); da = cicle_dmx(e, 46, 0.5); e.fi()
    z = Evo('v22', p.d / 'n'); antiga = z.o('zona nvs').split()[:2]; z.mata()
    e = Evo('nova', p.d / 'n'); b = foto_v2(e)
    p.igual({k: (a[k], b[k]) for k in a if a[k] != b[k]}, {}, 'Conversió de la v2.2: 510 canals, noms, temps, cançó, volum, mode, events, pessebre i descripció')
    db = cicle_dmx(e, 46, 0.5)
    dif = max(abs(x - y) for fa, fb in zip(da, db) for x, y in zip(fa, fb))
    n = sum(x != y for fa, fb in zip(da, db) for x, y in zip(fa, fb))
    # El rellotge de la v2.2 endarrereix fins a 10 ms per pas: els salts i les
    # rampes no cauen exactament a la mateixa mostra. Els valors a igual
    # percentatge els compara prova_corbes i el test següent, sense retard.
    p.ok(all(fa == fb for i, (fa, fb) in enumerate(zip(da, db)) if i < 4), 'Cicle: escena 1 idèntica')
    p.linies.append(f'         (al mateix instant, per l\'endarreriment de la v2.2, {n} de {len(da) * 510} mostres difereixen, màxim {dif})')
    for s in range(4):
        e.v('11=7'); e.v(f'85={s + 1}'); e.run()
        p.igual(e.val(1, 510), [int(b[f'c{c}'][s]) for c in range(1, 511)], f'Escena {s + 1} per DMX igual que la desada a la v2.2')
    p.igual(e.v('84=5'), '5||50|50', 'Escena 5 nova: 5 s + 5 s')
    # canvis de tota mena, i la zona antiga ha de quedar igual byte a byte
    e.v('50=4'); e.v('71=5|1|2|3|4|0|0|0|0|0|0|0|0|canviat'); e.v('68=Un altre'); e.v('84=0|8'); e.v('16=3'); e.v('77=0|1|1|1|1|1')
    e.run(5)
    z = e.o('zona nvs').split()
    p.igual(z, antiga + ['0'], 'Zona antiga intacta byte a byte després de convertir i canviar coses, sense cap escriptura')
    e.fi()
    e = Evo('v22', p.d / 'n'); c = foto_v2(e)
    p.igual({k: (a[k], c[k]) for k in a if a[k] != c[k]}, {}, 'Tornada a la v2.2: hi ha la configuració d\'abans de convertir')
    e.mata()
    e = Evo('nova', p.d / 'n')
    p.igual([e.v('71=5').split('|')[-1], e.v('84=0'), e.v('68=?')], ['canviat', '0|8|8', 'Un altre'], 'I de nou a la v3: hi ha els canvis fets a la v3')
    e.mata()


def prova_percentatges(p):
    """Mateixos valors DMX que la v2.2 a cada percentatge, amb voltes sense retard."""
    for esc in (4, 3, 2):
        evos = [Evo('v22', p.d / f'a{esc}'), Evo('nova', p.d / f'b{esc}')]
        for e in evos:
            omple_v2(e, esc, 102)
            e.v('50=4'); e.v(f'18={esc}'); e.run(1); e.v('50=1'); e.run()
            for f in range(esc * 2):
                e.v(f'{21 + f}={10 * (f + 1)}'); e.run()
            e.run(9)  # que ja se sàpiga si hi ha reproductor
            e.v('12=1')
        # voltes de 10 ms justos: la v2.2 no perd cap pas i cada 10 ms és un 0,1 %
        # Mostra 0 % de cada transició: la v2.2 encara no l'ha calculada (triga 10 ms)
        # i la nova sí. Només es nota en un salt al 0 %; allà es mira que la v2.2
        # hi arribi a la mostra següent.
        ok, n, abans = True, 0, None
        for k in range(esc * 2000 - 5):
            a, b = (e.o('run 10000 10000 10000') or e.val(1, 102) for e in evos)
            n += 1
            if abans is not None:
                ok = all(x == y or a[c] == y for c, (x, y) in enumerate(zip(*abans)))
                abans = None
            if a != b:
                if k % 2000 == 1000 and ok:
                    abans = (a, b)
                else:
                    ok = False
            if not ok:
                break
        p.ok(ok, f'{esc} escenes: 102 canals idèntics a la v2.2 a cada 0,1 % de tot el cicle ({n} punts)', f'punt {k}: {a} {b}')
        for e in evos: e.mata()


def prova_conversio_v30(p):
    e = Evo('v30', p.d / 'n'); omple_v2(e, 7, 60)
    e.v('80=1|1|12|descodificador-generic-12|Cova'); e.v('80=2|13|5|x|Focus')
    e.v('81=1|1|Tira|R:1|G:2|B:3'); e.v('81=1|2|Foc|I:4'); e.v('81=1|3|RGBW|R:5|G:6|B:7|W:8')
    e.v('81=2|1|Amb I|I:1|R:2|G:3|B:4|E:5'); e.v('82=1|1|2|R:0|G:0|B:0'); e.run(1)
    vells = [e.v(f'71={c}').split('|') for c in range(1, 61)]
    x = [e.v(q) for q in ('80=?', '80=1', '80=2', '81=1', '81=1|1', '81=1|2', '81=1|3', '81=2|1')]
    e.fi()
    e = Evo('nova', p.d / 'n')
    nous = [e.v(f'71={c}').split('|') for c in range(1, 61)]
    p.igual([v[:4] + v[12:] for v in nous], [v[:4] + v[12:] for v in vells], 'Conversió de la v3 actual: mateixos valors finals i noms')
    p.igual([e.v(q) for q in ('80=?', '80=1', '80=2', '81=1', '81=1|1', '81=1|2', '81=1|3', '81=2|1')], x, 'Dispositius i elements iguals')
    p.igual(e.v('82=1|1|2'), '1|1|2|R:255|G:255|B:255|I:0', 'Escena negra sense color: blanc amb intensitat 0')
    p.igual(e.v('82=1|3|5'), '1|3|5|R:255|G:255|B:255|W:0|I:0', 'RGBW: blanc = RGB a 255 i W a 0')
    p.ok('|I:' in e.v('82=2|1|1') and e.v('82=2|1|1').count('I:') == 1, 'Amb canal I de veritat, una sola I')
    trs = [e.v(f'83=1|1|{t}').split('|')[3:] for t in range(1, 5)]
    esperat = [[t, s, s] if t == '1' else [t, '0', '100'] for t, s in zip(vells[0][4:12:2], vells[0][5:12:2])]
    p.igual(trs, esperat, 'Transició de l\'element: la del seu primer canal')
    e.mata()


def amb_tira(p, nom='n', **k):
    e = Evo('nova', p.d / nom, **k)
    e.v('11=7'); e.v('80=1|1|12|m|Cova'); e.v('81=1|1|Tira|R:1|G:2|B:3'); e.run()
    return e


def prova_intensitat(p):
    e = amb_tira(p)
    p.igual(e.v('82=1|1|1'), '1|1|1|R:255|G:255|B:255|I:0', 'Element nou sobre canals negres: blanc, intensitat 0')
    e.v('82=1|1|1|R:200|G:100|B:50|I:255'); p.igual(e.val(1, 3), [200, 100, 50], 'V82 posa color i intensitat')
    e.v('82=1|1|1|I:128'); p.igual(e.val(1, 3), [100, 50, 25], 'Sortida = color x intensitat / 255, arrodonit')
    e.v('82=1|1|1|I:0'); p.igual(e.val(1, 3), [0, 0, 0], 'Intensitat 0: negre')
    p.igual(e.v('82=1|1|1|I:1'), '1|1|1|R:200|G:100|B:50|I:1', 'La intensitat no toca mai el color')
    e.v('71=1|' + '|'.join(e.v('71=1').split('|')[:12]) + '|Nou nom')
    p.igual(e.v('82=1|1|1'), '1|1|1|R:200|G:100|B:50|I:1', 'Canviar el nom amb V71 a intensitat 1 no espatlla el color')
    p.igual(e.v('79=1|1|128|0|64'), '1|1|128|0|64', 'V79 dona els valors finals')
    p.igual(e.v('82=1|1|1'), '1|1|1|R:255|G:0|B:128|I:128', 'V79: intensitat = el canal més alt')
    e.v('79=1|1|0|0|0'); p.igual(e.v('82=1|1|1'), '1|1|1|R:255|G:0|B:128|I:0', 'V79 tot a 0: es conserva el color')
    e.v('50=5'); e.run(); e.v('02=90'); e.run()
    p.igual([e.val(1, 3), e.v('82=1|1|1')], [[0, 90, 0], '1|1|1|R:0|G:255|B:0|I:90'], 'Control de l\'app v2 (V02)')
    e.v('82=1|1|6|R:10|G:20|B:30|I:77')
    antes = e.v('82=1|1|6')
    e.v('71=1|9|8|7|6|0|0|0|0|0|0|0|0|x')
    p.igual(e.v('82=1|1|6'), antes, 'V71 no toca les escenes 5-8')
    # reanomenar, separar i ajuntar
    e.v('82=1|1|1|R:200|G:100|B:50|I:3'); e.v('81=1|1|Altre|R:1|G:2|B:3')
    p.igual(e.v('82=1|1|1'), '1|1|1|R:200|G:100|B:50|I:3', 'Canviar el nom de l\'element no toca color ni intensitat')
    e.v('82=1|1|1|I:128'); e.v('83=1|1|5|2|20|70')
    e.v('81=1|1|Foc|I:1'); e.v('81=1|2|Torxa|I:2'); e.v('81=1|3|Hab|I:3')
    p.igual([e.val(1, 3), [e.v(f'82=1|{k}|1') for k in (1, 2, 3)]], [[100, 50, 25], ['1|1|1|I:100', '1|2|1|I:50', '1|3|1|I:25']], 'Separar en 3 llums: cada un amb el valor que es veu')
    p.igual([e.v(f'83=1|{k}|5') for k in (1, 2, 3)], [f'1|{k}|5|2|20|70' for k in (1, 2, 3)], 'I amb la transició que tenia')
    e.v('83=1|1|5|3|1|2'); e.v('81=1|2|'); e.v('81=1|3|'); r = e.v('81=1|1|Tira|R:1|G:2|B:3')
    p.igual([r, e.val(1, 3), e.v('82=1|1|1'), e.v('83=1|1|5')], ['1|1|Tira|R:1|G:2|B:3', [100, 50, 25], '1|1|1|R:255|G:128|B:64|I:100', '1|1|5|3|1|2'], 'Ajuntar en RGB: mateixa llum, color i intensitat, i la transició del primer canal')
    # afegir un W a intensitat baixa
    e.v('82=1|1|1|R:200|G:100|B:50|I:1'); e.v('81=1|1|T|R:1|G:2|B:3|W:4')
    p.igual(e.v('82=1|1|1'), '1|1|1|R:200|G:100|B:50|W:0|I:1', 'Afegir-hi un canal W no espatlla el color')
    # adreça
    e.v('82=1|1|1|I:200'); e.v('82=1|1|8|R:1|G:2|B:3|I:4'); q = ('82=1|1|1', '82=1|1|8', '83=1|1|5', '81=1|1'); a = [e.v(x) for x in q]; f = e.val(1, 4)
    e.v('80=1|3|12|m|Cova')
    p.igual([[e.v(x) for x in q], e.val(3, 6), e.val(1, 2)], [a, f, [0, 0]], 'Canviar l\'adreça (blocs trepitjats): color, intensitat i transició se\'n van amb el dispositiu')
    e.v('80=1|300|12|m|Cova'); p.igual([[e.v(x) for x in q], e.val(300, 303), e.val(3, 14)], [a, f, [0] * 12], 'Canviar l\'adreça lluny')
    e.v('80=1|300|3|m|Cova'); p.igual([e.v('81=1|1'), e.v('82=1|1|1'), e.val(300, 303)], ['1|1|T|R:1|G:2|B:3', '1|1|1|R:200|G:100|B:50|I:200', f[:3] + [0]], 'Escurçar el dispositiu i perdre el W: color i intensitat iguals')
    e.v('80=1|300|2|m|Cova'); p.igual([e.v('81=1|1'), e.val(300, 302), e.v('82=1|1|1')], ['1|1|T|R:1|G:2', f[:2] + [0], f'1|1|1|R:{f[0]}|G:{f[1]}'], 'Perdre el B: deixa de tenir intensitat virtual i es veu igual')
    e.run(3); a = [e.v(x) for x in ('80=1', '82=1|1|1', '83=1|1|5')]; e.fi(); e = Evo('nova', p.d / 'n')
    p.igual([e.v(x) for x in ('80=1', '82=1|1|1', '83=1|1|5')], a, 'Tot es conserva després de reiniciar')
    e.mata()
    # element amb E: la intensitat virtual no l'afecta
    e = Evo('nova', p.d / 'm'); e.v('80=1|1|4|m|x'); e.v('79=4|1|200'); e.v('81=1|1|T|R:1|G:2|B:3|E:4'); e.v('82=1|1|1|I:128')
    p.igual([e.val(1, 4), e.v('82=1|1|1')], [[128, 128, 128, 200], '1|1|1|R:255|G:255|B:255|E:200|I:128'], 'Els canals E i X no depenen de la intensitat virtual')
    e.mata()


def prova_atzar(p):
    """Milers de canvis a l'atzar: cap operació d'elements canvia el que es veu."""
    r = random.Random(5); e = Evo('nova', p.d / 'n'); e.v('11=7'); e.v('80=1|1|12|m|x'); mal = ''
    comps = ['R:1|G:2|B:3', 'I:1', 'R:1|G:2|B:3|W:4', 'I:4|R:1|G:2|B:3', 'R:2|G:1|B:5', 'X:1|X:2', 'R:1|G:2|B:3|E:4', '', 'G:3|R:4|B:1|W:2']
    n = 0
    for _ in range(1500):
        s = r.randrange(1, 9); f = [r.choice([0, 1, 2, 255, r.randrange(256)]) for _ in range(5)]
        if e.v(f"79=1|{s}|{'|'.join(map(str, f))}") != f"1|{s}|{'|'.join(map(str, f))}": mal = 'V79'
        a = [e.v(f'85={k}') and e.val(1, 6) for k in (1, 2, 3, 4)]
        e.v(f"81=1|1|n|{r.choice(comps)}" if r.random() < .95 else '81=1|1|')
        b = [e.v(f'85={k}') and e.val(1, 6) for k in (1, 2, 3, 4)]
        n += 1
        if a != b: mal = f'{a} {b}'
        if mal: break
    p.ok(not mal, f'{n} canvis de composició a l\'atzar: el que es veu no canvia mai', mal)
    e.mata()


def prova_transicions(p):
    e = amb_tira(p); e.v('82=1|1|1|R:255|G:255|B:255|I:0'); e.v('82=1|1|2|R:255|G:255|B:255|I:255')
    p.igual(e.v('83=1|1|1'), '1|1|1|0|0|100', 'Transició inicial: lineal, 0-100')
    e.v('83=1|1|1|0|20|60'); e.v('84=1||10|100'); e.v('50=1'); e.v('12=1')
    t = [tuple(map(int, x.split(':'))) for x in e.o('traca 1 11000000 2000 2000').split()]
    primer, ple = t[1][0] / 1e6, next(x for x, v in t if v == 255) / 1e6
    p.ok(abs(primer - 3.0) < .05 and abs(ple - 7.0) < .02, f'Inici 20 % i final 60 % d\'una transició de 10 s: comença a {primer - 1:.2f} s i acaba a {ple - 1:.2f} s', t[:3])
    e.v('12=0'); e.run()
    # app v2
    r = e.v('71=1').split('|'); e.v('71=2|' + '|'.join(['0', '255', '0', '0'] + r[4:12]) + '|')
    p.igual(e.v('83=1|1|1'), '1|1|1|0|20|60', 'V71 sense canviar la corba conserva inici i final')
    r[4] = '2'; e.v('71=2|' + '|'.join(['0', '255', '0', '0'] + r[4:12]) + '|'); p.igual(e.v('83=1|1|1'), '1|1|1|2|0|100', 'V71 amb una altra corba: 0-100, a tot l\'element')
    r[4:6] = '1', '30'; e.v('71=3|' + '|'.join(['0', '255', '0', '0'] + r[4:12]) + '|'); p.igual([e.v('83=1|1|1'), e.v('71=1').split('|')[4:6]], ['1|1|1|1|30|30', ['1', '30']], 'V71 amb un salt al 30 %')
    e.mata()


def prova_escenes(p):
    e = amb_tira(p); e.v('50=4')
    p.igual([e.v('84=?'), e.v('18=?')], ['0|4|8', '4.00'], 'Nombre inicial d\'escenes')
    for s in range(1, 9): e.v(f'84={s}|Escena {s}|{s * 7}|{s}'); e.v(f'79=1|{s}|{s * 10}|0|0')
    tot = lambda: [e.v(f'84={s}') for s in range(1, 9)] + [e.v(f'82=1|1|{s}') for s in range(1, 9)] + [e.v(f'83=1|1|{s}') for s in range(1, 9)]
    a = tot()
    e.v('84=0|8'); e.run(10)
    p.igual([e.v('84=?'), e.v('18=?')], ['0|8|8', '4.00'], 'Amb 8 escenes, V18 diu 4 i l\'EVO no baixa a 4 (10 s a Paràmetres)')
    e.v('18=4'); e.run(1); p.igual(e.v('84=?'), '0|8|8', 'L\'app v2 escriu V18=4: continua amb 8')
    e.v('18=8'); e.v('18=7'); e.run(1); p.igual([e.v('84=?'), e.v('18=?')], ['0|8|8', '4.00'], 'V18 fora d\'1-4 es refusa')
    p.igual(tot(), a, 'Passar de 4 a 8 no canvia durades, noms, valors ni transicions')
    e.v('18=3'); e.run(1); p.igual([e.v('84=?'), e.v('18=?')], ['0|3|8', '3.00'], 'L\'app v2 pot baixar a 3')
    e.v('84=0|8'); p.igual(tot(), a, 'De 8 a 3 i tornar a 8: no s\'ha perdut res')
    # V21-V28 no trepitgen V31-V35 ni es poden canviar
    e.v('50=1'); e.run(1); v = [e.v(f'{i}=?') for i in range(29, 40)]
    p.igual(v[:10], ['0.00'] * 10, 'V29-V38 queden a 0 amb 8 escenes')
    e.v('22=50'); e.run(1); p.igual(tot(), a, 'Amb 8 escenes l\'app v2 no pot canviar temps')
    # cicle de 8 escenes, fases curtes, seqüència i volta a la 1
    for s in range(1, 9): e.v(f'84={s}||1|1')
    e.v('12=1'); vistos = [int(x.split(':')[1]) for x in e.o('traca 1 1590000 1000 1000').split()]
    p.ok([x for x in vistos if x in range(10, 81, 10)][:8] == list(range(10, 81, 10)), 'Cicle de 16 fases de 0,1 s: passa per les 8 escenes', vistos)
    e.run(20, 150000, 400000); p.ok(e.v('10=?') != '0.00', 'Voltes de loop() més llargues que les fases: el cicle continua')
    e.v('85=6'); p.igual([e.val(1, 1), e.v('12=?'), e.v('85=9')], [[60], '0.00', 'ERROR|escena'], 'V85 atura el cicle i ensenya l\'escena 6')
    e.run(3); p.igual(e.val(1, 1), [60], 'I s\'hi queda')
    e.mata()


def prova_missatges(p):
    e = amb_tira(p); e.v('82=1|1|1|R:9|G:8|B:7|I:6'); e.v('84=0|8'); e.v('84=1|Nit|50|50')
    tot = lambda: [e.v(q) for q in ('71=1', '71=2', '80=1', '81=1', '81=1|1', '82=1|1|1', '83=1|1|1', '84=?', '84=1')]
    a = tot()
    casos = {'79=1': 'camps', '79=0|1|5': 'canal', '79=510|1|5': 'canal', '79=1|9|5': 'escena', '79=1|0|5': 'escena', '79=1|1|256': 'valor',
             '79=1|1|3|': 'valor', '79=1|1|x': 'valor', '82=1|1|9': 'escena', '82=1|1|1|I:256': 'atribut', '82=1|1|1|R:1|W:1': 'atribut',
             '82=1|7|1': 'element', '82=5|1|1': 'dispositiu', '83=1|1|9': 'transicio', '83=1|1|1|4|0|100': 'corba', '83=1|1|1|0|60|50': 'percentatge',
             '83=1|1|1|1|20|30': 'percentatge', '83=1|1|1|0|0|101': 'percentatge', '83=1|1|1|0': 'camps', '83=1|9|1': 'element',
             '84=9': 'escena', '84=0|9': 'nombre', '84=0|0': 'nombre', '84=1|x|0|5': 'durada', '84=1|x|5': 'camps', '84=1|x|42000|5': 'cicle',
             '85=0': 'escena', '85=x': 'escena', '81=1|2|n|I:3': 'ocupat|1'}
    mal = {q: e.v(q) for q, m in casos.items() if e.v(q) != 'ERROR|' + m}
    p.igual(mal, {}, f'{len(casos)} missatges dolents: ERROR|motiu')
    p.igual(tot(), a, 'I cap no ha canviat res')
    p.igual(e.v('64=?'), '{"tipus":"ARDMX_EVO","firmware":"3.2.1","num_canals_max":510,"pin":false,"escenes_max":8,"dispositius_max":32}', 'V64 amb escenes_max i dispositius_max')
    p.ok(e.v('84=2|' + 'à' * 20 + '|5|5').split('|')[1] == 'à' * 12, 'Nom d\'escena: 24 bytes, sense partir accents')
    e.v('84=0|4'); e.v('84=8|x|41000|900'); p.igual([e.v('84=0|8'), e.v('84=?')], ['ERROR|cicle', '0|4|8'], 'Afegir escenes que farien passar de 70 minuts es refusa')
    e.mata()


def prova_temps(p):
    """Voltes lentes i irregulars: el progrés és el del rellotge."""
    for llavor, (a, b) in enumerate([(500, 3000), (5000, 45000), (12000, 60000), (1000, 100000)]):
        res = {}
        for v in ('v22', 'nova'):
            e = Evo(v, p.d / f'{v}{a}', LLAVOR=llavor)
            e.v('71=1|0|255|255|0|0|0|0|0|0|0|0|0|'); e.v('11=7'); e.v('50=1'); e.run()
            for f, t in enumerate([5, 20, 25, 30, 35, 40, 45, 50]): e.v(f'{21 + f}={t}'); e.run()
            e.v('12=1'); t = [tuple(map(int, x.split(':'))) for x in e.o(f'traca 1 21000000 {a} {b}').split()]
            i = max(k for k, x in enumerate(t) if x[1] == 255 and x[0] < 20.5e6) if any(x[1] == 255 for x in t) else len(t) - 1
            i = next(k for k, x in enumerate(t) if x[1] == 255)
            res[v] = (t[i - 1][1], max(abs(x - y) for (_, x), (_, y) in zip(t[1:], t)), t[i][0] / 1e6)
            e.mata()
        pas = math_ceil(255 * (b + 10000) / 15e6) + 1
        ant, salt, _ = res['nova']
        p.ok(salt <= pas, f'Transició de 15 s, voltes de {a / 1000:g}-{b / 1000:g} ms: últim salt de {255 - ant} (la v2.2, de {255 - res["v22"][0]})', res)


def math_ceil(x):
    return int(-(-x // 1))


def prova_pausa(p):
    e = Evo('nova', p.d / 'n', RELLOTGE=2**32 - 30_000_000)  # micros() fa la volta a mitja prova
    e.v('71=1|0|255|0|0|0|0|0|0|0|0|0|0|'); e.v('84=1||10|1000'); e.v('77=0|0|1|0|1|33'); e.v('11=7'); e.v('50=1'); e.v('12=1')
    e.run(51); a = e.val(1, 1); e.v('13=1'); e.run(3); e.v('78=0'); f = e.val(1, 1); e.run(3)
    p.igual([a, f, e.val(1, 1)], [[127], [33], [127]], 'Pausa a mig camí: després d\'un event de prova, el canal torna al valor congelat')
    e.run(6000, 20000, 20000); p.igual(e.val(1, 1), a, 'Pausa de 100 minuts: el valor no es mou')
    e.v('13=0'); e.run(10.05); p.igual([e.val(1, 1), e.v('14=?')], [[153], '61.00'], 'En continuar, segueix on era')
    e.v('12=0'); e.run()
    # cicle de 70 minuts, passant pels 2^32 microsegons
    e.v('77=0|0|0|0|0|0'); e.v('84=0|2'); e.v('84=2||10|10'); r = e.v('84=1||10|41970')
    e.v('12=1'); e.run(1 + 4197 * .5, 20000, 20000); m = e.val(1, 1); e.run(4197 * .5 - .9, 20000, 20000); f = e.val(1, 1); t = e.v('14=?')
    p.igual([r, m, f, t], ['1||10|41970', [127], [254], '4197.00'], 'Cicle de 70 minuts: 50 % i final al seu lloc')
    p.igual(e.v('84=1||11|41970'), 'ERROR|cicle', 'Una dècima més de 70 minuts es refusa')
    e.mata()


def prova_reset(p):
    e = Evo('v22', p.d / 'n'); omple_v2(e, 3, 60); e.fi()
    z = Evo('v22', p.d / 'n'); antiga = z.o('zona nvs').split()[:2]; z.mata()
    e = Evo('nova', p.d / 'n'); e.v('80=1|1|12|m|Cova'); e.v('81=1|1|Tira|R:1|G:2|B:3'); e.v('84=0|8'); e.v('84=1|Nit|9|9'); e.run(3)
    e.v('50=4'); e.v('41=1'); e.v('42=1'); e.run(2)
    fabrica = Evo('nova', p.d / 'buida')
    q = ['80=?', '84=?', '68=?', '69=?', '00=?', '16=?', '40=?', '77=2'] + [f'84={s}' for s in range(1, 9)] + [f'71={c}' for c in range(1, 511)]
    b = [fabrica.v(x) for x in q]; fabrica.mata()
    p.igual([e.v(x) for x in q], b, 'Reset de fàbrica: igual que una placa nova')
    e.fi(); e = Evo('nova', p.d / 'n')
    p.igual([e.v(x) for x in q], b, 'Després de reiniciar, la configuració esborrada no reapareix')
    p.igual(e.o('zona nvs').split()[:2], antiga, 'La zona antiga continua intacta')
    e.mata()


def prova_malmesa(p):
    e = Evo('v22', p.d / 'n'); omple_v2(e, 4, 60); a = foto_v2(e, 60); e.fi()
    original = (p.d / 'n').read_bytes()
    def igual(e): b = foto_v2(e, 60); return {k: (a[k], b[k]) for k in a if a[k] != b[k]}
    # tall de corrent a cada escriptura de la conversió
    mal, n = {}, 0
    for tall in range(1, 200):
        (p.d / 't').write_bytes(original)
        e = Evo('nova', p.d / 't', TALL=tall); r = e.o('zona nvs')
        if r != 'TALL': e.mata(); break
        e.mata(); n += 1
        if tall % 5 and tall < 60: continue
        e = Evo('nova', p.d / 't'); mal.update(igual(e)); e.mata()
    p.ok(n > 60 and not mal, f'Tall de corrent durant la conversió ({n} punts possibles, 1 de cada 5 i tots els últims): torna a començar i queda bé', (n, mal))
    # zona corrupta
    e = Evo('nova', p.d / 'n'); e.v('68=canviat'); e.fi()
    e = Evo('nova', p.d / 'n', NVS3='corrupta'); p.igual(igual(e), {}, 'nvs3 malmesa: es reinicia només nvs3 i es torna a convertir'); e.v('68=nou'); e.fi()
    e = Evo('nova', p.d / 'n'); p.igual(e.v('68=?'), 'nou', 'I després torna a desar bé'); e.mata()
    dades = (p.d / 'n').read_bytes(); i = dades.index(b'nvs3 params'); (p.d / 'n').write_bytes(dades[:i] + dades[i:].replace(b'nvs3 params', b'nvs3 pirams', 1))
    e = Evo('nova', p.d / 'n'); p.igual(igual(e), {}, 'Paràmetres de nvs3 il·legibles: es torna a convertir'); e.mata()
    e = Evo('nova', p.d / 'n', NVS3='morta'); p.igual(igual(e), {}, 'nvs3 morta del tot: funciona amb les dades antigues, sense desar'); e.v('68=x'); e.run(3)
    p.igual(e.o('zona nvs').split()[2], '0', 'I sense escriure mai a la zona antiga'); e.mata()


def prova_auto(p):
    e = amb_tira(p); e.v('79=1|1|10|0|0'); e.v('79=1|2|200|0|0'); e.v('11=1'); e.run(1); e.v('85=2'); e.run(3)
    p.igual([e.val(1, 1), e.v('11=?')], [[200], '7.00'], 'V85 en mode Automàtic'); e.v('84=1|a|50|50'); e.fi(); e = Evo('nova', p.d / 'n')
    p.igual(e.v('11=?'), '1.00', 'En reengegar torna a Automàtic'); e.run(7.5); x = e.val(1, 1)[0]
    p.ok(90 < x < 115, 'I el cicle arrenca sol', x)
    e.v('79=1|4|77|0|0'); e.run(0.004); y = e.val(1, 1)[0]; p.ok(abs(y - x) < 3, 'Editar una altra escena amb el cicle en marxa no es veu', (x, y))
    e.v('84=0|8'); e.run(1); p.igual([e.v('10=?'), e.val(1, 1)], ['1.00', [10]], 'Canviar el nombre d\'escenes en Automàtic: el cicle torna a començar')
    e.mata()


def llegeix_tros(text, s, n, des):
    """El que ha de fer l'app amb una trama V89: (segueix, elements), o None si no és bona."""
    m = re.fullmatch(rf'!V89={s}\|{n}\|{des}\|(\d+)\|(\d+)\|([^!$]*)\$', text)
    if not m or int(m[2]) != len(m[3]): return None
    return int(m[1]), dict(x.split(':', 1) for x in m[3].split('|') if x)


def escena_v89(e, s, n):
    tot, des, trames = {}, 0, []
    while True:
        r = e.o(f'tx !V89={s}|{n}|{des}$'); trames.append((s, n, des, r))
        t = llegeix_tros(r, s, n, des)
        if t is None: return r, trames
        tot.update(t[1]); des = t[0]
        if not des: return tot, trames


def escena_v82(e, s, n):
    """La mateixa escena, llegida amb V81, V82 i V83."""
    llista = e.v(f'81={n}').split('|')[1]
    f = {}
    for x in filter(None, llista.split(',')):
        v = ','.join(a.split(':')[1] for a in e.v(f'82={n}|{x}|{s}').split('|')[3:])
        f[x] = v + ':' + ','.join(e.v(f'83={n}|{x}|{s}').split('|')[3:])
    return f


def xarxa_atzar(e, r):
    """Dispositius i elements a l'atzar, amb números desordenats, valors i transicions."""
    e.v('11=7'); e.run()
    lliure, disp = 1, []
    for n in r.sample(range(1, 33), r.randint(1, 6)):
        canals = r.choice([1, 4, 12, 40, 120])
        if lliure + canals > 510: break
        assert e.v(f'80={n}|{lliure}|{canals}|m|D{n}') == f'{n}|{lliure}|{canals}|m|D{n}'
        lliure += canals; disp.append(n)
        pos, nums = 1, r.sample(range(1, 256), canals)
        while pos <= canals:
            at = r.choice(['I', 'I', 'RGB', 'BGR', 'RGBW', 'IRGB', 'IRGBWEXX', 'X', 'IX' + 'X' * 10])[:canals - pos + 1]
            x = nums.pop()
            e.v(f"81={n}|{x}|E{x}|" + '|'.join(f'{a}:{pos + k}' for k, a in enumerate(at)))
            pos += len(at) + r.choice([0, 0, 1])
            for s in range(1, 9):
                ats = [a for a in dict.fromkeys(at) if a != 'X'] + (['I'] if set('RGB') <= set(at) and 'I' not in at else [])
                e.v(f'82={n}|{x}|{s}' + ''.join(f'|{a}:{r.choice([0, 255, r.randrange(256)])}' for a in ats))
                c = r.randrange(4); a, b = sorted((r.randrange(101), r.randrange(101)))
                e.v(f'83={n}|{x}|{s}|{c}|{a}|{a if c == 1 else b}')
    return disp


def prova_v89(p):
    mal, elements, trossos, maxim, paquets, trames = [], 0, 0, 0, set(), []
    for llavor in range(25):
        e = Evo('nova', p.d / f'n{llavor}'); r = random.Random(llavor); disp = xarxa_atzar(e, r)
        if llavor % 2: e.v('84=0|8'); e.v('50=1'); e.v('12=1'); e.run(7)  # i amb el cicle en marxa
        for n in disp:
            for s in range(1, 9):
                a, t = escena_v89(e, s, n); b = escena_v82(e, s, n)
                paquets.add(len(e.o('paquets').split()) if s == 1 else 1)
                if a != b or list(a) != sorted(a, key=int): mal.append((llavor, n, s, a, b))
                elements += len(b); trossos += len(t); maxim = max(maxim, *(len(x[3]) for x in t))
                trames += r.sample(t, 1)
        e.mata()
    p.igual(mal[:1], [], f'V89 igual que V82 i V83: {elements} elements en 25 pessebres a l\'atzar, la meitat amb el cicle en marxa ({trossos} trossos)')
    p.ok(maxim <= 240, f'El tros més llarg fa {maxim} bytes (màxim 240)', maxim)
    # paquets de 20 bytes: treure'n qualsevol combinació mai dona una trama bona i equivocada
    casos = enganys = 0
    for s, n, des, t in trames[::7] + sorted(trames, key=lambda x: -len(x[3]))[:20]:
        parts, bo = [t[i:i + 20] for i in range(0, len(t), 20)], llegeix_tros(t, s, n, des)
        for m in range(2 ** len(parts) - 1):
            x = llegeix_tros(''.join(q for k, q in enumerate(parts) if m >> k & 1), s, n, des)
            casos += 1; enganys += x is not None and x != bo
    p.ok(not enganys, f'Paquets de 20 bytes perduts: {casos} combinacions, l\'app sempre se n\'adona', enganys)
    e = Evo('nova', p.d / 'mtu', MTU=23); disp = xarxa_atzar(e, random.Random(3))
    p.ok(all(escena_v89(e, s, n)[0] == escena_v82(e, s, n) for n in disp for s in range(1, 9)), 'Amb paquets de 20 bytes i cap de perdut, també es llegeix igual')
    e.mata()


def prova_v89_desats(p):
    e = amb_tira(p); e.v('81=1|2|Pobla|I:4'); e.run()
    e.v('82=1|1|1|R:200|G:100|B:7|I:0'); e.v('85=1'); e.run()
    p.igual([e.v('89=1|1|0'), e.dmx(1, 3)], ['1|1|0|0|33|1:200,100,7,0:0,0,100|2:0:0,0,100', [0, 0, 0]], 'Intensitat 0: el color desat es llegeix bé, i pel DMX surt 0')
    e.v('82=1|1|1|I:51'); e.run()
    p.igual([llegeix_tros(e.o('tx !V89=1|1|0$'), 1, 1, 0)[1]['1'], e.dmx(1, 3)], ['200,100,7,51:0,0,100', [40, 20, 1]], 'Intensitat 51: color 200,100,7 desat, i pel DMX surt 40,20,1')
    e.v('87=1|1'); e.run()
    p.igual([llegeix_tros(e.o('tx !V89=1|1|0$'), 1, 1, 0)[1]['1'], e.dmx(1, 3)], ['200,100,7,51:0,0,100', [255] * 3], 'Durant una «Prova», V89 també dona el que hi ha desat')
    mal = {q: e.v(q) for q, m in {'89=0|1|0': 'escena', '89=9|1|0': 'escena', '89=1|2|0': 'dispositiu', '89=1|33|0': 'dispositiu', '89=1|1': 'camps', '89=1|1|0|0': 'camps',
           '89=1|1|256': 'camps', '89=1|1|x': 'camps', '89=x|1|0': 'escena', '87=1': 'camps', '87=1|1|1': 'camps', '87=2|1': 'dispositiu', '87=1|9': 'element', '87=x|1': 'dispositiu'}.items() if e.v(q) != 'ERROR|' + m}
    p.igual(mal, {}, '14 missatges V87 i V89 dolents: ERROR|motiu')
    p.igual([e.v('89=1|1|2'), e.v('89=1|1|1')], ['1|1|2|0|0|', '1|1|1|0|11|2:0:0,0,100'], 'Continuar des d\'un element, o després de l\'últim')
    e.v('81=1|1|'); p.igual(e.v('89=1|1|1'), '1|1|1|0|11|2:0:0,0,100', 'Si l\'element d\'on es continua ja no hi és, segueix bé')
    e.mata()


def parella(p, nom, prepara):
    """Dos EVO iguals: a l'un s'hi faran proves (V87) i a l'altre no."""
    evos = [Evo('nova', p.d / f'{nom}{k}') for k in 'ab']
    for e in evos:
        e.v('11=7'); e.v('80=1|1|12|m|Un'); e.v('80=2|13|12|m|Dos')
        e.v('81=1|1|Tira|R:1|G:2|B:3'); e.v('81=1|2|Pobla|I:4'); e.v('81=1|3|Focus|I:5|R:6|G:7|B:8|W:9|E:10|X:11|X:12'); e.v('81=2|1|Altra|R:1|G:2|B:3')
        for s, v in ((1, '10|20|30|40|50|60|70|80|90|100|110|120|5|6|7'), (2, '200|0|90|140|250|0|70|180|0|10|210|20|250|60|70')): e.v(f'79=1|{s}|{v}')
        e.v('84=0|2'); e.v('84=1||30|60'); e.v('84=2||30|60'); e.v('50=1'); prepara(e); e.run(.1, 1000, 1000)
    return evos


PROVATS = {(1, 1): '1R 2G 3B', (1, 2): '4I', (1, 3): '5I 6R 7G 8B 9W 10E', (2, 1): '13R 14G 15B'}


def engega(a, n, x):
    """V87 a l'EVO a. Torna la prova que s'ha de veure: (canals, si comença encès)."""
    c = {int(k[:-1]): k[-1] for k in PROVATS[n, x].split()}; d = a.dmx(1, 24)
    color = [d[k - 1] for k in c if c[k] in 'RGBW']; i = [d[k - 1] for k in c if c[k] == 'I']
    llum = max(color) * (i[0] if i else 255) / 255 if color else i[0]
    r = a.v(f'87={n}|{x}')
    assert r == f'{n}|{x}|30', r
    return c, llum < 128


def compara(a, b, segons, prova=None, t=0):
    """Avança tots dos EVO i torna quantes mostres no quadren: igual que l'altre, tret de l'element
    que fa pampallugues des de fa t segons. Als canvis hi ha un marge de dos enviaments (50 ms)."""
    mal = 0
    for k in range(1, round(segons / .025) + 1):
        for e in (a, b): e.run(.025, 1000, 1000)
        x, y, bons = a.dmx(1, 24), b.dmx(1, 24), []
        for marge in (0, .025, .05):
            z = list(y)
            if prova:
                canals, primer = prova; ences = (int(max(0, t + k * .025 - marge + 1e-6) / .5) % 2 == 0) == primer
                for c, at in canals.items(): z[c - 1] = 255 if ences and at != 'E' else 0
            bons.append(z)
        mal += x not in bons
    return mal


def prova_v87(p):
    casos = {
        'cicle engegat': (lambda e: (e.v('12=1'), e.run(4)), None),
        'cicle en pausa': (lambda e: (e.v('12=1'), e.run(5), e.v('13=1')), None),
        'en pausa, i es reprèn durant la prova': (lambda e: (e.v('12=1'), e.run(5), e.v('13=1')), lambda e: e.v('13=0')),
        'cicle engegat, i s\'atura durant la prova': (lambda e: (e.v('12=1'), e.run(4)), lambda e: e.v('12=0')),
        'escena fixa': (lambda e: e.v('85=1'), None),
        'escena fixa amb molta llum': (lambda e: e.v('85=2'), None),
        'escena fixa, i es canvia d\'escena': (lambda e: e.v('85=1'), lambda e: e.v('85=2')),
        'color fix canviat amb V82 durant la prova': (lambda e: e.v('85=1'), lambda e: (e.v('82=1|1|1|R:1|G:222|B:33|I:200'), e.v('82=1|2|1|I:99'), e.v('82=1|3|1|I:7|G:8|E:9|X:3'))),
        'intensitat posada a 0 durant la prova': (lambda e: e.v('85=1'), lambda e: (e.v('82=1|1|1|I:0'), e.v('82=1|2|1|I:0'), e.v('82=1|3|1|I:0'))),
        'color fix canviat amb V79 (valors finals)': (lambda e: e.v('85=1'), lambda e: e.v('79=1|1|9|8|7|6|5|4|3|2|1|0|11|12')),
        'color fix canviat amb els controls de l\'app v2': (lambda e: (e.v('85=1'), e.v('50=5'), e.run(.1), e.v('04=1'), e.run(.1)), lambda e: (e.v('01=77'), e.run(.002, 1000, 1000), e.v('02=88'))),
        'un event força un canal durant la prova': (lambda e: (e.v('77=0|0|1|0|1|33'), e.v('77=1|0|1|0|4|44'), e.v('85=1')), lambda e: (e.v('78=0'), e.v('78=1'))),
        'color canviat amb el cicle engegat': (lambda e: (e.v('12=1'), e.run(1)), lambda e: (e.v('82=1|1|1|R:1|G:222|B:33|I:200'), e.v('82=1|1|2|G:3'))),
    }
    inicis = set()
    for j, (nom, (prepara, durant)) in enumerate(casos.items()):
        mal, dif = {}, 0
        for x in (1, 2, 3):
            a, b = parella(p, f'v{j}_{x}', prepara)
            f = engega(a, 1, x); inicis.add(f[1])
            m = [compara(a, b, 1.2, f)]
            if durant:
                antiga = b.dmx(1, 24)
                for e in (a, b): durant(e)
            m += [compara(a, b, 1.75, f, 1.2)]
            for e in (a, b): e.run(.1, 1000, 1000)  # el final, amb un marge de dos enviaments
            m += [compara(a, b, 4), a.dmx(1, 24) != b.dmx(1, 24)]
            if durant: dif += b.dmx(1, 24) != antiga
            if any(m): mal[x] = m
            a.mata(); b.mata()
        p.igual(mal, {}, f'Prova amb {nom}: tres pampallugues i, en acabar, el valor d\'aquell moment (tira, llum i focus)')
        if durant and 'canviat' in nom and 'cicle' not in nom: p.ok(dif > 0, '    i el valor nou és diferent del d\'abans, no és un cas buit', dif)
    p.igual(inicis, {True, False}, 'Entre aquests casos n\'hi ha que comencen encesos i que comencen apagats')


def prova_v87_inici(p):
    e = amb_tira(p, 'x'); e.v('81=1|2|Motor|E:4|X:5'); e.v('81=1|3|Llum|I:6'); e.v('81=1|4|Focus|I:7|R:8|G:9|B:10'); e.v('85=1')
    p.igual([e.v('87=1|2'), e.v('87=1|1'), e.v('87=1|3')], ['ERROR|atribut', '1|1|30', '1|3|30'], 'Un element només amb E o X no es pot provar'); e.v('87=0')

    def seq(x, canal, posa):
        """El que fa un canal al mig de cada mig segon, i un cop acabada la prova."""
        e.v(posa); e.run(.1); e.v(f'87=1|{x}'); r = []; e.run(.25)
        for _ in range(7): r += e.dmx(canal, canal); e.run(.5)
        return r
    enc, apa = [255, 0] * 3, [0, 255] * 3
    p.igual([seq(3, 6, f'82=1|3|1|I:{v}') for v in (0, 40, 127, 128, 200, 255)], [enc + [0], enc + [40], enc + [127], apa + [128], apa + [200], apa + [255]],
            'Llum: per sota de la meitat primer s\'encén; a partir de 128 primer s\'apaga; després torna al seu valor')
    p.igual([seq(1, 2, '82=1|1|1|' + t) for t in ('R:255|G:255|B:255|I:255', 'R:255|G:0|B:0|I:255', 'R:255|G:0|B:0|I:0', 'R:255|G:0|B:0|I:60')],
            [apa + [255], apa + [0], enc + [0], enc + [0]], 'Tira: blanc ple i vermell ple comencen apagats; intensitat a 0 o fluixa, encesos')
    p.igual([seq(4, 8, '82=1|4|1|' + t) for t in ('I:0|R:255|G:255|B:255', 'I:255|R:0|G:0|B:0', 'I:255|R:200|G:0|B:0', 'I:100|R:255|G:0|B:0')],
            [enc + [255], enc + [0], apa + [200], enc + [255]], 'Focus amb canal d\'intensitat: mira la llum que fa de debò (color per intensitat)')
    e.v('82=1|3|1|I:0'); e.run(.1); r = []
    for espera in (.25, .25, .25): e.v('87=1|3'); e.run(espera); r += e.dmx(6, 6)
    p.igual(r, [255, 0, 255], 'Si es repeteix a mitja prova, comença pel contrari del que es veu en aquell instant')
    e.v('87=0'); e.run(4); z = e.o('zona nvs3'); e.v('87=1|1'); e.v('89=1|1|0'); e.run(6); p.igual(e.o('zona nvs3'), z, 'Provar i llegir no desa res'); e.mata()
    e = Evo('nova', p.d / 'volta', RELLOTGE=(2**32 - 1500) * 1000 - 100_000); e.v('11=7'); e.v('80=1|1|12|m|C'); e.v('81=1|1|L|I:1'); e.run(.1)
    p.igual(seq(1, 1, '82=1|1|1|I:0'), enc + [0], 'Les pampallugues van bé també quan millis() fa la volta (cada 49 dies)'); e.mata()


def prova_v87_dues(p):
    def cua(a, b):
        for e in (a, b): e.run(.1, 1000, 1000)
        return compara(a, b, 1)
    a, b = parella(p, 'd', lambda e: (e.v('12=1'), e.run(4)))
    m = [compara(a, b, 1, engega(a, 1, 1)), compara(a, b, 2.95, engega(a, 1, 2)), cua(a, b)]
    p.igual(m, [0, 0, 0], 'Una segona prova acaba la primera a l\'instant i dura 3 s sencers')
    m = [compara(a, b, 1.8, engega(a, 2, 1)), compara(a, b, 2.95, engega(a, 2, 1)), cua(a, b)]
    p.igual(m, [0, 0, 0], 'Repetir la mateixa torna a comptar 3 s')
    f = engega(a, 1, 1); m = [compara(a, b, 1, f), a.v('87=9|9'), compara(a, b, 1, f, 1)]
    p.igual(m, [0, 'ERROR|dispositiu', 0], 'Un V87 dolent no toca la prova en marxa')
    m = [a.v('87=0')]
    for e in (a, b): e.run(.05, 1000, 1000)
    p.igual(m + [compara(a, b, 1), a.v('87=0')], ['0', 0, '0'], 'V87=0 l\'acaba abans d\'hora')
    f = engega(a, 1, 1); a.o('ble 0')
    p.igual([compara(a, b, 2.95, f), cua(a, b)], [0, 0], 'Si es talla el Bluetooth, s\'acaba sola als 3 s'); a.o('ble 1')
    mal = []
    for canvi in ('81=1|1|Tira|R:1|G:2', '81=1|1|', '80=1|0', '80=1|30|12|m|Un', '80=1|1|2|m|Un'):
        a.mata(); b.mata(); a, b = parella(p, 'c' + re.sub(r'\W', '', canvi), lambda e: e.v('85=1'))
        compara(a, b, .3, engega(a, 1, 1))
        for e in (a, b): e.v(canvi); e.run(.05, 1000, 1000)
        x = [e.o('dmx 1 45') for e in (a, b)]
        if x[0] != x[1]: mal.append((canvi, x))
    p.igual(mal, [], 'Canviar o treure l\'element, o treure, moure o escurçar el dispositiu, acaba la prova')
    a.mata(); b.mata()


def amb_cicle(p, nom, escenes=3, **k):
    """Tres escenes de 2 s i transicions d'1 s, amb un llum a 10, 100 i 200."""
    e = Evo('nova', p.d / nom, **k); e.v('11=7'); e.v('80=1|1|12|m|C'); e.v('81=1|1|L|I:1'); e.run()
    for s in range(1, 9): e.v(f'84={s}||20|10'); e.v(f'82=1|1|{s}|I:{[10, 100, 200, 40, 50, 60, 70, 80][s - 1]}')
    e.v(f'84=0|{escenes}'); e.run()
    return e


def prem(e, segons=.1):
    e.o('pin 0'); e.run(segons); e.o('pin 1'); e.run(.02)


def cicle(e):
    r = e.v('88=?'); assert re.fullmatch(r'\d+(\|\d+){7}', r), r
    return [int(x) for x in r.split('|')]


def prova_v88(p):
    e = amb_cicle(p, 'a')
    p.igual([e.v('88=?'), e.val(1, 1)], ['0|0|0|0|90|0|0|0', [10]], 'Aturat, i el final encara no triat')
    p.igual(e.v('88=1'), '1|1|0|0|90|1|0|0', 'V88=1 engega, i desa «Torna a començar» si no era triat')
    e.run(2.5, 1000, 1000); a = cicle(e)
    p.ok(a[:2] == [1, 2] and a[2] in (4, 5) and a[3] == a[2] + 20 and 50 < e.val(1, 1)[0] < 60, 'Als 2,5 s: transició de l\'1 a la 2, a mig camí', (a, e.val(1, 1)))
    p.igual([e.v('88=1'), cicle(e)], ['|'.join(map(str, a)), a], 'Repetir V88=1 no torna a començar')
    v = e.val(1, 1); q = e.v('88=2'); e.run(500, 20000, 20000)
    p.igual([q[0], e.v('88=2'), e.val(1, 1)], ['2', q, v], 'En pausa: el valor i el temps no es mouen, i repetir V88=2 no canvia res')
    r = e.v('88=1'); e.run(.3, 1000, 1000); b = cicle(e)
    p.ok(r[0] == '1' and b[1] == 2 and b[2] - a[2] in (2, 3, 4), 'V88=1 en pausa continua on era', (a, r, b))
    e.run(9, 1000, 1000); c = cicle(e); p.igual([c[0], c[1]], [1, 2], 'En acabar torna a començar')
    r = e.v('88=0'); p.igual([r, e.v('88=0'), e.val(1, 1), e.v('88=2')], ['0|0|0|0|90|1|0|0', r, [10], r], 'V88=0 atura a l\'escena 1; repetir-lo, o fer pausa aturat, no canvia res')
    e.run(30); p.igual([e.v('88=?'), e.val(1, 1)], [r, [10]], 'I continua aturat')
    z = e.o('zona nvs3')
    for m in ('88=1', '88=2', '88=1', '88=0'): e.v(m); e.run(4)
    p.igual(e.o('zona nvs3'), z, 'Engegar, pausar i aturar no desa res si el final ja és triat')
    p.igual([e.v(f'88={x}') for x in ('3', 'final|3', 'final|0', 'final', '', '1|1', 'x')], ['ERROR|ordre'] * 7, 'Una ordre dolenta es refusa'); p.igual(e.v('88=?'), r, 'I no canvia res')
    e.fi(); e = Evo('nova', p.d / 'a'); e.run(2.5, 1000, 1000)
    p.igual(cicle(e)[:2], [1, 2], 'L\'endemà, en tornar el corrent, el cicle s\'engega sol'); e.mata()
    # fases: cada valor, comparat amb el DMX
    e = amb_cicle(p, 'f'); e.v('88=1'); mal = []; ds = 0
    for k in range(1, 180):
        e.run(.1, 1000, 1000); s, f, tf, tc, tot = cicle(e)[:5]; d = e.val(1, 1)[0]
        x = [10, 100, 200, 10]; i = (f - 1) // 2; bo = x[i] if f % 2 else x[i] + (x[i + 1] - x[i]) * tf / 10
        if abs(tc - k % 90) > 1 and abs(tc - k % 90) < 89 or tc != (f - 1) // 2 * 30 + (f % 2 == 0) * 20 + tf or abs(d - bo) > 21: mal.append((k, f, tf, tc, d))
    p.igual(mal, [], 'Durant 18 s, la fase i els temps que diu quadren amb el rellotge i amb el DMX'); e.mata()


def prova_v88_polsador(p):
    e = amb_cicle(p, 'a')
    p.igual([e.v('88=final|2'), e.v('88=final|2')], ['3|0|0|0|90|2|0|0'] * 2, '«Espera el polsador» amb el cicle aturat: queda esperant, sense engegar')
    e.run(20); p.igual(cicle(e)[0], 3, 'S\'espera el temps que calgui')
    prem(e); a = cicle(e); e.run(9.2); p.igual([a[:2], e.v('88=?')], [[1, 1], '3|0|0|0|90|2|0|0'], 'El polsador l\'engega, fa una volta i torna a esperar')
    prem(e); e.run(2.5); e.v('88=2'); a = e.v('88=?'); prem(e); prem(e); p.igual(e.v('88=?'), a, 'En pausa, el polsador no fa res')
    e.v('88=1'); e.run(.2); p.igual(cicle(e)[:2], [1, 2], 'I continua on era')
    p.igual(e.v('88=0'), '3|0|0|0|90|2|0|0', 'Aturar-lo deixa el polsador a punt'); e.run(3); prem(e); p.igual(cicle(e)[0], 1, 'I torna a engegar-lo')
    e.v('88=0'); p.igual(e.v('88=1')[:3], '1|1', 'També s\'engega des de l\'app'); e.run(9.2); p.igual(cicle(e)[0], 3, 'I en acabar espera el polsador')
    # mentre s'edita
    e.v('85=2'); prem(e); prem(e); e.run(1); p.igual([e.v('88=?'), e.val(1, 1)], ['0|0|0|0|90|2|0|2', [100]], 'Editant una escena (V85), el polsador no fa res')
    e.v('88=final|2'); prem(e); p.igual([cicle(e)[0], e.val(1, 1)], [0, [100]], 'Ni que es torni a triar el final')
    e.v('88=final|1'); e.v('88=final|2'); prem(e); p.igual([cicle(e)[0], e.val(1, 1)], [0, [100]], 'Ni que es canviï i es torni a canviar')
    x = e.v('88=0'); p.igual([x, e.val(1, 1)], ['0|0|0|0|90|2|0|2', [100]], 'V88=0 tampoc no toca l\'edició'); e.o('pin 0'); r = e.v('88=desat'); e.run(1); p.igual([r, e.v('88=?'), e.val(1, 1)], ['3|0|0|0|90|2|0|0'] * 2 + [[10]], 'V88=desat acaba l\'edició i espera el polsador; si el polsador ja era premut, no compta')
    e.o('pin 1'); e.run(.1); prem(e); p.igual(cicle(e)[0], 1, 'Quan es torna a prémer, sí')
    e.v('88=0'); e.v('85=3'); e.fi(); e = Evo('nova', p.d / 'a'); e.run(5)
    p.igual([e.v('88=?'), e.val(1, 1)], ['3|0|0|0|90|2|0|0', [10]], 'Tall de corrent editant: en tornar, espera el polsador'); prem(e); p.igual(cicle(e)[0], 1, 'I el polsador va')
    # canviar el final en marxa i en pausa
    e.run(2.5, 1000, 1000); a = cicle(e); b = [int(x) for x in e.v('88=final|1').split('|')]; p.igual([b[:5], b[5]], [a[:5], 1], 'Canviar el final en marxa no toca el cicle')
    e.run(9); p.igual(cicle(e)[0], 1, 'Ara torna a començar'); e.v('88=2'); a = cicle(e); e.v('88=final|2'); p.igual(cicle(e)[:5], a[:5], 'Canviar-lo en pausa tampoc')
    e.v('88=1'); e.run(10); p.igual(cicle(e)[0], 3, 'I en acabar espera el polsador'); e.v('88=final|1'); e.run(5); p.igual(e.v('88=?'), '0|0|0|0|90|1|0|0', 'De l\'espera a «Torna a començar»: aturat, no s\'engega sol'); e.mata()


def prova_v88_fix(p):
    # escena fixa desada des de l'app v2 i pessebre d'una sola escena
    for mode, llum in ((3, 10), (4, 100), (5, 200)):
        e = amb_cicle(p, f'm{mode}'); e.v(f'11={mode}'); e.run(1); a = [e.val(1, 1), cicle(e)[0]]; e.fi()
        e = Evo('nova', p.d / f'm{mode}'); e.run(30); p.igual([a, e.val(1, 1), e.v('88=?')], [[[llum], 0], [llum], f'0|0|0|0|90|3|{mode - 2}|0'], f'Escena {mode - 2} fixa des de l\'app v2: en donar corrent, l\'ensenya')
        e.v('85=1'); e.run(3); e.v('88=0'); e.fi(); e = Evo('nova', p.d / f'm{mode}'); e.run(5); p.igual(e.val(1, 1), [llum], '    i configurar una escena des de l\'app no la fa perdre'); e.mata()
    for abans in ('7', '1', '2'):
        e = amb_cicle(p, 'u' + abans); e.v('11=' + abans); e.run(1); e.v('84=0|1'); e.run(3); p.igual([e.v('88=1'), e.v('88=final|1'), e.v('88=final|2')], ['ERROR|escenes'] * 3, f'Una sola escena (abans V11={abans}): no es pot engegar')
        a = [e.val(1, 1), cicle(e)[1]]; e.fi(); e = Evo('nova', p.d / ('u' + abans)); e.run(30); p.igual([a, e.val(1, 1)], [[[10], 0], [10]], '    i en donar corrent la torna a ensenyar')
        e.v('84=0|2'); e.v('88=1'); e.run(1); p.igual(cicle(e)[0], 1, '    i si s\'hi afegeix una escena, el cicle s\'engega'); e.fi()
        e = Evo('nova', p.d / ('u' + abans)); e.run(1); p.igual([cicle(e)[0], cicle(e)[5]], [3, 2] if abans == '2' else [1, 1], '    i l\'endemà fa el que hi havia desat'); e.mata()
    # igual que la v3.1 en donar corrent
    vella = VELLA
    for mode in range(1, 8):
        for n in (1, 3):
            r = []
            for v in (vella, 'nova'):
                e = Evo(v, p.d / f'{v}{mode}{n}'); e.v('80=1|1|12|m|C'); e.v('81=1|1|L|I:1')
                for s in range(1, 5): e.v(f'84={s}||20|10'); e.v(f'82=1|1|{s}|I:{s * 40}')
                e.v(f'84=0|{n}'); e.v(f'11={mode}'); e.fi(); e = Evo(v, p.d / f'{v}{mode}{n}'); x = []
                for _ in range(120): e.run(.1, 1000, 1000); x += e.val(1, 1)
                r.append((x, e.v('11=?'))); e.mata()
            if r[0] != r[1]: p.igual(r[1], r[0], f'V11={mode}, {n} escenes'); return
    p.ok(True, 'En donar corrent, amb els 7 modes i 1 o 3 escenes, fa el mateix que el firmware 3.1 (12 s de DMX)')


def prova_v88_musica(p):
    r = {}
    for nom, versio, ordres in (('v2.2', 'v22', ['12=1', '13=1', '13=0', '12=0']), ('v2', 'nova', ['12=1', '13=1', '13=0', '12=0']), ('V88', 'nova', ['88=1', '88=2', '88=1', '88=0'])):
        for ev in (0, 1):
            e = Evo(versio, p.d / f'{nom}{ev}', MUSICA=1); e.v('11=7'); e.v('50=4'); e.v('00=3'); e.run(1); e.v('50=1'); e.run(1)
            for f in range(8): e.v(f'{21 + f}={(f + 1) * 2}'); e.run()
            if ev: e.v('77=0|1|2|5|0|0')
            e.run(9); e.o('musica'); x = []
            for m in ordres: e.v(m); e.run(3.5 if m == '12=1' or m == '88=1' else 1); x.append(e.o('musica').split())
            r[nom, ev] = x; e.mata()
    p.igual(r['V88', 0], [['toca3'], ['pausa'], ['segueix'], ['atura']], 'Música: engegar, pausar, continuar i aturar')
    p.igual([r['V88', 0], r['V88', 1]], [r['v2', 0], r['v2', 1]], 'Les mateixes ordres que des de les pantalles v2, amb i sense events de so')
    p.igual([r['V88', 0], r['V88', 1]], [r['v2.2', 0], r['v2.2', 1]], 'I que el firmware v2.2')
    e = amb_cicle(p, 'm', MUSICA=1); e.v('50=4'); e.v('00=2'); e.run(9); e.o('musica'); e.v('88=1'); e.run(18.5)
    p.igual(e.o('musica').split(), ['toca2'] * 3, 'A cada volta torna a començar la cançó')
    for m in ('88=1', '88=1'): e.v(m)
    e.v('88=2'); e.v('88=2'); e.v('88=0'); e.v('88=0'); p.igual(e.o('musica').split(), ['pausa', 'atura'], 'Repetir missatges no repeteix ordres a la música')
    e.v('88=final|2'); e.run(1); e.o('musica'); prem(e); e.run(9.5); p.igual(e.o('musica').split(), ['toca2', 'atura'], 'Amb el polsador: sona una volta i calla'); e.mata()


def prova_v88_canvis(p):
    def a_fase(nom, f, final=1, escenes=8, pausa=False):
        e = amb_cicle(p, nom, escenes); e.v(f'88=final|{final}'); e.v('88=1'); e.run((f - 1) // 2 * 3 + (2.4 if f % 2 == 0 else .5), 1000, 1000)
        if pausa: e.v('88=2')
        assert cicle(e)[1] == f, (f, cicle(e)); return e
    mal = []
    for final in (1, 2):
        for pausa in (False, True):
            for f in range(1, 17):
                for n in (2, 3, 7):
                    e = a_fase(f'{final}{pausa}{f}_{n}', f, final, 8, pausa); a = cicle(e); r = e.v(f'84=0|{n}'); b = cicle(e)
                    bo = [2 if pausa else 1] + ([f, a[2]] if f <= n * 2 else [1, 0])
                    if r != f'0|{n}|8' or b[:3] != bo or b[4] != n * 30: mal.append((final, pausa, f, n, a, b))
                    if f > n * 2 and e.val(1, 1) != [10]: mal.append(('dmx', f, n))
                    if pausa: e.v('88=1')
                    e.run(n * 3 + 1, 1000, 1000); c = cicle(e)[0]
                    if c != (3 if final == 2 else 1): mal.append(('penjat', final, pausa, f, n, c))
                    e.mata()
    p.igual(mal, [], 'Passar de 8 a 2, 3 o 7 escenes des de cada fase, en marxa i en pausa: segueix, o va a l\'escena 1 si la fase ja no hi és')
    e = amb_cicle(p, 'mus', 3, MUSICA=1); e.v('50=4'); e.v('00=2'); e.run(9); e.v('88=1'); e.run(7); e.v('88=2'); e.run(60); e.o('musica'); e.v('84=0|2'); a = [e.o('musica').split(), cicle(e)[:3]]
    e.run(5); e.v('88=1'); e.run(1, 1000, 1000); b = cicle(e); p.ok(a == [['toca2', 'pausa'], [2, 1, 0]] and b[:2] == [1, 1] and b[2] in (9, 10), 'El mateix després d\'una pausa llarga: espera a l\'escena 1 amb la música en pausa, i continua des del principi', (a, b)); e.mata()
    e = a_fase('u', 5); e.v('84=0|1'); e.run(3); p.igual([cicle(e)[:2], e.val(1, 1)], [[0, 0], [10]], 'Reduir a una sola escena en marxa: s\'atura a l\'escena 1'); e.mata()
    e = amb_cicle(p, 'v2', 4); e.v('50=1'); e.run(); e.v('12=1'); e.run(6.5); e.v('50=4'); e.v('18=2'); e.run(.1); p.igual([cicle(e)[0], e.v('84=?')], [0, '0|2|8'], 'Reduir-les des de l\'app v2 atura el cicle, com sempre'); e.mata()
    # durades en marxa
    mal = []
    for pausa in (False, True):
        for f, m in ((1, '84=1||2|10'), (2, '84=1||20|1'), (3, '84=2||1|10'), (4, '84=2||20|2')):
            e = a_fase(f'd{pausa}{f}', f, 1, 3); e.run(.3, 1000, 1000)
            if pausa: e.v('88=2')
            e.v(m); x = cicle(e)
            if pausa: e.v('88=1')
            e.run(.1, 1000, 1000); y = cicle(e)
            if x[1] != f or y[1] != f + 1 or y[2] > 2: mal.append((pausa, f, x, y))
            e.mata()
    p.igual(mal, [], 'Escurçar la fase actual per sota del temps que ja porta: passa a la següent, que dura sencera')
    e = a_fase('l', 1, 1, 3); a = cicle(e); e.v('84=1||50|10'); b = cicle(e); e.run(4, 1000, 1000); c = cicle(e)
    p.ok(b[:4] == a[:4] and b[4] == 120 and c[1] == 1, 'Allargar-la: segueix i no torna a començar', (a, b, c)); e.mata()


def prova_v88_v2(p):
    # amb les pantalles v2 (l'app de la Store), V88 entén el que fan i hi conviu
    e = amb_cicle(p, 'a'); e.v('50=1'); e.v('12=1'); e.run(2.5, 1000, 1000); a = cicle(e); e.v('88=2'); e.run(1); b = [e.v('12=?'), e.v('13=?'), cicle(e)[0]]
    p.igual([a[:2], a[5], b], [[1, 2], 0, ['1.00', '1.00', 2]], 'Engegat des de la v2: V88 el veu i el pausa, i la v2 veu la pausa')
    e.v('13=0'); e.run(.1); p.igual(cicle(e)[:2], [1, 2], 'La v2 el continua'); e.v('13=1'); e.run(.1); e.v('88=1'); e.run(.1); p.igual([cicle(e)[0], e.v('13=?')], [1, '0.00'], 'V88 continua una pausa de la v2')
    e.v('12=0'); e.run(.1); p.igual(cicle(e)[0], 0, 'La v2 l\'atura'); e.v('12=1'); e.run(.1); e.v('88=0'); e.run(1); p.igual([cicle(e)[0], e.v('12=?'), e.v('10=?')], [0, '0.00', '0.00'], 'V88 atura el que ha engegat la v2')
    e.v('12=1'); e.run(2.5); a = cicle(e); e.v('88=final|2'); b = cicle(e); e.run(8); p.igual([b[:5], cicle(e)[0]], [a[:5], 3], 'Triar el polsador amb un cicle de la v2 en marxa: acaba la volta i espera')
    e.v('11=7'); e.v('50=1'); e.run(.1); e.v('12=1'); e.run(1); p.igual([cicle(e)[0], e.v('10=?')], [1, '1.00'], 'Després, les pantalles v2 continuen anant'); e.v('12=0'); e.run(.1)
    e.v('88=1'); e.run(.1); e.v('11=7'); e.run(.1); p.igual(cicle(e)[0], 0, 'Entrar a les pantalles v2 atura el cicle, com sempre'); e.mata()
    e = amb_cicle(p, 'pin'); e.v('74=1234'); e.fi(); e = Evo('nova', p.d / 'pin'); p.igual([e.v('88=?'), e.v('88=1')], ['', ''], 'Amb PIN i sense haver-lo posat, V88 no respon'); e.v('73=1234'); p.igual(cicle(e)[0], 0, 'I no ha engegat res'); e.mata()


def prova_v88_atzar(p):
    mal, n = [], 0
    for llavor in range(6):
        r = random.Random(llavor); e = amb_cicle(p, f'z{llavor}', 4, LLAVOR=llavor)
        for k in range(400):
            m = r.choice(['88=1', '88=1', '88=2', '88=0', '88=final|1', '88=final|2', '88=desat', f'88=final|3|{r.randint(1, 8)}', f'84=0|{r.randint(1, 8)}', f'85={r.randint(1, 3)}', f'84={r.randint(1, 8)}||{r.randint(1, 40)}|{r.randint(1, 40)}', 'prem', '', ''])
            if m == 'prem': prem(e, .05)
            elif m: e.v(m)
            a = cicle(e); esc = int(e.v('84=?').split('|')[1])
            if a[1] > esc * 2 or a[3] > a[4] or (a[0] in (1, 2)) != (a[1] > 0): mal.append((llavor, k, m, a))
            if m.startswith('88') and esc > 1:
                x = e.v(m)
                if x.startswith('ERROR'): continue
                y = '|'.join(map(str, cicle(e)))
                if x != y or cicle(e) != a: mal.append((llavor, k, 'repetir ' + m, a, x))
            t = r.choice([.01, .3, 3]); e.run(t); b = cicle(e); n += 1
            if a[0] == 2 and b != a: mal.append((llavor, k, 'pausa', a, b))
            if m.startswith('88=final|3') and int(m[-1]) <= esc and (a[0] or a[5:] != [3, int(m[-1]), 0]): mal.append((llavor, k, 'fixa', m, a))
            if a[5] == 3 and a[0] == 0 and not a[7] and e.val(1, 1)[0] != [10, 100, 200, 40, 50, 60, 70, 80][a[6] - 1]: mal.append((llavor, k, 'no es veu la fixa', m, a))
            if a[5] == 3 and not 1 <= a[6] <= esc: mal.append((llavor, k, 'fixa que no hi és', m, a))
            if a[0] in (0, 3) and b[0] != a[0]: mal.append((llavor, k, 'es mou sol', m, a, b))
            if a[0] == 1 and t >= .3 and b == a: mal.append((llavor, k, 'penjat', m, a, b))
        e.mata()
    p.igual(mal[:4], [], f'{n} ordres a l\'atzar: mai es penja, ni s\'engega sol, ni diu una fase que no existeix, i repetir no canvia res')


LLUMS = [10, 100, 200, 40, 50, 60, 70, 80]


def reengega(p, e, nom):
    e.fi(); return Evo('nova', p.d / nom)


def prova_v88_opcions(p):
    mal = []
    for n in range(1, 9):  # escena fixa, des de cada estat
        for abans in ('', '88=1', 'pausa', '88=final|2', 'volta', '85=2', '88=final|3|1'):
            nom = f'e{n}' + re.sub(r'\W', '', abans); e = amb_cicle(p, nom, 8)
            if abans == 'pausa': e.v('88=1'); e.run(2.5); e.v('88=2')
            elif abans == 'volta': e.v('88=final|2'); prem(e); e.run(2.5)
            elif abans: e.v(abans); e.run(2.5 if abans == '88=1' else .1)
            q = f'0|0|0|0|240|3|{n}|0'; x = [e.v(f'88=final|3|{n}'), e.val(1, 1), e.v(f'88=final|3|{n}')]; e.run(5); x += [e.v('88=?'), e.val(1, 1)]
            v11 = e.v('11=?'); e = reengega(p, e, nom); e.run(20); x += [e.v('88=?'), e.val(1, 1)]; e.mata()
            if x != [q, [LLUMS[n - 1]], q, q, [LLUMS[n - 1]], q, [LLUMS[n - 1]]] or v11 != (f'{n + 2}.00' if n < 5 else '7.00'): mal.append((n, abans, x, v11))
    p.igual(mal, [], 'Escena fixa de la 1 a la 8, triada des de 7 estats: atura el cicle, l\'ensenya, i també en tornar el corrent')
    e = amb_cicle(p, 'err', 3); z = e.v('88=?')
    p.igual([e.v(f'88=final|3{x}') for x in ('|0', '|4', '|9', '|', '|x', '', '|1|1')], ['ERROR|escena'] * 5 + ['ERROR|ordre', 'ERROR|escena'], 'Una escena que no hi és es refusa'); p.igual(e.v('88=?'), z, 'I no canvia res'); e.mata()
    e = amb_cicle(p, 'una', 1); p.igual([e.v('88=final|3|1'), e.v('88=final|1')], ['0|0|0|0|30|3|1|0', 'ERROR|escenes'], 'Amb una sola escena es pot triar l\'escena fixa, i cap cicle'); e.mata()
    # prova del cicle amb una escena fixa
    for n in (2, 7):
        e = amb_cicle(p, f'p{n}', 8); e.v(f'88=final|3|{n}'); e.run(4); z = e.o('zona nvs3'); a = e.v('88=1'); e.run(2.5, 1000, 1000); b = cicle(e); e.run(24, 1000, 1000); d = cicle(e); e.v('88=2'); e.v('88=1'); c = e.v('88=0'); e.run(5)
        p.igual([a, b[:2], b[5:], d[:2], c, e.val(1, 1)], [f'1|1|0|0|240|3|{n}|0', [1, 2], [3, n, 0], [1, 2], f'0|0|0|0|240|3|{n}|0', [LLUMS[n - 1]]], f'Escena {n} fixa i «Engega»: el cicle va i es repeteix, i en aturar-lo torna a l\'escena')
        p.igual(e.o('zona nvs3'), z, '    sense desar res'); e.v('88=1'); e.run(5); e = reengega(p, e, f'p{n}'); e.run(5); p.igual(e.val(1, 1), [LLUMS[n - 1]], '    i si se\'n va el corrent durant la prova, torna a l\'escena'); e.mata()
    e = amb_cicle(p, 't', 3); e.v('88=final|3|2'); e.v('88=1'); e.run(2.5); a = cicle(e); e.v('88=final|1'); b = cicle(e); p.igual([a[:5], b[5:]], [b[:5], [1, 0, 0]], 'Triar «automàtic» durant la prova: el cicle no es toca'); e.mata()
    e = amb_cicle(p, 'c', 3); e.v('88=final|3|2'); r = [(e.v(f'88={x}'), e.val(1, 1)) for x in ('final|1', 'final|1')]; e.run(5); p.igual([r, e.v('88=?')], [[('0|0|0|0|90|1|0|0', [10])] * 2, '0|0|0|0|90|1|0|0'], 'D\'escena fixa a automàtic: es desa, sense engegar'); e.mata()
    # dades editades mentre es veu una escena fixa
    mal = []
    for n in (1, 3, 6):
        e = amb_cicle(p, f'd{n}', 8); e.v(f'88=final|3|{n}'); L = LLUMS[n - 1]
        for m in ('82=1|1|2|I:222', '79=1|4|111', '81=1|1|Nou|I:1', '80=1|1|12|m|Altre', '71=1|1|2|3|4|0|0|0|0|0|0|0|0|x' if n > 4 else '69=x'):
            e.v(m); e.run(.1)
            if e.val(1, 1) != [L]: mal.append((n, m, e.val(1, 1)))
        e.v(f'82=1|1|{n}|I:123')
        if e.val(1, 1) != [123]: mal.append((n, 'propia', e.val(1, 1)))
        e.mata()
    p.igual(mal, [], 'Amb una escena fixa, editar-ne d\'altres no es veu, i editar aquella sí')


def prova_v88_desat(p):
    prepara = {'automàtic': ('88=final|1', '1|1|0|0|240|1|0|0', 10), 'polsador': ('88=final|2', '3|0|0|0|240|2|0|0', 10), 'escena 2': ('88=final|3|2', '0|0|0|0|240|3|2|0', 100),
               'escena 8': ('88=final|3|8', '0|0|0|0|240|3|8|0', 80), 'no triat': (None, '0|0|0|0|240|0|0|0', 10)}
    for k, (nom, (m, bo, llum)) in enumerate(prepara.items()):
        e = amb_cicle(p, f'a{k}', 8)
        if m: e.v(m)
        e.v('85=3'); e.run(1); a = cicle(e); r = e.v('88=desat'); x = e.val(1, 1); s = e.v('88=desat')
        p.igual([a[7], r, x, s], [3, bo, [llum], bo], f'Sortir de configurar, amb {nom}: fa el que hi ha desat, i repetir-lo no canvia res')
        # abandonada: 5 minuts sense ningú
        e.v('85=3'); e.o('ble 0'); e.run(299, 20000, 20000); a = e.val(1, 1); e.run(1.2); e.o('ble 1'); b = cicle(e)
        p.igual([a, [b[0]] + b[4:], e.val(1, 1)], [[200], [int(z) for z in (bo.split('|')[:1] + bo.split('|')[4:])], [llum]], '    i sol, als 5 minuts sense connexió, ni abans')
        e.v('85=3'); e.o('ble 0'); e.run(200, 20000, 20000); e.o('ble 1'); e.run(20); e.o('ble 0'); e.run(200, 20000, 20000); e.o('ble 1'); a = cicle(e)[7]; e.run(1000, 20000, 20000)
        p.igual([a, cicle(e)[7], e.val(1, 1)], [3, 3, [200]], '    si algú es torna a connectar, el compte torna a començar; connectat, no caduca mai'); e.mata()
    e = amb_cicle(p, 'q', 3); e.v('88=final|1'); e.v('88=1'); e.run(2.5); e.v('88=2'); a = cicle(e); e.o('ble 0'); e.run(400, 20000, 20000); e.o('ble 1'); p.igual(cicle(e), a, 'En pausa i sense connexió, no es mou: no s\'estava configurant')
    r = e.v('88=desat'); p.igual([int(r[0]), int(r[2])], [1, 2], 'V88=desat en pausa: continua'); e.v('88=final|3|2'); e.v('88=1'); e.run(5); p.igual([e.v('88=desat'), e.val(1, 1)], ['0|0|0|0|90|3|2|0', [100]], 'V88=desat durant una prova del cicle: torna a l\'escena fixa'); e.mata()
    e = amb_cicle(p, 'u', 2); e.v('88=final|1'); e.v('84=0|1'); e.v('85=1'); r = e.v('88=desat'); e.run(5); p.igual([r, e.v('88=?')], ['0|0|0|0|30|1|0|0'] * 2, 'Automàtic però amb una sola escena: l\'ensenya')
    e.v('85=1'); e.v('84=0|3'); r = e.v('88=desat'); p.igual(r, '1|1|0|0|90|1|0|0', 'I quan n\'hi torna a haver més, el cicle s\'engega'); e.mata()
    e = Evo('nova', p.d / 'volta', RELLOTGE=(2**32 - 100_000) * 1000); e.v('84=0|3'); e.v('71=1|0|99|0|0|0|0|0|0|0|0|0|0|'); e.v('88=final|1'); e.v('85=2'); e.run(.1); e.o('ble 0'); e.run(299, 20000, 20000); a = e.val(1, 1); e.run(2); e.o('ble 1'); p.igual([a, cicle(e)[0]], [[99], 1], 'Els 5 minuts van bé també quan millis() fa la volta'); e.mata()


def prova_v88_fixa_treta(p):
    mal = []
    for via in ('84=0|{}', '18={}'):
        for fixa in (2, 4, 7):
            for n in (1, 2, 3, 6):
                if via[0] == '1' and (n > 3 or fixa > 4): continue
                for com in ('quieta', 'configurant', 'prova'):
                    if via[0] == '1' and com != 'quieta': continue
                    nom = f'{via[:2]}{fixa}{n}{com}'; e = amb_cicle(p, nom, 8 if via[0] == '8' else 4); e.v(f'88=final|3|{fixa}')
                    if com == 'configurant': e.v('85=1')
                    if com == 'prova': e.v('88=1'); e.run(.5)
                    if via[0] == '1': e.v('50=4')
                    e.v(via.format(n)); e.run(.5); bona = fixa if fixa <= n else 1
                    if via[0] == '1': bona = fixa  # amb un mode fix, l'app v2 no és a Paràmetres: no canvia res
                    a = cicle(e)
                    if com == 'configurant': e.v('88=desat')
                    if com == 'prova': e.v('88=0')
                    x = [a[5:7], a[0], e.val(1, 1)]; e = reengega(p, e, nom); e.run(3); x += [e.val(1, 1)]
                    if x != [[3, bona], 1 if com == 'prova' and n > 1 else 0, [LLUMS[bona - 1]], [LLUMS[bona - 1]]]: mal.append((via, fixa, n, com, x))
                    e.mata()
    p.igual(mal, [], 'Reduir escenes amb una de fixa (quieta, configurant i provant el cicle): si ja no hi és, passa a la 1, i es desa')
    e = amb_cicle(p, 'mes', 3); e.v('88=final|3|2'); e.v('84=0|8'); e.run(1); p.igual([e.v('88=?'), e.val(1, 1)], ['0|0|0|0|240|3|2|0', [100]], 'Afegir-ne no la mou'); e.mata()
    e = amb_cicle(p, 'fab', 8); e.v('88=final|3|7'); e.v('11=7'); e.run(.1); e.v('88=final|3|7'); e.v('50=4'); e.v('41=1'); e.v('42=1'); e.run(3); e = reengega(p, e, 'fab'); a = cicle(e); p.ok(a[5] in (0, 3) and a[6] <= 4, 'Reset de fàbrica amb l\'escena 7 fixa: no en queda cap que no hi sigui', a); e.mata()


def prova_v88_app_v2(p):
    mal = []
    for abans in ('', '88=final|1', '88=final|2', '88=final|3|3', '88=final|3|7', 'prova', '85=2'):
        for mode in range(1, 8):
            nom = f'm{mode}' + re.sub(r'\W', '', abans); e = amb_cicle(p, nom, 8)
            if abans == 'prova': e.v('88=final|3|3'); e.v('88=1'); e.run(2.5)
            elif abans: e.v(abans); e.run(.1)
            e.v(f'11={mode}'); e.run(.5, 1000, 1000); a = cicle(e); llum = {4: 100, 5: 200, 6: 40}.get(mode, 10)
            bo = [{1: 1, 2: 3}.get(mode, 0), {1: 1, 2: 2, 7: 0}.get(mode, 3), mode - 2 if 2 < mode < 7 else 0, 0]
            # tornar a triar el que ja hi ha no canvia res, com a la v2
            quiet = {'88=final|3|3': 5, '88=final|2': 2, '88=final|1': 1}.get(abans) == mode
            if quiet and mode == 1: bo[0] = 0
            x = [a[0]] + a[5:]; v = e.val(1, 1)[0]; e = reengega(p, e, nom); e.run(.5, 1000, 1000); y = cicle(e); w = e.val(1, 1)[0]; e.mata()
            if x != bo and not (abans == '88=final|1' and mode == 1) or v != llum or y[5:] != bo[1:] or w != llum: mal.append((abans, mode, x, bo, v, y, w))
    p.igual(mal, [], 'L\'app v2 tria els seus 7 modes des de qualsevol estat, també durant una prova o amb l\'escena 7 fixa: es veu i es desa')
    for ordres in (('12=1',), ('11=7', '12=1')):
        e = amb_cicle(p, 'mix' + str(len(ordres)), 3); e.v('85=2'); e.v('50=1'); e.run(.1)
        for m in ordres: e.v(m); e.run(.1)
        a = cicle(e); e.o('ble 0'); e.run(400, 20000, 20000); e.o('ble 1'); p.igual([a[0], a[7], cicle(e)[0]], [1, 0, 1], 'Configurar amb l\'app v3 i engegar amb la v2: ja no es configura, i el cicle no s\'atura sol'); e.mata()
    # els modes 1 a 7, comparats amb la 3.1 mentre es van canviant
    r = random.Random(5); ordre = [r.randint(1, 7) for _ in range(40)]; res = []
    for v in (VELLA, 'nova'):
        e = Evo(v, p.d / v); e.v('11=7'); e.v('80=1|1|12|m|C'); e.v('81=1|1|L|I:1'); x = []
        for s in range(1, 5): e.v(f'84={s}||20|10'); e.v(f'82=1|1|{s}|I:{s * 40}')
        for m in ordre: e.v(f'11={m}'); e.run(2.5, 1000, 1000); x += [e.val(1, 1), e.v('11=?'), e.v('09=?'), e.v('10=?')]
        res.append(x); e.mata()
    p.igual(res[1], res[0], '40 canvis de mode seguits des de l\'app v2: igual que el firmware 3.1')


def arrenca(p, nom, canco=2, final='1', ev=None, versio='nova', **k):
    """Un EVO amb la cançó i el final desats, acabat d'engegar."""
    if versio == 'nova':
        e = amb_cicle(p, nom); e.v(f'88=final|{final}'); e.v('88=desat')
        if ev: e.v('77=' + ev)
        e.v('11=7'); e.run(.1); e.v('50=4'); e.v(f'00={canco}'); e.v('16=13'); e.run(.1); e.v('50=0'); e.v(f'88=final|{final}')
    else:
        e = Evo(versio, p.d / nom); omple_v2(e, 1, 12); e.v('11=7'); e.v('50=4'); e.v(f'00={canco}'); e.run(1); e.v('11=1')
    e.fi()
    return Evo(versio, p.d / nom, **k)


def prova_musica_arrencada(p):
    e = arrenca(p, 'v', versio='v22', MUSICA='fred'); e.run(20); p.igual(e.o('sona'), '0', 'La v2.2, engegada alhora que el reproductor: no sona (la fallada de la placa)'); e.mata()
    e = arrenca(p, 'f', MUSICA='fred', VOLUM=1); e.run(4); a = [cicle(e)[:4], e.val(1, 1), e.o('sona')]; e.run(3.4, 1000, 1000)
    a += [cicle(e)[:4]]; e.run(1, 1000, 1000); c = cicle(e); a += [c[:2], 5 <= c[2] <= 9, e.o('sona'), e.o('musica').split()]
    p.igual(a, [[1, 1, 0, 0], [10], '0', [1, 1, 0, 0], [1, 1], True, '1', ['volum13', 'toca2']], 'La nova: espera a l\'escena 1, i als 7,6 s comencen alhora cicle i música, amb el volum desat')
    e.run(300, 5000, 5000); p.igual(set(e.o('musica').split()), {'toca2'}, 'I en 5 minuts no reinicia mai el reproductor'); e.mata()
    e = arrenca(p, 's', 0, MUSICA='fred'); e.run(1); p.igual(cicle(e)[:2] + [cicle(e)[2] >= 9], [1, 1, True], 'Sense cançó no espera'); e.mata()
    e = arrenca(p, 'e', 0, ev='0|1|2|5|0|0', MUSICA='fred'); e.run(6.5); a = cicle(e)[:4]; e.run(3); p.igual([a, e.o('musica').split()], [[1, 1, 0, 0], ['so5']], 'Sense cançó però amb un so programat, sí: el so de la primera volta no es perd'); e.mata()
    e = arrenca(p, 'x', final='3|2', MUSICA='fred'); e.run(1); p.igual([cicle(e)[0], e.val(1, 1)], [0, [100]], 'Una escena fixa surt de seguida'); e.run(20); p.igual(e.o('musica'), '', 'I no engega cap cançó'); e.mata()
    e = arrenca(p, 'n', MUSICA='cap'); e.run(7.5); a = cicle(e)[:4]; e.run(1.5); p.igual([a, cicle(e)[:2], cicle(e)[2] >= 5], [[1, 1, 0, 0], [1, 1], True], 'Sense reproductor: als 8 s el cicle comença igualment'); e.mata()
    e = arrenca(p, 'l', MUSICA='lent'); e.run(12); a = [cicle(e)[0], e.o('sona')]; e.run(30); p.igual([a, e.o('sona')], [[1, '0'], '1'], 'Un que triga 20 s a respondre: el cicle no l\'espera, i la cançó entra en una volta següent'); e.mata()
    r = []
    for v in (VELLA, 'nova'):
        e = amb_cicle(p, 'g' + v, MUSICA='cap') if v == 'nova' else Evo(v, p.d / v, MUSICA='cap')
        e.v('11=7'); e.v('50=4'); e.v('00=2'); e.run(30, 1000, 1000); t = int(e.o('hora')); e.run(60, 1000, 1000)
        n = int(e.o('traca 1 20000000 1000 1000') and 0); m = 0; ant = int(e.o('hora'))
        for _ in range(12000):
            e.o('run 1000 1000 1000'); ara = int(e.o('hora')); m = max(m, ara - ant); ant = ara
        r.append(m); e.mata()
    p.ok(r[0] >= 500000 and r[1] <= 2000, 'Sense reproductor i amb cançó triada, la volta més llarga de loop() passa de mig segon (3.1) a res', r)


def prova_musica_encallada(p):
    def sense(x): return [m for m in x if m != 'reset']
    e = arrenca(p, 'e', MUSICA='encallat', RESETS=1); e.run(10); a = [e.o('sona'), e.o('musica').split()]; e.run(5); a += [e.o('sona'), e.o('musica').split()]
    p.igual(a, ['0', ['reset', 'toca2'], '1', ['reset', 'toca2']], 'Si no sona, el reinicia i torna a posar la cançó'); e.run(120); p.igual(set(e.o('musica').split()), {'toca2'}, 'Un cop sona, no el torna a reiniciar'); e.mata()
    for com, n, sona in (('mai', 2, '0'), ('clon', 2, '1'), ('curta', 1, '0'), ('1', 1, '1')):
        e = arrenca(p, com, MUSICA=com, RESETS=1); e.run(20); a = e.o('musica').split(); e.run(300, 5000, 5000); b = e.o('musica').split()
        t = {'mai': 'Un que no toca mai: només ho torna a provar un cop', 'clon': 'Un que toca però no sap dir-ho: només el talla un cop, a la primera volta', 'curta': 'Una cançó de 2 s no es confon amb una fallada', '1': 'Un que va bé: cap reinici'}[com]
        p.igual([a.count('reset'), set(b), e.o('sona') if com != 'curta' else '0', cicle(e)[0]], [n, {'toca2'}, sona, 1], t); e.mata()
    r = []
    for com in ('1', 'encallat'):
        e = arrenca(p, 'd' + com, MUSICA=com); x = []; e.run(7, 1000, 1000)
        for _ in range(200): e.run(.1, 1000, 1000); x += e.val(1, 1)
        r.append(x); e.mata()
    p.igual(r[1], r[0], 'Mentre el reinicia, els llums fan exactament el mateix')
    e = arrenca(p, 'p', MUSICA='encallat'); e.run(11.5); e.v('88=2'); e.run(10); a = [e.o('sona')]; e.o('musica'); e.v('88=1'); e.run(.5); p.igual(a + [e.o('sona'), e.o('musica').split()], ['0', '1', ['toca2']], 'En pausa mentre el reinicia: no sona fins que es continua'); e.mata()
    e = arrenca(p, 'a', MUSICA='encallat'); e.run(11.5); e.v('88=0'); e.run(10); p.igual([e.o('sona'), cicle(e)[0]], ['0', 0], 'Aturar el cicle mentre el reinicia: no comença a sonar sol'); e.mata()
    e = arrenca(p, 'v', ev='0|2|3|5|0|0', MUSICA=1, RESETS=1); e.run(20); x = e.o('musica').split(); p.igual(x.count('reset'), 1, 'Un so programat durant la comprovació no la confon'); e.mata()


def prova_musica_espera(p):
    for nom, m, bo in (('pausa', '88=2', [2, 1, 0, 0]), ('atura', '88=0', [0, 0, 0, 0]), ('config', '85=2', [0, 0, 0, 0]), ('fixa', '88=final|3|2', [0, 0, 0, 0])):
        e = arrenca(p, nom, MUSICA='fred'); e.run(2); e.v(m); e.run(20); p.igual([cicle(e)[:4], e.o('sona')], [bo, '0'], f'Mentre espera la música, {m}: ni el cicle ni la cançó comencen sols')
        if nom == 'pausa': e.o('musica'); e.v('88=1'); e.run(1, 1000, 1000); c = cicle(e); p.igual([c[:2], 9 <= c[2] <= 11, e.o('musica').split()], [[1, 1], True, ['toca2']], 'I en continuar comencen alhora')
        e.mata()
    e = arrenca(p, 'b', final='2', MUSICA='fred'); e.run(2); prem(e); a = cicle(e)[:4]; e.run(6.5, 1000, 1000); c = cicle(e); p.igual([a, c[:2], c[2] <= 11, e.o('sona')], [[1, 1, 0, 0], [1, 1], True, '1'], 'Polsador premut mentre s\'engega: comença tot alhora quan la música està a punt'); e.mata()
    e = arrenca(p, 'c', MUSICA='fred'); e.run(2); e.v('88=0'); e.v('11=7'); e.v('50=4'); e.v('00=0'); e.run(.1); e.v('50=0'); e.v('88=1'); e.run(1); p.igual(cicle(e)[2] >= 9, True, 'Si es treu la cançó, ja no espera'); e.mata()
    e = arrenca(p, 'u', MUSICA='fred'); e.run(1); e.v('84=0|1'); e.run(15); p.igual(e.val(1, 1), [10], 'Reduir a una escena mentre espera: es queda a l\'escena 1'); e.mata()


if __name__ == '__main__':
    OBRA.mkdir(exist_ok=True)
    with ThreadPoolExecutor(4) as x: list(x.map(compila, VERSIONS))
    tria = sys.argv[1:]
    proves = [f for n, f in list(globals().items()) if n.startswith('prova_') and (not tria or n[6:] in tria)]

    def fes(f):
        p = Prova()
        try: f(p)
        except Exception: p.ok(False, 'excepció', traceback.format_exc())
        return f.__name__[6:], p

    with ThreadPoolExecutor(max(2, min(6, (os.cpu_count() or 4) // 2))) as x: tot = list(x.map(fes, proves))
    for nom, p in tot: print(nom.upper()); print('\n'.join(p.linies))
    errors = sum(p.errors for _, p in tot)
    print(f"\n{sum(l.startswith(('  bé', '  ERROR')) for _, p in tot for l in p.linies)} comprovacions, {errors} errors")
    sys.exit(bool(errors))
