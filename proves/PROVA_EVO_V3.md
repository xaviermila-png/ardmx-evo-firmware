# ARDMX EVO v3: prova del descodificador de 12 canals (4 grups RGB)

Aquesta branca encara **no s'ha compilat per a l'ESP32 ni provat en cap placa**. S'ha provat amb un ESP32 simulat al PC.

## Per a Claude Code
1. Aquesta branca (`v3`) surt de `4a635c6`. No toquis `main` ni l'etiqueta `ardmx-evo-v2.2`.
2. `pio run`. Si no compila, arregla només el que calgui i explica-ho.
3. Digues a en Xavier quanta RAM i flash ocupa, i compara-ho amb la v2.2.
4. Abans de carregar res, demana-li que confirmi que la placa connectada és un EVO **de taller** i que n'ha exportat la configuració amb l'app (Eines → Exportar).
5. `pio run -t upload`. No facis servir `installer/`: els binaris de dins encara són els de la v2.2 i esborra tota la memòria.
6. No facis cap Release ni toquis la web.

## Per a en Xavier
1. Posa el descodificador a l'adreça 1 i connecta'l a l'EVO.
2. Obre `proves/prova_descodificador.html` amb Chrome o Edge en un ordinador amb Bluetooth. L'app ARDMX ha d'estar desconnectada.
3. Connecta i prem «Afegeix el descodificador».
4. Mira que cada grup faci el que toca: vermell, verd i blau, i que no es mogui cap altre grup.
5. Posa un nom i un color, espera 2 segons, treu el corrent i torna'l a donar. Torna a connectar: hi ha de ser tot.
6. Canvia l'adreça a 13 a la pàgina i al descodificador: els colors hi han d'anar al darrere.
7. Amb l'app d'ara, comprova que les pantalles de sempre continuen anant bé.

## Per tornar enrere
Torna a carregar la v2.2. Les dades noves tenen claus pròpies a la memòria i la v2.2 no les mira.
