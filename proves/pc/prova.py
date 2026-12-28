"""Proves del firmware al PC (Windows + Visual Studio Build Tools).

    python proves/pc/prova.py

Compila tres firmwares sencers (v2.2, la v3.0 d'abans de les 8 escenes i
l'actual) amb el maquinari simulat de simulat/ i els compara. No toca cap placa.
"""
import os, pathlib, random, re, subprocess, sys, tempfile, traceback
from concurrent.futures import ThreadPoolExecutor

AQUI = pathlib.Path(__file__).resolve().parent
ARREL = AQUI.parent.parent
OBRA = pathlib.Path(tempfile.gettempdir()) / 'ardmx_evo_prova_pc'
VERSIONS = {'v22': 'ardmx-evo-v2.2', 'v30': '784314b', 'nova': None}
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
    defs = '/DNOVA' if nom == 'nova' else ''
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
    p.igual(e.v('64=?'), '{"tipus":"ARDMX_EVO","firmware":"3.0.0","num_canals_max":510,"pin":false,"escenes_max":8,"dispositius_max":32}', 'V64 amb escenes_max i dispositius_max')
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


if __name__ == '__main__':
    OBRA.mkdir(exist_ok=True)
    with ThreadPoolExecutor(3) as x: list(x.map(compila, VERSIONS))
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
