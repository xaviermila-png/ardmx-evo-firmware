/*
  ARDMX EVO — firmware ESP32
  Equivalent funcional de l'ARDMX4 (Arduino Mega): controlador DMX512 amb fins a
  8 escenes i transicions, cicle sincronitzat amb música MP3 (DFPlayer Mini),
  controlat per BLE (GATT) amb el mateix protocol de trames `!Vxx=valor$` /
  `!Vxx=?$` que ja fan servir l'ARDMX4 i l'ARDMX One.

  Migrat de Bluetooth Classic (SPP) a BLE (2026-08) — rèplica exacta del
  mateix canvi ja fet i validat en maquinari a ardmx-one-firmware (Classic no
  és accessible des d'apps de tercers a iOS sense certificació MFi, BLE sí).
  El Mega (ardmx4-firmware) es manté amb Classic/HC-06, sense tocar.

  Disseny GATT — deliberadament els MATEIXOS UUIDs que ardmx-one-firmware,
  no uns de nous: és el mateix transport per al mateix protocol `!Vxx=
  valor$`, i el producte ja es distingeix pel handshake V64/nom un cop
  connectat (vegeu DeviceIdentificationService a l'app), no pel transport en
  si — reutilitzar-los permet que l'app trobi tots dos productes en el
  mateix escaneig BLE sense cap canvi a l'app.
    - Servei: 74fdf89b-a063-48f4-837d-03462d2b3687
    - Característica d'escriptura (Write + Write Without Response):
      c7e05764-94cb-4a2f-8cd4-4751163c58ad
    - Característica de notificació: dd2a9ece-4964-4f42-b986-36719d38b2a3

  NimBLE-Arduino (no la llibreria BLE del core, basada en Bluedroid): molt
  més lleugera en flash/RAM i més fiable en notificacions llargues — mateix
  motiu que a l'ARDMX One, encara més rellevant aquí perquè aquest firmware
  ja anava justet de flash (87% amb BluetoothSerial) abans de migrar.

  Fragmentació per MTU i concurrència: idèntic a ardmx-one-firmware —
  sendFrame() fragmenta les respostes llargues (V69, V71) en trossos de mida
  MTU; els bytes rebuts per BLE (tasca pròpia de l'stack, no loop()) es
  passen per una cua FreeRTOS (bleRxQueue) perquè processFrame()/
  handleWrite() i tota la resta d'estat global (V[], valorsCanal...) seguint
  tocant-se només des de loop(), mai des del callback onWrite() — encara més
  important aquí que a l'ARDMX One, ja que l'estat de cicle/escenes d'aquest
  firmware és molt més gran i una condició de carrera hi seria molt pitjor.

  La lògica de cicle/escenes/transicions (NouCicle, CanviEstat,
  AvancarCicleSiCal, GravacioIntervals...) i la gestió del
  DFPlayer (Reproductor, GestioDFPlayer) estan portades gairebé literalment
  del Mega (ARDMX4.ino V4.18) — és la font de la veritat funcional, no s'ha
  reinventat res. El que canvia és tot el que depenia del maquinari del
  Mega: persistència (EEPROM amb adreces fixes -> NVS en trossos petits),
  protocol (llibreria VirtuinoCM -> parser propi, el mateix que ja fa
  servir l'ARDMX One), DMX (llibreria Conceptinetics -> esp_dmx), i el LED
  (interrupció de Timer1 -> sondeig a loop()).

  Mapa de l'índex V[] (0-50 idèntic al Mega, per compatibilitat total amb
  les pantalles de l'app ja existents; 62+ són índexs nous o amb significat
  diferent, decidits explícitament perquè no col·lisionin de forma
  perillosa amb els altres dos firmwares — vegeu la memòria del projecte):
    V00      número de cançó MP3 (0 = sense música)
    V01-V03  valor actual (0-255) dels 3 canals "visibles"
    V04-V06  número de canal DMX assignat a cada un d'ells
    V07      avança/retrocedeix de grup de 3 canals (-1/0/+1)
    V09      escena activa (1-8)
    V10      estat actual del cicle (1-16, 0 = aturat)
    V11      selector principal (1=Automàtic,2=Trigger,3-6=Escena fixa,7=Config)
    V12/V13  Play/Pausa (pantalla de Cicle)
    V14/V15  temps transcorregut / temps total del cicle (s)
    V16      volum DFPlayer (0-30)
    V18      nombre d'escenes actives per a l'app v2: mai més de 4, encara que
             n'hi hagi més. El nombre real el dona V84
    V21-V28  temps acumulats dels 8 primers períodes del cicle (s). Amb més de
             4 escenes no es poden canviar des d'aquí (vegeu V84)
    V31-V33  (retirat) antic mode de transició global dels 3 canals visibles
             — cada canal té ara les seves transicions pròpies (V71 i V83)
    V35      ordre de canvi d'escena activa (delta)
    V39      MAX_CANALS (510, constant)
    V40      nombre de canals actius (1-510)
    V41/V42  arma/confirma el reset de fàbrica
    V50      pantalla activa (mateix AppScreen que l'ARDMX4)
    V62      versió de firmware (text, només lectura)
    V63      nom Bluetooth (text; escriure'l reinicia l'ESP32 — com l'One)
    V64      identificació del dispositiu (JSON, només lectura — com l'One)
    V65-V67  nom (text) del canal DMX assignat a cada slot 1-3
    V68      nom del pessebre (text)
    V69      descripció (text)
    V71      consulta/assignació massiva d'UN canal explícit: els valors FINALS
             de les escenes 1-4 I les 4 primeres transicions (tipus+%salt), més
             el nom — no toca la selecció dels sliders:
               V71=N                                          -> consulta
               V71=N|v1|v2|v3|v4|t1|s1|t2|s2|t3|s3|t4|s4|nom  -> assigna
             Resposta sempre "v1|v2|v3|v4|t1|s1|t2|s2|t3|s3|t4|s4|nom".
    V79      (v3) valors FINALS de canals consecutius d'UNA escena, sense passar per
             la finestra de 3 sliders ni tocar transicions ni noms. Pensat per
             a un element sencer (1 canal, RGB, RGBW...) i per arrossegar un
             control en directe:
               V79=canal|escena|v1|v2|...  (d'1 a 16 valors)
             Si l'escena és l'activa, es veu a l'instant. Resposta amb els
             valors desats, "canal|escena|v1|v2|...", o "ERROR|motiu" (i no
             es desa res).
    V80-V82  (v3) xarxa de dispositius: què hi ha connectat, quins elements té
             cada dispositiu, quins atributs té cada element i quin canal
             governa cada atribut. Vegeu la secció "Xarxa de dispositius".
    V83-V85  (v3) transicions dels elements, nombre, noms i durades de les
             escenes, i ensenyar una escena. Vegeu "Transicions i escenes".
    V88      (v3.2) què fa el pessebre, i estat i control del cicle. Vegeu "Què
             fa el pessebre i cicle".
    V77      consulta/assignació massiva d'UN event explícit (0-9) — un so
             puntual (advertise) i/o un canal forçat a un valor en un moment
             concret del cicle, vegeu la secció "Events". Mateix patró que
             V71:
               V77=N                                  -> consulta
               V77=N|moment|durada|pista|canal|valor  -> assigna
             Resposta sempre "moment|durada|pista|canal|valor".
    V78      dispara l'event N (0-9) IMMEDIATAMENT (ignora el "moment"
             configurat) — botó "Provar" de la pantalla Events. Només
             escriptura, no hi ha consulta. Resposta sempre "OK".

  Maquinari:
    - MAX485 (direcció automàtica) per DMX: GPIO22=TX, GPIO21=RX (no usat),
      UART DMX_NUM_1 (mai DMX_NUM_2, vegeu la nota a dmxInit()).
    - DFPlayer Mini per UART1, alimentat a 5V:
        D17 (GPIO17, TX ESP32) -> resistència d'1kΩ -> RX DFPlayer. A la PCB,
        D17 també va a GND amb una de 2kΩ: no és necessària amb l'ESP32, que
        treballa a 3,3V, però no fa mal.
        TX DFPlayer -> D16 (GPIO16, RX ESP32), directe, sense divisor.
    - LED d'estat a GPIO2 (resistència 220-330Ω en sèrie).
    - Trigger extern (mode manual, EstatSelector==2) a GPIO4, INPUT_PULLUP.
*/

#include <Arduino.h>
#include <esp_dmx.h>

// La pila per defecte de loop() (8 KB) provoca crashes intermitents
// (Guru Meditation Error) després d'escriure a la NVS — confirmat en
// maquinari real amb l'ARDMX One. Cal ampliar-la abans que es cridi
// qualsevol funció que hi escrigui.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

#include <NimBLEDevice.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <Preferences.h>
#include <esp_timer.h>
#include <nvs_flash.h>
#include <DFRobotDFPlayerMini.h>

// ---------------------------------------------------------------------------
// Configuració de maquinari
// ---------------------------------------------------------------------------

constexpr dmx_port_t DMX_PORT = DMX_NUM_1;  // mai DMX_NUM_2 — crash confirmat en maquinari real (ARDMX One)
constexpr int DMX_TX_PIN = 22;
constexpr int DMX_RX_PIN = 21;   // no s'usa activament, DMX només surt
constexpr int DMX_RTS_PIN = -1;  // -1 = MAX485 amb commutació automàtica, no cal gestionar cap pin

constexpr int STATUS_LED_PIN = 2;
constexpr int TRIGGER_PIN = 4;  // mode Trigger (EstatSelector==2), INPUT_PULLUP

// Freqüència d'enviament DMX limitada (com l'ARDMX One): enviar sense
// límit maximitza la finestra en què una trama activa pot coincidir amb
// una escriptura NVS i provocar un crash del controlador DMX.
constexpr uint32_t DMX_SEND_INTERVAL_MS = 25;

// Buffer intern reservat per a 510 canals (límit físic), encara que el
// valor per defecte/inicial de canals actius sigui 102 — així es pot
// pujar numeroCanals en calent des de l'app sense recompilar ni migrar
// dades. CHANNEL_BUFFER_SIZE (múltiple de CHANNEL_CHUNK_SIZE) és una mica
// més gran que MAX_CANALS perquè els trossos NVS tinguin totes la mateixa
// mida (mateix patró que l'ARDMX One, on MAX_DMX_CHANNEL=512 ja hi requeia just).
constexpr int MAX_CANALS = 510;
constexpr int CHANNEL_CHUNK_SIZE = 32;
constexpr int CHANNEL_BUFFER_SIZE = 512;  // 16 * 32, cobreix MAX_CANALS amb marge
constexpr int CHANNEL_CHUNK_COUNT = CHANNEL_BUFFER_SIZE / CHANNEL_CHUNK_SIZE;  // 16
// Des de la v3 el nombre de canals actius pot ser qualsevol (1-510), no cal
// que sigui múltiple de 3. La finestra de 3 sliders (Canal_1/2/3, V01-V07)
// només es conserva per a les pantalles v2 de l'app: si l'últim grup queda
// incomplet, passa de numeroCanals com a molt en 2, sempre <= MAX_CANALS.
constexpr int DEFAULT_NUMERO_CANALS = 102;  // valor inicial/de fàbrica

constexpr uint32_t SAVE_DEBOUNCE_MS = 500;

const char *DEFAULT_BLUETOOTH_NAME = "ARDMXEVO";
constexpr int MAX_BLUETOOTH_NAME_LENGTH = 15;

constexpr int MAX_CHANNEL_NAME_LENGTH = 15;
constexpr int MAX_PESSEBE_NAME_LENGTH = 96;
constexpr int MAX_DESCRIPTION_LENGTH = 384;

// ---- Escenes i cicle (v3) ----
constexpr int MAX_ESCENES = 8;
constexpr int MAX_FASES = MAX_ESCENES * 2;  // escena, transició, escena, transició...
constexpr int ESCENES_V2 = 4;               // les que coneix l'app v2 (V18, V21-V28, V71)
constexpr int FASES_V2 = ESCENES_V2 * 2;
constexpr int MAX_NOM_ESCENA = 24;
constexpr uint16_t DURADA_DEFECTE_DS = 50;      // dècimes de segon
constexpr uint32_t MAX_CICLE_DS = 70UL * 600;   // 70 minuts

const char *FIRMWARE_VERSION_TEXT = "ARDMX EVO v3.2";

// PIN de connexió — opcional (String buida = desactivat, comportament de
// sempre). Quan n'hi ha un, cap V/T es contesta ni s'aplica (V64, V73, V75
// són les úniques excepcions) fins que l'app l'enviï correcte per V73. Es
// desa en clar a NVS (com el nom Bluetooth): no protegeix contra algú amb
// accés físic a la placa, només contra connectar-se sense voler al dispositiu
// del veí en una trobada de pessebristes — no cal xifrar-lo per a això.
constexpr int PIN_LENGTH = 4;
String storedPin = "";
bool pinAuthenticated = false;

// El JSON d'identificació (V64) ara inclou si cal PIN, així que ja no és
// una constant fixa — es construeix a cada petició.
String buildIdentifyJson() {
  // El número major decideix quines pantalles obre l'app: 2 = les de sempre,
  // 3 = les de la versió 3. Les apps fins a la 2.4.0 no miren aquest camp per
  // l'EVO i obren les de sempre, que amb aquest firmware continuen anant bé.
  String json = "{\"tipus\":\"ARDMX_EVO\",\"firmware\":\"3.2.1\",";
  json += "\"num_canals_max\":510,\"pin\":";
  json += (storedPin.length() > 0) ? "true" : "false";
  json += ",\"escenes_max\":" + String(MAX_ESCENES);
  json += ",\"dispositius_max\":32}";
  return json;
}

// ---------------------------------------------------------------------------
// Configuració BLE — mateixos UUIDs que ardmx-one-firmware, deliberadament
// (vegeu el comentari de capçalera).
// ---------------------------------------------------------------------------

constexpr const char *BLE_SERVICE_UUID = "74fdf89b-a063-48f4-837d-03462d2b3687";
constexpr const char *BLE_WRITE_CHAR_UUID = "c7e05764-94cb-4a2f-8cd4-4751163c58ad";
constexpr const char *BLE_NOTIFY_CHAR_UUID = "dd2a9ece-4964-4f42-b986-36719d38b2a3";

constexpr uint16_t BLE_PREFERRED_MTU = 247;
constexpr size_t BLE_RX_CHUNK_MAX = 256;

struct BleRxChunk {
  uint8_t data[BLE_RX_CHUNK_MAX];
  size_t length;
};

// ---------------------------------------------------------------------------
// Estat global
// ---------------------------------------------------------------------------

Preferences prefs;

NimBLEServer *bleServer = nullptr;
NimBLECharacteristic *bleNotifyCharacteristic = nullptr;
QueueHandle_t bleRxQueue = nullptr;
volatile bool bleClientConnected = false;
volatile uint16_t bleConnHandle = BLE_HS_CONN_HANDLE_NONE;
// UART2, no UART1: el DMX (esp_dmx) reclama DMX_NUM_1 (el mateix
// perifèric UART1) — provar d'inicialitzar-hi també el DFPlayer amb
// HardwareSerial(1) petava (Guru Meditation Error / LoadProhibited dins
// uartBegin) perquè els dos intentaven controlar el mateix UART. UART2
// (pins per defecte GPIO16/17, els mateixos ja validats) queda lliure.
HardwareSerial dfSerial(2);

// Mateix patró que el Mega: els índexs 0-59 del protocol es guarden
// directament en aquest array, i tota la lògica de cicle/escenes
// (portada gairebé literalment) hi llegeix/escriu tal com feia amb V[] al
// Mega. Els índexs >=60 (versió, nom BT, handshake, noms de canal,
// pessebre, descripció, protocol massiu) són sempre de text i es
// gestionen a part (vegeu processFrame()).
constexpr int V_SIZE = 60;
float V[V_SIZE];

// ---- Transicions ----
// transicions[canal][t]: de l'escena t+1 a la següent (l'última torna a la 1).
// Abans d'inici% es manté el valor vell i després de fi%, el nou. SALT és
// inici == fi. Tots els canals d'un element porten la mateixa transició.
enum TipusTransicio : uint8_t { LINEAL = 0, SALT = 1, EASE_IN = 2, EASE_OUT = 3 };

struct Transicio {
  uint16_t tipus : 2;
  uint16_t inici : 7;  // 0-100
  uint16_t fi : 7;     // 0-100, >= inici
};
static_assert(sizeof(Transicio) == 2, "Transicio ha d'ocupar 2 bytes");
// Un memset a 0 donaria inici = fi = 0, és a dir, un salt immediat.
constexpr Transicio TRANSICIO_DEFECTE = {LINEAL, 0, 100};

// Progrés d'una transició: 0-100000, perquè una finestra d'inici-fi estreta
// encara tingui 1000 passos per cada 1 %.
constexpr uint32_t PROGRES_COMPLET = 100000;

// Interpola el valor (0-255) d'un canal entre l'escena origen (v0) i destí
// (v1). Tot en enters. Amb 0-100 % dona els mateixos valors que la v2.2.
uint8_t interpolar(uint8_t v0, uint8_t v1, uint32_t progres, const Transicio &tr) {
  const uint32_t inici = tr.inici * (PROGRES_COMPLET / 100);
  const uint32_t fi = tr.fi * (PROGRES_COMPLET / 100);
  if (progres >= fi) return v1;
  if (progres <= inici || tr.tipus == SALT) return v0;

  const int32_t t = (progres - inici) / (tr.fi - tr.inici);  // 0-1000 dins de la finestra
  int32_t f = t;
  if (tr.tipus == EASE_OUT) {
    // Ràpid al principi, s'alenteix al final: f(t) = 1-(1-t)^2
    f = 1000 - ((1000 - t) * (1000 - t)) / 1000;
  } else if (tr.tipus == EASE_IN) {
    // Lent al principi, accelera al final: f(t) = t^2
    f = (t * t) / 1000;
  }
  return (uint8_t)(v0 + ((int32_t)(v1 - v0) * f) / 1000);
}

// ---- Paràmetres generals ----
struct ParametresGenerals {
  int32_t EscenaActiva;
  int32_t NumeroEscenes;
  int32_t NumeroMusica;
  int32_t NivellVolum;
  int32_t EstatSelector;
  int32_t NumeroCanals;
  uint16_t durades[MAX_FASES];  // dècimes de segon, mínim 1
};
ParametresGenerals Parametres;
bool paramsDirty = false;

char nomsEscena[MAX_ESCENES][MAX_NOM_ESCENA + 1];
bool nomsEscenaDirty = false;

// ---- Dades de canal ----
// El que surt per DMX a l'escena s és color[s] x intensitat[s] / 255.
//   - Canal d'un element amb intensitat virtual (R, G i B sense I): color i
//     intensitat són independents, i la intensitat és la mateixa a tots els
//     canals de color de l'element.
//   - Qualsevol altre canal: intensitat = 255 i color = valor final.
struct ValorsCanal {
  uint8_t color[MAX_ESCENES];
  uint8_t intensitat[MAX_ESCENES];
};
ValorsCanal valorsCanal[CHANNEL_BUFFER_SIZE];
Transicio transicions[CHANNEL_BUFFER_SIZE][MAX_ESCENES];
uint8_t valorActual[CHANNEL_BUFFER_SIZE];  // valor DMX que s'està enviant ara mateix
// Trossos NVS de 32 canals pendents de desar (un bit per tros). Reescriure
// només els tocats evita bloquejar loop()/DMX més del compte.
uint32_t valorsPendents = 0;
uint32_t transicionsPendents = 0;

// ---- Xarxa de dispositius (v3): dades ----
//
// Dispositiu: aparell de la xarxa DMX (número, adreça, canals, model, nom).
// Element:    allò que volem que faci una cosa (una tira, un focus, un llum).
// Atribut:    característica d'un element: I intensitat, R vermell, G verd,
//             B blau, W blanc, E estroboscopi, X no determinat.
//
// La relació es guarda des del canal: per a cada canal DMX, quin atribut de
// quin element de quin dispositiu governa. El nom d'un element és el nom del
// seu primer canal: així les pantalles v2 el mostren sense cap canvi.
constexpr int MAX_DISPOSITIUS = 32;
constexpr int MAX_NOM_DISPOSITIU = 24;
constexpr int MAX_MODEL = 32;

struct Dispositiu {
  uint16_t adreca;  // 1-510; 0 = lloc lliure
  uint16_t canals;
  char model[MAX_MODEL + 1];  // codi del catàleg
  char nom[MAX_NOM_DISPOSITIU + 1];
};
struct GovernCanal {
  uint8_t dispositiu;  // 1-32; 0 = el canal no és de cap element
  uint8_t element;     // 1-255, dins del dispositiu
  char atribut;
};
Dispositiu dispositius[MAX_DISPOSITIUS];
GovernCanal govern[CHANNEL_BUFFER_SIZE];
uint32_t dispositiusPendents = 0;  // un bit per dispositiu
uint32_t governPendent = 0;        // un bit per tros de 32 canals

char channelNames[CHANNEL_BUFFER_SIZE][MAX_CHANNEL_NAME_LENGTH + 1];
bool namesDirty = false;
bool namesChunkDirty[CHANNEL_CHUNK_COUNT] = {false};

// ---- Events (V77) — accions programades en un moment concret del cicle:
// un so puntual (advertise), un canal forçat a un valor, o tots dos alhora. Vegeu
// la secció "Cicle / escenes" per la lògica de disparament/revert
// (GestioEvents(), resetEvents()) — aquí només el model de dades i la
// persistència.
constexpr int MAX_EVENTS = 10;

struct EventData {
  uint16_t momentS;  // instant del cicle (s) en què es dispara
  uint16_t duradaS;  // durada (s) abans de revertir-se
  uint8_t pistaSo;   // ADVERT/000N.mp3 — 0 = sense so
  uint16_t canal;    // canal DMX (1-based) forçat a "valor" — 0 = sense acció de canal
  uint8_t valor;     // valor DMX (0-255) forçat al canal mentre l'event és actiu
};
// sizeof(EventData) puja de 8 a 10 bytes amb "valor" (padding d'alineació
// inclòs) — sizeof(events) puja de 80 a 100 bytes amb MAX_EVENTS=10, molt
// per sota de qualsevol límit de mida d'entrada NVS (Preferences/nvs_set_blob
// admet blobs de fins a ~508000 bytes), no cal cap canvi de partició.
EventData events[MAX_EVENTS];
bool eventsDirty = false;

// Estat de disparament d'aquest cicle (GestioEvents(), resetEvents() —
// vegeu la secció "Cicle / escenes"). canalForcatPerEvent[i]: quin event
// (0-9, -1=cap) té ARA MATEIX el control d'aquest canal — mentre no sigui
// -1, actualizarCanalFix()/actualizarCanalTransicio()/enviarCanalEscena()
// no toquen valorActual[i], perquè el recàlcul normal d'escena/transició
// (cridat contínuament, cada tick/canvi d'escena) no esborri el valor forçat
// abans que l'event acabi.
int8_t canalForcatPerEvent[CHANNEL_BUFFER_SIZE];
bool eventDisparat[MAX_EVENTS] = {false};
bool eventActiu[MAX_EVENTS] = {false};
uint32_t eventFinsS[MAX_EVENTS] = {0};
int8_t eventSoActiu = -1;  // index (0-9) de l'event que té ARA el so (advertise) actiu, -1=cap

String pessebeName;
String descripcio;

uint32_t lastChangeMillis = 0;

// ---- Selecció de canals visibles (V01-03/V04-06) ----
int Canal_1 = 1;
int Canal_2 = 2;
int Canal_3 = 3;
int numeroCanals = DEFAULT_NUMERO_CANALS;  // V40 — sempre <= MAX_CANALS

// ---- Estat d'escenes/cicle ----
int EscenaActiva = 1;      // V09
int NumeroEscenes = 4;     // V18
int EstatSelector = 0;     // V11
int MusicaMP3 = 0;         // V00
int NivellVolum = 20;      // V16
String EstatPlay = "Stop";
bool cicloEnCurso = false;
bool triggerAnterior = false;

// Temps del cicle, en microsegons de 64 bits: micros() (32 bits) fa la volta
// als 71 minuts.
uint64_t iniciFase = 0, iniciCicle = 0;
uint64_t tempsActualEstat = 0;  // transcorregut de la fase; en pausa queda congelat
uint64_t tempsActualCicle = 0;
uint64_t ultimCalculTransicio = 0;
constexpr uint32_t INTERVAL_TRANSICIO_US = 10000;
int EstatActual = 0;    // fase del cicle: parell = escena fixa, senar = transició
int estatMostrat = 0;   // fase que es veu quan no hi ha cap cicle en marxa
float tempsMostrat[FASES_V2];  // temps acumulats (s) que l'app v2 veu a V21-V28

bool editantEscena = false;  // es configura una escena (V85): el polsador no fa res
bool modeTriat = false;      // l'app v2 ha triat el mode que ja s'estava fent

uint64_t pausaCicleInici = 0;  // per descomptar la pausa dels rellotges del cicle en reprendre

String text1 = " ";  // estat/error, mostrat a l'app (V61)

// ---- Reset de fàbrica ----
bool resetArmed = false;

// ---- LED d'estat ----
enum ModeLed {
  LED_NORMAL,
  LED_CICLE,
  LED_ARRANCADA,
  LED_INICIALITZANT_USB,
  LED_SENSE_USB,
};
ModeLed modeLed = LED_ARRANCADA;
bool inicialitzantUSB = false;
bool dfplayerUSBDisponible = false;

// ---- Bluetooth ----
String btFrameBuffer;
String btDeviceName;

// Declaracions avançades (definides més avall, calen per l'ordre de crida)
void markNamesDirty(int channelIndex0 = -1);
void markParamsDirty();
void recalcularCanalNormal(int i);
void aplicarSelector(int estat);
void mostraCanalsCanviats(int primer0, int quants, int escena);
void replyText(int index, const char *text);

// ---------------------------------------------------------------------------
// Reproductor — gestió del DFPlayer Mini (portat gairebé literalment del
// Mega V4.17/V4.18: connexió per events, no reinicialització repetida,
// reintents en segon pla).
// ---------------------------------------------------------------------------
class Reproductor {
 private:
  DFRobotDFPlayerMini *player;
  bool inicializado;
  int volumen;
  int pista;
  const int numCanciones = 4;

  // Preparació del mòdul per fases, sense bloquejar mai loop(). En donar
  // corrent, primer cal deixar-lo engegar: confirmat en maquinari real que, si
  // rep el reset abans d'un segon, contesta com si anés bé però no toca res
  // fins que se'l torna a reiniciar.
  enum Fase : uint8_t { REPOS, ESPERA_CORRENT, ESPERA_RESPOSTA, ABANS_VOLUM, ASSENTANT };
  Fase fase = REPOS;
  uint32_t iniciFaseMs = 0;
  static const uint32_t CORRENT_MS = 5000;
  static const uint32_t RESPOSTA_MS = 3000;
  static const uint32_t ABANS_VOLUM_MS = 200;
  // Marge perquè s'acabi d'assentar: sense això, la primera ordre play() es
  // pot perdre en silenci (confirmat en maquinari real).
  static const uint32_t ASSENTAR_MS = 1500;

  int estatRebut = -1;     // resposta a demanaEstat(), -1 si encara no n'hi ha
  bool haAcabat = false;   // la pista ha sonat fins al final

  void posaFase(Fase f) {
    fase = f;
    iniciFaseMs = millis();
  }

 public:
  Reproductor(HardwareSerial &serialPort) : inicializado(false), volumen(20), pista(1) {
    player = new DFRobotDFPlayerMini();
    player->begin(serialPort, true, false);  // només hi lliga el port: no envia res
    posaFase(ESPERA_CORRENT);
  }

  bool preparant() { return fase != REPOS; }

  // Reinicia el mòdul. avancaPreparacio() en fa el seguiment.
  void iniciaPreparacio() {
    Serial.println(F("Intentant inicialitzar DFPlayer Mini..."));
    inicializado = false;
    // En engegar-se el mòdul avisa tot sol: que no sembli la resposta al reset.
    while (player->available()) player->readType();
    // Si l'última ordre no va tenir resposta, la llibreria s'hi estaria mig
    // segon esperant-la, amb els llums congelats.
    player->_isSending = false;
    player->reset();
    posaFase(ESPERA_RESPOSTA);
  }

  // Cal cridar-ho a cada volta de loop() mentre preparant(). Torna true quan
  // s'ha acabat, amb èxit (estaInicializado()) o sense.
  bool avancaPreparacio() {
    const uint32_t fa = millis() - iniciFaseMs;
    switch (fase) {
      case ESPERA_CORRENT:
        if (fa >= CORRENT_MS) iniciaPreparacio();
        return false;
      case ESPERA_RESPOSTA:
        while (player->available()) {
          const uint8_t tipus = player->readType();
          if (tipus == DFPlayerCardOnline || tipus == DFPlayerUSBOnline) {
            posaFase(ABANS_VOLUM);
            return false;
          }
        }
        if (fa < RESPOSTA_MS) return false;
        fase = REPOS;
        dfplayerUSBDisponible = false;
        Serial.println(F("DFPlayer no disponible. Sortida d'audio en repòs."));
        return true;
      case ABANS_VOLUM:
        if (fa >= ABANS_VOLUM_MS) {
          player->volume(volumen);
          posaFase(ASSENTANT);
        }
        return false;
      case ASSENTANT:
        if (fa < ASSENTAR_MS) return false;
        fase = REPOS;
        inicializado = true;
        dfplayerUSBDisponible = true;
        Serial.println(F("DFPlayer Mini inicialitzat correctament."));
        return true;
      default:
        return true;
    }
  }

  // Pregunta si està tocant sense esperar la resposta, que arriba a
  // comprobarEventos(): readState() de la llibreria bloquejaria loop().
  void demanaEstat(HardwareSerial &serialPort) {
    static const uint8_t PREGUNTA[] = {0x7E, 0xFF, 0x06, 0x42, 0x00, 0x00, 0x00, 0xFE, 0xB9, 0xEF};
    estatRebut = -1;
    serialPort.write(PREGUNTA, sizeof(PREGUNTA));
  }
  int estat() { return estatRebut; }
  bool acabada() { return haAcabat; }
  void oblidaAcabada() { haAcabat = false; }

  // Consulta (sense bloquejar) events del DFPlayer (inserció/extracció
  // d'USB...). Es crida a cada volta del loop() — no es torna a
  // inicialitzar mai el DFPlayer per saber si hi ha USB, es dedueix
  // sempre dels events.
  void comprobarEventos() {
    if (!inicializado) return;

    while (player->available()) {
      const uint8_t tipus = player->readType();
      switch (tipus) {
        case DFPlayerUSBOnline:
        case DFPlayerUSBInserted:
        case DFPlayerCardUSBOnline:
          dfplayerUSBDisponible = true;
          Serial.println(F("DFPlayer: USB detectat."));
          break;
        case DFPlayerUSBRemoved:
          dfplayerUSBDisponible = false;
          player->stop();
          Serial.println(F("DFPlayer: USB extret. Reproducció aturada."));
          break;
        case DFPlayerPlayFinished:
          haAcabat = true;
          break;
        case DFPlayerFeedBack:
          if (player->readCommand() == 0x42) estatRebut = player->read();
          break;
        default:
          break;
      }
    }
  }

  void reproducir(int nuevaPista) {
    if (nuevaPista <= 0 || !inicializado || nuevaPista > numCanciones) {
      Serial.println(F("Reproductor no inicialitzat o pista fora de rang."));
      return;
    }
    pista = nuevaPista;
    player->play(pista);
  }

  void ajustarVolumen(int nuevoVolumen) {
    if (nuevoVolumen < 0 || nuevoVolumen > 30) return;
    if (nuevoVolumen == volumen) return;
    volumen = nuevoVolumen;
    if (!inicializado && fase != ASSENTANT) return;  // s'enviarà en preparar-lo
    player->volume(volumen);
  }

  void pausar() {
    if (!inicializado) return;
    player->pause();
  }

  void reanudar() {
    if (!inicializado) return;
    player->start();
  }

  void detener() {
    if (!inicializado) return;
    player->stop();
  }

  // Comportament validat en maquinari real amb el sketch de prova
  // prova_so_extra (branca aïllada, no tocar): advertise() pausa la música
  // de fons EN CURS i la reprèn tota sola en acabar la pista de
  // ADVERT/000N.mp3, sense cap ordre addicional. stopAdvertise() la talla
  // abans que s'acabi sola — mateix mecanisme que allà s'usava per
  // escurçar el so "a voluntat" (ADVERT_CUT_MS), aquí per fer complir la
  // durada configurada d'un event.
  void dispararAdvertise(int pistaAdvert) {
    if (pistaAdvert <= 0 || !inicializado) return;
    player->advertise(pistaAdvert);
  }

  void pararAdvertise() {
    if (!inicializado) return;
    player->stopAdvertise();
  }

  bool estaInicializado() { return inicializado; }
};

Reproductor *miReproductor;

// ---- La música i el cicle ----
bool reproductorArrencant = true;  // encara no se sap si hi ha reproductor
bool cicleEsperaMusica = false;    // el cicle és a l'escena 1 fins que se sàpiga
bool cancoPendent = false;         // toca posar la cançó quan estigui preparat
bool cancoPerComprovar = false;    // manada, però encara no se sap si sona
bool estatDemanat = false;
uint32_t cancoMs = 0, estatDemanatMs = 0;
uint8_t fallades = 0;  // comprovacions seguides en què no sonava

// ---------------------------------------------------------------------------
// Canals — funcions equivalents a la classe CanalDMX del Mega, adaptades a
// un model de dades pla (array de structs) en lloc d'objectes amb
// persistència EEPROM incrustada.
// ---------------------------------------------------------------------------

// Valor que surt per DMX d'un canal a l'escena s (0-7), arrodonit.
uint8_t valorFinal(int i, int s) {
  const ValorsCanal &c = valorsCanal[i];
  return (uint8_t)(((uint16_t)c.color[s] * c.intensitat[s] + 127) / 255);
}

bool cicleEnMarxa() { return EstatSelector == 1 || cicloEnCurso; }  // també en pausa

void marcaValors(int i) {
  valorsPendents |= 1UL << (i / CHANNEL_CHUNK_SIZE);
  lastChangeMillis = millis();
}

void marcaTransicions(int i) {
  transicionsPendents |= 1UL << (i / CHANNEL_CHUNK_SIZE);
  lastChangeMillis = millis();
}

void posaCanalPerDefecte(int i) {
  for (int s = 0; s < MAX_ESCENES; s++) {
    valorsCanal[i].color[s] = 0;
    valorsCanal[i].intensitat[s] = 255;
    transicions[i][s] = TRANSICIO_DEFECTE;
  }
}

// ---- Elements i intensitat virtual ----

constexpr int MAX_ATRIBUTS = 20;

struct CanalsElement {
  int canals[MAX_ATRIBUTS];  // 0-based, en ordre
  char atributs[MAX_ATRIBUTS];
  int quants;
  bool virt;  // té R, G i B però cap I
};

bool esDeColor(char a) { return a == 'R' || a == 'G' || a == 'B' || a == 'W'; }

bool teIntensitatVirtual(const char *atributs, int quants) {
  bool r = false, g = false, b = false, i = false;
  for (int k = 0; k < quants; k++) {
    if (atributs[k] == 'R') r = true;
    if (atributs[k] == 'G') g = true;
    if (atributs[k] == 'B') b = true;
    if (atributs[k] == 'I') i = true;
  }
  return r && g && b && !i;
}

// false si l'element no existeix.
bool llegeixElement(int n, int e, CanalsElement &el) {
  const Dispositiu &d = dispositius[n - 1];
  el.quants = 0;
  for (int i = d.adreca - 1; d.adreca > 0 && i < d.adreca - 1 + d.canals; i++) {
    if (govern[i].dispositiu != n || govern[i].element != e || el.quants >= MAX_ATRIBUTS) continue;
    el.canals[el.quants] = i;
    el.atributs[el.quants++] = govern[i].atribut;
  }
  el.virt = teIntensitatVirtual(el.atributs, el.quants);
  return el.quants > 0;
}

// Separa els valors finals d'una escena en color i intensitat. Tornar a
// multiplicar dona exactament els mateixos valors. finals[k] és el del canal
// el.canals[k]. Si tot és 0, el color que hi havia es conserva.
void separaColor(const CanalsElement &el, const uint8_t *finals, int s) {
  int maxim = 0;
  for (int k = 0; k < el.quants; k++) {
    if (esDeColor(el.atributs[k])) maxim = max(maxim, (int)finals[k]);
  }
  for (int k = 0; k < el.quants; k++) {
    if (!esDeColor(el.atributs[k])) continue;
    ValorsCanal &c = valorsCanal[el.canals[k]];
    c.intensitat[s] = maxim;
    if (maxim > 0) c.color[s] = (finals[k] * 255 + maxim / 2) / maxim;
    marcaValors(el.canals[k]);
  }
}

// Entrada de valors finals (V71, V79 i els controls de l'app v2) a l'escena s.
// Si el valor final ja és el que hi ha, no es recalcula res: a intensitats
// baixes, refer el color a partir del valor final el faria malbé.
void posaFinals(const int *canals, const uint8_t *finals, int quants, int s) {
  for (int k = 0; k < quants; k++) {
    const int i = canals[k];
    const GovernCanal &g = govern[i];
    CanalsElement el;
    if (g.dispositiu == 0 || !esDeColor(g.atribut) || !llegeixElement(g.dispositiu, g.element, el) ||
        !el.virt) {
      valorsCanal[i].color[s] = finals[k];
      valorsCanal[i].intensitat[s] = 255;
      marcaValors(i);
      continue;
    }
    uint8_t f[MAX_ATRIBUTS];
    bool canvia = false;
    for (int j = 0; j < el.quants; j++) {
      f[j] = valorFinal(el.canals[j], s);
      for (int m = 0; m < quants; m++) {
        if (canals[m] != el.canals[j] || !esDeColor(el.atributs[j]) || f[j] == finals[m]) continue;
        f[j] = finals[m];
        canvia = true;
      }
    }
    if (canvia) separaColor(el, f, s);
  }
}

// Posa la transició t (0-7) a tots els canals de l'element del canal i, o
// només a ell si no és de cap element.
void posaTransicio(int i, int t, const Transicio &tr) {
  CanalsElement el;
  if (govern[i].dispositiu == 0 || !llegeixElement(govern[i].dispositiu, govern[i].element, el)) {
    el.canals[0] = i;
    el.quants = 1;
  }
  for (int k = 0; k < el.quants; k++) {
    transicions[el.canals[k]][t] = tr;
    marcaTransicions(el.canals[k]);
  }
}

// ---- Sortida ----

// Aplica el valor d'una escena fixa. Rep una fase del cicle (parell = escena,
// senar = transició), no un índex d'escena.
void actualizarCanalFix(int i, int estat) {
  if (canalForcatPerEvent[i] != -1) return;  // un event té el control d'aquest canal ara mateix
  valorActual[i] = valorFinal(i, estat / 2);
}

// Un pas de la transició de la fase estatActual, segons la transició pròpia
// d'aquest canal. Després de l'última escena activa es torna a la 1.
void actualizarCanalTransicio(int i, int estatActual, uint32_t progres) {
  if (canalForcatPerEvent[i] != -1) return;  // un event té el control d'aquest canal ara mateix
  const int s = estatActual / 2;
  valorActual[i] = interpolar(valorFinal(i, s), valorFinal(i, (s + 1) % NumeroEscenes), progres,
                              transicions[i][s]);
}

// Mostra una escena en un canal. Amb el cicle en marxa mana el cicle: només es
// refresca el que toca ara, per si les dades del canal han canviat.
void enviarCanalEscena(int i, int escenaIndex) {
  if (escenaIndex < 0 || escenaIndex >= MAX_ESCENES) return;
  if (cicleEnMarxa()) {
    recalcularCanalNormal(i);
    return;
  }
  if (canalForcatPerEvent[i] != -1) return;
  // Amb una escena fixa es veu aquella, sigui quina sigui l'activa a l'app v2.
  if (EstatSelector >= 3 && EstatSelector <= 6) escenaIndex = estatMostrat / 2;
  valorActual[i] = valorFinal(i, escenaIndex);
}

// Edició en directe dels 3 sliders visibles de l'app v2 (V01-03).
void guardarEnviarValor(int i, int escenaIndex, int nuevoValor) {
  if (escenaIndex < 0 || escenaIndex >= MAX_ESCENES) return;
  const uint8_t valor = constrain(nuevoValor, 0, 255);
  posaFinals(&i, &valor, 1, escenaIndex);
  enviarCanalEscena(i, escenaIndex);
}

// ---------------------------------------------------------------------------
// DMX
// ---------------------------------------------------------------------------

uint8_t dmxData[DMX_PACKET_SIZE];  // índex 0 = start code (sempre 0), 1..N = canals

// ---- Prova d'un element (V87) ----
// L'element fa tres pampallugues (mig segon i mig segon) perquè es pugui
// reconèixer. Comença pel contrari de com es veu: si és fosc, encès; si ja fa
// molta llum, apagat. Només tapa el que surt pel DMX: valorActual[] es continua
// calculant a sota, i en acabar surt el que toqui en aquell moment, estigui el
// cicle com estigui.
// NO és per a relés, motors ni màquines de fum: caldrà una altra prova.
constexpr uint32_t PROVA_MIG_MS = 500;
constexpr uint32_t DURADA_PROVA_MS = 6 * PROVA_MIG_MS;
constexpr int PROVA_MOLT_ENCES = 128;
CanalsElement provaCanals;
int provaDispositiu = 0;  // 0 = cap prova en marxa
int provaElement = 0;
uint32_t provaInici = 0;
bool provaPrimerEnces = true;

// La llum que fa ara l'element, 0-255: el color més alt, reduït per la
// intensitat si en té canal. Mira el que surt pel DMX, amb prova o sense.
int llumQueEsVeu(const CanalsElement &el) {
  int color = -1, intensitat = -1;
  for (int k = 0; k < el.quants; k++) {
    const char a = el.atributs[k];
    const int valor = dmxData[el.canals[k] + 1];
    if (a == 'I') intensitat = max(intensitat, valor);
    else if (a != 'E' && a != 'X') color = max(color, valor);
  }
  if (color < 0) return max(intensitat, 0);
  return intensitat < 0 ? color : color * intensitat / 255;
}

// S'ha de cridar abans de canviar els canals d'un dispositiu (element = 0) o
// d'un element: la prova en guarda els canals.
void acabaProva(int dispositiu, int element = 0) {
  if (provaDispositiu == dispositiu && (element == 0 || provaElement == element)) provaDispositiu = 0;
}

void tapaAmbProva() {
  if (provaDispositiu == 0) return;
  const uint32_t transcorregut = millis() - provaInici;
  if (transcorregut >= DURADA_PROVA_MS) {
    provaDispositiu = 0;
    return;
  }
  const bool ences = ((transcorregut / PROVA_MIG_MS) % 2 == 0) == provaPrimerEnces;
  for (int k = 0; k < provaCanals.quants; k++) {
    // L'estroboscopi queda a 0 perquè no s'hi barregi. Els X no es toquen: no
    // se sap què fan.
    const char a = provaCanals.atributs[k];
    if (a != 'X') dmxData[provaCanals.canals[k] + 1] = ences && a != 'E' ? 255 : 0;
  }
}

void dmxInit() {
  dmx_config_t config = DMX_CONFIG_DEFAULT;
  dmx_personality_t personalities[] = {};
  dmx_driver_install(DMX_PORT, &config, personalities, 0);
  dmx_set_pin(DMX_PORT, DMX_TX_PIN, DMX_RX_PIN, DMX_RTS_PIN);
}

// Còpia valorActual[] (calculat per actualizarCanalFix/Transicio) cap al
// buffer DMX i l'envia. Es crida com a màxim cada DMX_SEND_INTERVAL_MS.
void dmxSendFrame() {
  for (int i = 0; i < numeroCanals; i++) {
    dmxData[i + 1] = valorActual[i];
  }
  tapaAmbProva();
  const int packetSize = numeroCanals + 1;
  dmx_write(DMX_PORT, dmxData, packetSize);
  // No dmx_wait_sent() here on purpose: dmx_send_num() already waits
  // internally (up to 23ms) for the PREVIOUS frame to finish sending before
  // starting a new one, so the transmission itself never overlaps. Our own
  // explicit wait used to additionally block until the CURRENT frame
  // finished transmitting (up to ~23ms at 510 channels) — with transitions
  // ticking every 10ms, that was enough to make a running cycle visibly
  // stutter/jump above ~100 channels. Confirmed on hardware up to the full
  // 510-channel universe with no output corruption after removing it.
  dmx_send_num(DMX_PORT, packetSize);
}

void apagarTotsElsCanals() {
  for (int i = 0; i < CHANNEL_BUFFER_SIZE; i++) {
    valorActual[i] = 0;
  }
  Serial.println(F("Tots els canals DMX apagats."));
}

// ---------------------------------------------------------------------------
// Persistència (NVS)
// ---------------------------------------------------------------------------

// Des de la v3 hi ha dues zones:
//   nvs   (64 KB)  la de la v2.2. D'aquí només es llegeixen les dades antigues,
//                  per convertir-les. No s'hi escriu ni s'hi esborra res, tret
//                  del nom Bluetooth i el PIN, que són compartits. Així, tornar
//                  a la v2.2 troba la configuració com era.
//   nvs3  (128 KB) tota la configuració de la v3. La marca "conversio" es posa
//                  al final de tot de la conversió: si es talla el corrent a
//                  mitges, es torna a començar.
constexpr const char *PARTICIO_V3 = "nvs3";
bool nvs3Operativa = false;

bool obreNvs3() { return nvs3Operativa && prefs.begin("ardmxevo", false, PARTICIO_V3); }

// Esborra NOMÉS la zona de la v3; mai nvs_flash_erase(), que és l'antiga.
bool reiniciaNvs3() {
  Serial.println(F("[NVS] es reinicia la zona nvs3"));
  nvs_flash_deinit_partition(PARTICIO_V3);
  nvs3Operativa = nvs_flash_erase_partition(PARTICIO_V3) == ESP_OK &&
                  nvs_flash_init_partition(PARTICIO_V3) == ESP_OK;
  return nvs3Operativa;
}

bool desaBlob(const String &clau, const void *dades, size_t mida) {
  if (prefs.putBytes(clau.c_str(), dades, mida) == mida) return true;
  Serial.printf("[NVS] ERROR desant %s\n", clau.c_str());
  return false;
}

// false, sense tocar res, si la clau no hi és o no té la mida esperada.
bool llegeixBlob(const String &clau, void *dades, size_t mida) {
  return prefs.isKey(clau.c_str()) && prefs.getBytesLength(clau.c_str()) == mida &&
         prefs.getBytes(clau.c_str(), dades, mida) == mida;
}

void parametresPerDefecte() {
  memset(&Parametres, 0, sizeof(Parametres));
  Parametres.EscenaActiva = 1;
  Parametres.NumeroEscenes = 4;
  Parametres.NivellVolum = 20;
  Parametres.EstatSelector = 7;
  for (int f = 0; f < MAX_FASES; f++) Parametres.durades[f] = DURADA_DEFECTE_DS;
  Parametres.NumeroCanals = DEFAULT_NUMERO_CANALS;
}

bool parametresBons() {
  for (int f = 0; f < MAX_FASES; f++) {
    if (Parametres.durades[f] < 1) return false;
  }
  return Parametres.NumeroEscenes >= 1 && Parametres.NumeroEscenes <= MAX_ESCENES &&
         Parametres.NumeroCanals >= 1 && Parametres.NumeroCanals <= MAX_CANALS;
}

bool saveParams() {
  paramsDirty = false;
  if (!obreNvs3()) return false;
  const bool be = desaBlob("params", &Parametres, sizeof(Parametres));
  prefs.end();
  return be;
}

void markParamsDirty() {
  paramsDirty = true;
  lastChangeMillis = millis();
}

// Trossos de 32 canals, no un blob únic: nvs_set_blob té un límit pràctic de
// pocs KB per entrada i falla en silenci si es supera (vegeu ARDMX One).
bool desaTrossos(const char *prefix, uint32_t &pendents, const void *dades, size_t midaCanal) {
  if (!obreNvs3()) {
    pendents = 0;
    return false;
  }
  bool be = true;
  const size_t mida = CHANNEL_CHUNK_SIZE * midaCanal;
  for (int t = 0; t < CHANNEL_CHUNK_COUNT; t++) {
    if (!(pendents & (1UL << t))) continue;
    be = desaBlob(prefix + String(t), (const uint8_t *)dades + t * mida, mida) && be;
  }
  prefs.end();
  pendents = 0;
  return be;
}

constexpr uint32_t TOTS_ELS_TROSSOS = (1UL << CHANNEL_CHUNK_COUNT) - 1;

bool saveValors() { return desaTrossos("val", valorsPendents, valorsCanal, sizeof(ValorsCanal)); }

bool saveTransicions() {
  return desaTrossos("tra", transicionsPendents, transicions, sizeof(transicions[0]));
}

bool saveNames() {
  uint32_t pendents = 0;
  for (int t = 0; t < CHANNEL_CHUNK_COUNT; t++) {
    if (namesChunkDirty[t]) pendents |= 1UL << t;
    namesChunkDirty[t] = false;
  }
  namesDirty = false;
  bool be = desaTrossos("chn", pendents, channelNames, sizeof(channelNames[0]));
  if (!obreNvs3()) return false;
  if (prefs.putString("pessebe", pessebeName) == 0 && pessebeName.length() > 0) be = false;
  if (prefs.putString("descripcio", descripcio) == 0 && descripcio.length() > 0) be = false;
  prefs.end();
  if (!be) Serial.println(F("[NVS] ERROR desant els noms"));
  return be;
}

// channelIndex0 (0-based, -1 = pessebeName/descripcio, que no viuen en cap
// tros i saveNames() sempre reescriu igualment).
void markNamesDirty(int channelIndex0) {
  if (channelIndex0 >= 0) namesChunkDirty[channelIndex0 / CHANNEL_CHUNK_SIZE] = true;
  namesDirty = true;
  lastChangeMillis = millis();
}

bool saveNomsEscena() {
  nomsEscenaDirty = false;
  if (!obreNvs3()) return false;
  const bool be = desaBlob("escenes", nomsEscena, sizeof(nomsEscena));
  prefs.end();
  return be;
}

bool saveEvents() {
  eventsDirty = false;
  if (!obreNvs3()) return false;
  const bool be = desaBlob("events", events, sizeof(events));
  prefs.end();
  return be;
}

void markEventsDirty() {
  eventsDirty = true;
  lastChangeMillis = millis();
}

bool saveXarxa() {
  bool be = desaTrossos("gov", governPendent, govern, sizeof(GovernCanal));
  if (!obreNvs3()) {
    dispositiusPendents = 0;
    return false;
  }
  for (int d = 0; d < MAX_DISPOSITIUS; d++) {
    if (!(dispositiusPendents & (1UL << d))) continue;
    const String clau = "dis" + String(d);
    if (dispositius[d].adreca == 0) {
      if (prefs.isKey(clau.c_str())) prefs.remove(clau.c_str());
    } else {
      be = desaBlob(clau, &dispositius[d], sizeof(Dispositiu)) && be;
    }
  }
  prefs.end();
  dispositiusPendents = 0;
  return be;
}

bool saveTot() {
  valorsPendents = transicionsPendents = governPendent = TOTS_ELS_TROSSOS;
  dispositiusPendents = 0xFFFFFFFFUL;
  for (int t = 0; t < CHANNEL_CHUNK_COUNT; t++) namesChunkDirty[t] = true;
  bool be = saveParams();
  be = saveValors() && be;
  be = saveTransicions() && be;
  be = saveNames() && be;
  be = saveNomsEscena() && be;
  be = saveEvents() && be;
  be = saveXarxa() && be;
  return be;
}

// Noms, events, dispositius i elements tenen el mateix format i les mateixes
// claus a totes dues zones. Cal tenir prefs oberta a la que toqui. Un tros
// absent o amb una mida que no és la seva queda buit, sense afectar els altres.
void llegeixDadesComunes() {
  memset(channelNames, 0, sizeof(channelNames));
  memset(govern, 0, sizeof(govern));
  memset(dispositius, 0, sizeof(dispositius));
  memset(events, 0, sizeof(events));
  for (int t = 0; t < CHANNEL_CHUNK_COUNT; t++) {
    const int i = t * CHANNEL_CHUNK_SIZE;
    llegeixBlob("chn" + String(t), channelNames[i], CHANNEL_CHUNK_SIZE * sizeof(channelNames[0]));
    llegeixBlob("gov" + String(t), &govern[i], CHANNEL_CHUNK_SIZE * sizeof(GovernCanal));
  }
  for (int d = 0; d < MAX_DISPOSITIUS; d++) {
    llegeixBlob("dis" + String(d), &dispositius[d], sizeof(Dispositiu));
  }
  llegeixBlob("events", events, sizeof(events));
  pessebeName = prefs.isKey("pessebe") ? prefs.getString("pessebe", "") : "";
  descripcio = prefs.isKey("descripcio") ? prefs.getString("descripcio", "") : "";
}

void llegeixNvs3() {
  llegeixDadesComunes();
  memset(nomsEscena, 0, sizeof(nomsEscena));
  llegeixBlob("escenes", nomsEscena, sizeof(nomsEscena));
  for (int i = 0; i < CHANNEL_BUFFER_SIZE; i++) posaCanalPerDefecte(i);
  for (int t = 0; t < CHANNEL_CHUNK_COUNT; t++) {
    const int i = t * CHANNEL_CHUNK_SIZE;
    if (!llegeixBlob("val" + String(t), &valorsCanal[i], CHANNEL_CHUNK_SIZE * sizeof(ValorsCanal))) {
      Serial.printf("[NVS] el tros val%d no es pot llegir: queda buit\n", t);
    }
    if (!llegeixBlob("tra" + String(t), transicions[i], CHANNEL_CHUNK_SIZE * sizeof(transicions[0]))) {
      Serial.printf("[NVS] el tros tra%d no es pot llegir: transicions lineals\n", t);
    }
  }
}

// Format de les dades de la v2.2 i de les primeres v3.0. No s'ha de canviar.
struct ParametresV2 {
  int32_t EscenaActiva;
  int32_t NumeroEscenes;
  int32_t NumeroMusica;
  int32_t NivellVolum;
  int32_t EstatSelector;
  uint32_t tempsPeriodes[FASES_V2];  // microsegons
  int32_t NumeroCanals;
};
struct CanalV2 {
  uint8_t valors[ESCENES_V2];
  struct {
    uint8_t tipus;
    uint8_t saltPercent;
  } transicions[ESCENES_V2];
};

// Passa les dades antigues a la memòria RAM amb el format nou. Si no n'hi ha
// cap (placa nova), queda tot amb els valors de fàbrica.
void converteixDadesAntigues() {
  Serial.println(F("[NVS] es converteixen les dades de la zona antiga"));
  parametresPerDefecte();
  memset(nomsEscena, 0, sizeof(nomsEscena));
  for (int i = 0; i < CHANNEL_BUFFER_SIZE; i++) posaCanalPerDefecte(i);

  const bool hiHaDades = prefs.begin("ardmxevo", true);  // només lectura
  if (hiHaDades) {
    ParametresV2 p;
    if (llegeixBlob("params", &p, sizeof(p)) && p.NumeroEscenes >= 1 && p.NumeroEscenes <= ESCENES_V2) {
      Parametres.EscenaActiva = p.EscenaActiva;
      Parametres.NumeroEscenes = p.NumeroEscenes;
      Parametres.NumeroMusica = p.NumeroMusica;
      Parametres.NivellVolum = p.NivellVolum;
      Parametres.EstatSelector = p.EstatSelector;
      Parametres.NumeroCanals = constrain(p.NumeroCanals, 1, MAX_CANALS);
      for (int f = 0; f < FASES_V2; f++) {
        Parametres.durades[f] = max(1, (int)((p.tempsPeriodes[f] + 50000ULL) / 100000ULL));
      }
    }
    CanalV2 tros[CHANNEL_CHUNK_SIZE];
    for (int t = 0; t < CHANNEL_CHUNK_COUNT; t++) {
      if (!llegeixBlob("chv" + String(t), tros, sizeof(tros))) continue;
      for (int k = 0; k < CHANNEL_CHUNK_SIZE; k++) {
        const int i = t * CHANNEL_CHUNK_SIZE + k;
        for (int s = 0; s < ESCENES_V2; s++) {
          valorsCanal[i].color[s] = tros[k].valors[s];
          const uint8_t tipus = tros[k].transicions[s].tipus;
          const uint8_t salt = min((int)tros[k].transicions[s].saltPercent, 100);
          Transicio &tr = transicions[i][s];
          if (tipus == SALT) {
            tr.tipus = SALT;
            tr.inici = tr.fi = salt;
          } else if (tipus <= EASE_OUT) {
            tr.tipus = tipus;
          }
        }
      }
    }
    llegeixDadesComunes();
    prefs.end();
  } else {
    memset(channelNames, 0, sizeof(channelNames));
    memset(govern, 0, sizeof(govern));
    memset(dispositius, 0, sizeof(dispositius));
    memset(events, 0, sizeof(events));
    pessebeName = "";
    descripcio = "";
  }

  // Els elements que ja hi havia: una sola transició, la del primer canal, i
  // intensitat virtual als que tenen R, G i B sense I.
  for (int i = 0; i < CHANNEL_BUFFER_SIZE; i++) {
    const GovernCanal &g = govern[i];
    CanalsElement el;
    if (g.dispositiu < 1 || g.dispositiu > MAX_DISPOSITIUS ||
        !llegeixElement(g.dispositiu, g.element, el) || el.canals[0] != i) {
      continue;
    }
    for (int k = 1; k < el.quants; k++) {
      memcpy(transicions[el.canals[k]], transicions[i], sizeof(transicions[0]));
    }
    if (!el.virt) continue;
    for (int s = 0; s < MAX_ESCENES; s++) {
      uint8_t finals[MAX_ATRIBUTS];
      for (int k = 0; k < el.quants; k++) {
        finals[k] = valorFinal(el.canals[k], s);
        // Blanc, per si l'escena és negra i no hi ha cap color per conservar.
        if (esDeColor(el.atributs[k])) valorsCanal[el.canals[k]].color[s] = el.atributs[k] == 'W' ? 0 : 255;
      }
      separaColor(el, finals, s);
    }
  }
}

void carregaDades() {
  nvs3Operativa = nvs_flash_init_partition(PARTICIO_V3) == ESP_OK;
  if (obreNvs3()) {
    const bool bona = prefs.getUChar("conversio", 0) == 1 &&
                      llegeixBlob("params", &Parametres, sizeof(Parametres)) && parametresBons();
    if (bona) llegeixNvs3();
    prefs.end();
    if (bona) return;
  }

  // Zona nova, conversió a mitges o dades malmeses: es torna a convertir.
  converteixDadesAntigues();
  for (int intent = 0; intent < 2; intent++) {
    if (!reiniciaNvs3() || !saveTot() || !obreNvs3()) continue;
    const bool marcada = prefs.putUChar("conversio", 1) == 1;
    prefs.end();
    if (marcada) {
      Serial.println(F("[NVS] conversió feta"));
      return;
    }
  }
  nvs3Operativa = false;
  Serial.println(F("[NVS] ERROR: la zona nvs3 no funciona. Els canvis no es desaran."));
}

void loadBtName() {
  prefs.begin("ardmxevo", false);
  btDeviceName = prefs.isKey("btname") ? prefs.getString("btname", DEFAULT_BLUETOOTH_NAME)
                                        : String(DEFAULT_BLUETOOTH_NAME);
  prefs.end();
}

void loadPin() {
  prefs.begin("ardmxevo", false);
  storedPin = prefs.getString("pin", "");
  prefs.end();
}

// ---------------------------------------------------------------------------
// Sanejament de text
// ---------------------------------------------------------------------------

String sanitizeName(const String &rawInput) {
  String clean = "";
  for (unsigned int i = 0; i < rawInput.length(); i++) {
    const char c = rawInput.charAt(i);
    if (isAlphaNumeric(c) || c == '_') clean += c;
    if ((int)clean.length() >= MAX_BLUETOOTH_NAME_LENGTH) break;
  }
  return clean;
}

// Només xifres, exactament PIN_LENGTH — qualsevol altra cosa (buit, massa
// curt, no numèric) es considera invàlida (String buida de retorn).
String sanitizePin(const String &rawInput) {
  String clean = "";
  for (unsigned int i = 0; i < rawInput.length(); i++) {
    const char c = rawInput.charAt(i);
    if (isDigit(c)) clean += c;
  }
  if (clean.length() != PIN_LENGTH) return "";
  return clean;
}

// Talla a maxBytes BYTES, sense partir mai un caràcter UTF-8 pel mig
// (bytes de continuació amb el patró de bits 10xxxxxx, màscara 0xC0==0x80).
String sanitizeText(const String &rawInput, int maxBytes) {
  String clean = "";
  for (unsigned int i = 0; i < rawInput.length(); i++) {
    const char c = rawInput.charAt(i);
    if (c != '!' && c != '$' && c != '|') clean += c;
  }
  if ((int)clean.length() <= maxBytes) return clean;

  int cut = maxBytes;
  while (cut > 0 && (clean.charAt(cut) & 0xC0) == 0x80) cut--;
  return clean.substring(0, cut);
}

// ---------------------------------------------------------------------------
// LED d'estat — mateixos 5 modes que el Mega, sondejats a loop() en lloc
// d'una interrupció de Timer1 (no cal a l'ESP32).
// ---------------------------------------------------------------------------

void actualitzarModeLed() {
  if (inicialitzantUSB) {
    modeLed = LED_INICIALITZANT_USB;
  } else if (MusicaMP3 > 0 && !dfplayerUSBDisponible) {
    modeLed = LED_SENSE_USB;
  } else if (EstatSelector == 1 || cicloEnCurso) {
    modeLed = LED_CICLE;
  } else {
    modeLed = LED_NORMAL;
  }
}

void updateStatusLed() {
  static uint32_t lastTick = 0;
  static int contador = 0;

  const uint32_t now = millis();
  if (now - lastTick < 200) return;  // mateix "tick" de 200ms que el Timer1 del Mega
  lastTick = now;
  contador++;

  switch (modeLed) {
    case LED_NORMAL:
      digitalWrite(STATUS_LED_PIN, HIGH);
      break;
    case LED_CICLE:
      digitalWrite(STATUS_LED_PIN, (contador % 5) == 4 ? LOW : HIGH);
      break;
    case LED_ARRANCADA:
    case LED_INICIALITZANT_USB:
      digitalWrite(STATUS_LED_PIN, (contador % 2) == 0 ? HIGH : LOW);
      break;
    case LED_SENSE_USB:
      switch (contador % 10) {
        case 0:
        case 2:
          digitalWrite(STATUS_LED_PIN, HIGH);
          break;
        default:
          digitalWrite(STATUS_LED_PIN, LOW);
          break;
      }
      break;
  }
}

// ---------------------------------------------------------------------------
// Cicle / escenes — portat gairebé literalment del Mega (ARDMX4.ino V4.18)
// ---------------------------------------------------------------------------

bool PrepararReproductorSiCal() {
  if (MusicaMP3 <= 0) {
    dfplayerUSBDisponible = true;
    return false;
  }
  return miReproductor->estaInicializado() && dfplayerUSBDisponible;
}

// En donar corrent, el cicle espera el reproductor perquè llums i música
// comencin alhora. Sense cançó ni sons programats no espera res.
bool esperaReproductor() {
  if (!reproductorArrencant) return false;
  if (MusicaMP3 > 0) return true;
  for (const EventData &ev : events) {
    if (ev.pistaSo > 0) return true;
  }
  return false;
}

void oblidaCanco() { cicleEsperaMusica = cancoPendent = cancoPerComprovar = false; }

void tocaCanco() {
  miReproductor->reproducir(MusicaMP3);
  cancoPendent = false;
  cancoPerComprovar = fallades < 2;
  estatDemanat = false;
  cancoMs = millis();
}

// El mòdul pot contestar que tot va bé i no tocar res. Uns segons després de
// manar la cançó se li pregunta; si no toca, es reinicia i es torna a provar un
// sol cop. Si tampoc, no s'hi insisteix fins que es torni a donar corrent: hi
// pot haver mòduls que toquin però no sàpiguen contestar.
void comprovaCanco() {
  constexpr uint32_t COMPROVA_MS = 3000, RESPOSTA_MS = 1000;
  if (!cancoPerComprovar) return;
  if (!dfplayerUSBDisponible) {
    cancoPerComprovar = false;
    return;
  }
  if (EstatPlay == "Pausa" || eventSoActiu != -1) {
    estatDemanat = false;
    cancoMs = millis();
    return;
  }
  if (!estatDemanat) {
    if (millis() - cancoMs < 500) miReproductor->oblidaAcabada();  // la d'abans
    if (millis() - cancoMs < COMPROVA_MS) return;
    miReproductor->demanaEstat(dfSerial);
    estatDemanat = true;
    estatDemanatMs = millis();
    return;
  }
  const int estat = miReproductor->estat();
  if (estat == -1 && millis() - estatDemanatMs < RESPOSTA_MS) return;

  cancoPerComprovar = false;
  if ((estat != -1 && (estat & 0xFF) == 1) || miReproductor->acabada()) {
    if (fallades > 0) Serial.println(F("DFPlayer: ara la cançó sona."));
    fallades = 0;
    return;
  }
  Serial.print(F("DFPlayer: la cançó no sona, estat "));
  Serial.println(estat);
  if (++fallades == 1) {
    cancoPendent = true;
    miReproductor->iniciaPreparacio();
  }
}

void NouCicle();

void GestioDFPlayer() {
  inicialitzantUSB = miReproductor->preparant() && (MusicaMP3 > 0 || esperaReproductor());
  if (miReproductor->preparant()) {
    if (miReproductor->avancaPreparacio()) {
      reproductorArrencant = inicialitzantUSB = false;
      if (!miReproductor->estaInicializado()) cancoPendent = false;
    }
  } else if (MusicaMP3 > 0) {
    if (miReproductor->estaInicializado()) {
      miReproductor->comprobarEventos();
      comprovaCanco();
    } else {
      const uint32_t REINTENT_DFPLAYER_MS = 5000;
      static uint32_t ultimReintent = 0;
      if (millis() - ultimReintent >= REINTENT_DFPLAYER_MS) {
        ultimReintent = millis();
        miReproductor->iniciaPreparacio();
      }
    }
  }

  if (EstatPlay == "Pausa") return;
  if (cicleEsperaMusica && !esperaReproductor()) {
    NouCicle();
  } else if (cancoPendent && !miReproductor->preparant()) {
    if (PrepararReproductorSiCal()) tocaCanco();
    cancoPendent = false;
  }
}

uint64_t duradaFaseUs(int fase) { return Parametres.durades[fase] * 100000ULL; }

// Durada del cicle, en dècimes de segon, amb les primeres `escenes` escenes.
uint32_t duradaCicleDs(int escenes) {
  uint32_t total = 0;
  for (int f = 0; f < escenes * 2; f++) total += Parametres.durades[f];
  return total;
}

// Un canvi que fa passar el cicle de 70 minuts no es deixa fer; escurçar-ne un
// que ja en passava (convertit de la v2.2), sí.
bool cicleMassaLlarg(uint32_t nouDs) {
  return nouDs > MAX_CICLE_DS && nouDs > duradaCicleDs(NumeroEscenes);
}

// L'app v2 no està preparada per a més de 4 escenes (el seu editor de
// transicions en buscaria una que no té): V18 no passa mai de 4. El nombre
// real el dona V84.
int escenesPerAppV2() { return min(NumeroEscenes, ESCENES_V2); }

// V15 i V21-V28: les pantalles v2 veuen les 8 primeres fases. Mai més de 8:
// V[29] en endavant té altres usos (V35 és l'ordre de canvi d'escena).
void mostraTemps() {
  V[15] = duradaCicleDs(NumeroEscenes) / 10.0f;
  uint32_t acumulat = 0;
  for (int f = 0; f < FASES_V2; f++) {
    acumulat += Parametres.durades[f];
    V[21 + f] = tempsMostrat[f] = acumulat / 10.0f;
  }
}

// ---------------------------------------------------------------------------
// Events — disparament/superposició/revert (vegeu la definició d'EventData
// i canalForcatPerEvent/eventDisparat/eventActiu/eventFinsS/eventSoActiu
// més amunt). Un event és una acció programada en un instant concret del
// cicle (tempsActualCicle, la mateixa base de temps que AvancarCicleSiCal())
// que dura eventFinsS-moment segons abans de revertir-se.
// ---------------------------------------------------------------------------

// Progrés de la transició actual segons el temps real transcorregut, no
// comptant passos: així el retard de loop() no s'acumula. En pausa,
// tempsActualEstat està congelat i el progrés també.
uint32_t progresTransicio() {
  const uint64_t durada = duradaFaseUs(EstatActual);
  if (tempsActualEstat >= durada) return PROGRES_COMPLET;
  return (uint32_t)(tempsActualEstat * PROGRES_COMPLET / durada);
}

// Recalcula immediatament valorActual[i] segons el que toca ara — p.ex. just
// després d'alliberar canalForcatPerEvent[i], perquè el canal no es quedi
// "penjat" amb el valor forçat fins al proper canvi d'escena.
void recalcularCanalNormal(int i) {
  if (!cicleEnMarxa()) {
    actualizarCanalFix(i, estatMostrat);
  } else if (EstatActual % 2 == 0 || NumeroEscenes == 1) {
    actualizarCanalFix(i, EstatActual);
  } else {
    actualizarCanalTransicio(i, EstatActual, progresTransicio());
  }
}

void dispararEvent(int e) {
  const EventData &ev = events[e];
  eventDisparat[e] = true;
  eventActiu[e] = true;
  eventFinsS[e] = (uint32_t)ev.momentS + ev.duradaS;

  if (ev.pistaSo > 0) {
    // El més recent sempre guanya: si un altre event ja tenia el so actiu,
    // es talla abans de començar el nou (mateix mecanisme ja validat al
    // sketch de prova prova_so_extra).
    if (eventSoActiu != -1 && eventSoActiu != e) {
      miReproductor->pararAdvertise();
    }
    miReproductor->dispararAdvertise(ev.pistaSo);
    eventSoActiu = e;
  }

  if (ev.canal > 0) {
    const int idx0 = ev.canal - 1;
    if (idx0 >= 0 && idx0 < numeroCanals) {
      canalForcatPerEvent[idx0] = e;  // pren el control encara que un altre event ja el tingués
      valorActual[idx0] = ev.valor;
    }
  }
}

void revertirEvent(int e) {
  const EventData &ev = events[e];
  eventActiu[e] = false;

  // Només para el so / allibera el canal si ENCARA és aquest event qui el
  // controla — si un altre event més recent ja l'ha pres (mateix so o
  // mateix canal), aquest revert no ha de desfer el seu efecte (vegeu
  // dispararEvent()).
  if (ev.pistaSo > 0 && eventSoActiu == e) {
    miReproductor->pararAdvertise();
    eventSoActiu = -1;
  }

  if (ev.canal > 0) {
    const int idx0 = ev.canal - 1;
    if (idx0 >= 0 && idx0 < numeroCanals && canalForcatPerEvent[idx0] == e) {
      canalForcatPerEvent[idx0] = -1;
      recalcularCanalNormal(idx0);
    }
  }
}

// ---- Prova manual d'un event (V78) ----
// Dispara l'event N immediatament des de l'app (botó "Provar" a la
// pantalla Events), ignorant el seu "moment" configurat — pensat per
// verificar el so/canal sense haver d'esperar que el cicle hi arribi.
// Reutilitza dispararEvent()/revertirEvent() (el "més recent sempre
// guanya" i el guard canalForcatPerEvent[] apliquen igual), però amb el
// seu propi temporitzador basat en millis() perquè funcioni tant si el
// cicle és actiu com aturat (GestioEvents() només avança amb
// tempsActualCicle, que no es mou si no hi ha cap cicle en marxa).
int8_t testEventActiu = -1;
uint32_t testEventFinsMillis = 0;

void dispararEventTest(int idx) {
  if (idx < 0 || idx >= MAX_EVENTS) return;
  const EventData &ev = events[idx];
  if (ev.pistaSo == 0 && ev.canal == 0) return;  // event buit, res a provar

  dispararEvent(idx);
  testEventActiu = idx;
  testEventFinsMillis = millis() + (uint32_t)ev.duradaS * 1000UL;
}

void gestionarTestEvent() {
  if (testEventActiu == -1) return;
  if ((int32_t)(millis() - testEventFinsMillis) >= 0) {
    const int idx = testEventActiu;
    // Confirmat en maquinari real: si l'advertise() acaba sol abans que
    // s'esgoti la "durada" configurada (el .mp3 de ADVERT és més curt que
    // la durada), el DFPlayer reprèn tota sola la música de fons — el
    // mateix comportament ja validat i volgut durant un event real d'un
    // cicle en marxa (vegeu dispararEvent()). Aquí, en una prova manual
    // sense cap cicle actiu, aquesta música de fons NO hauria de sonar en
    // absolut un cop passada la durada — per això cal aquest stop()
    // explícit addicional (stopAdvertise() per si sol no evita que es
    // reprengui, només escurça l'advertise en si), i només si aquest event
    // encara era qui tenia el so (mateix guard que revertirEvent(), per no
    // tallar el so d'un altre event que ja l'hagi pres mentrestant).
    const bool teniaElSo = events[idx].pistaSo > 0 && eventSoActiu == idx;
    revertirEvent(idx);
    testEventActiu = -1;
    if (teniaElSo) miReproductor->detener();
  }
}

// Cridat des d'AvancarCicleSiCal() amb la mateixa base de temps
// (tempsActualCicle) que la resta del cicle. Cada event es dispara com a
// màxim un cop per cicle (eventDisparat[]), reiniciat a NouCicle().
void GestioEvents() {
  const uint32_t tempsActualCicleS = tempsActualCicle / 1000000UL;

  for (int e = 0; e < MAX_EVENTS; e++) {
    const EventData &ev = events[e];
    if (ev.pistaSo == 0 && ev.canal == 0) continue;  // event buit/no configurat

    if (!eventDisparat[e] && tempsActualCicleS >= ev.momentS) {
      dispararEvent(e);
    }
    if (eventActiu[e] && tempsActualCicleS >= eventFinsS[e]) {
      revertirEvent(e);
    }
  }
}

// Allibera qualsevol so/canal encara forçat per un event i reinicia l'estat
// de disparament — cal cridar-ho SEMPRE abans del bucle actualizarCanalFix()
// de NouCicle()/PararReproduccio(), perquè el guard de canalForcatPerEvent
// no bloquegi la reinicialització normal dels canals.
void resetEvents() {
  for (int e = 0; e < MAX_EVENTS; e++) {
    const EventData &ev = events[e];
    if (eventActiu[e]) {
      if (ev.pistaSo > 0 && eventSoActiu == e) {
        miReproductor->pararAdvertise();
        eventSoActiu = -1;
      }
      if (ev.canal > 0) {
        const int idx0 = ev.canal - 1;
        if (idx0 >= 0 && idx0 < CHANNEL_BUFFER_SIZE && canalForcatPerEvent[idx0] == e) {
          canalForcatPerEvent[idx0] = -1;
        }
      }
    }
    eventDisparat[e] = false;
    eventActiu[e] = false;
  }
}

void NouCicle() {
  text1 = " ";
  for (int f = 0; f < NumeroEscenes * 2; f++) {
    if (Parametres.durades[f] < 1) {
      text1 = "Error seqüencia";
      Serial.println(F("Error sequencia temporal"));
      return;
    }
  }

  EstatActual = 0;
  oblidaCanco();
  cicleEsperaMusica = esperaReproductor();

  if (cicleEsperaMusica) {
    Serial.println(F("El cicle espera el reproductor a l'escena 1"));
  } else {
    Serial.print(F("Inici Nou Cicle. Estat inicial = "));
    Serial.print(EstatActual);
    Serial.print(F(" MusicaMP3 = "));
    Serial.println(MusicaMP3);
  }

  resetEvents();

  if (cicleEsperaMusica) {
    // GestioDFPlayer() el tornarà a començar
  } else if (PrepararReproductorSiCal()) {
    tocaCanco();
  } else {
    cancoPendent = MusicaMP3 > 0 && miReproductor->preparant();
  }

  for (int i = 0; i < numeroCanals; i++) {
    actualizarCanalFix(i, EstatActual);
  }

  iniciCicle = iniciFase = esp_timer_get_time();
  tempsActualCicle = tempsActualEstat = 0;

  V[10] = EstatActual + 1;
}

void PararReproduccio() {
  text1 = "  ";
  EstatPlay = "Stop";
  V[12] = 0;
  V[13] = 0;
  V[14] = 0;
  V[10] = 0;
  cicloEnCurso = false;
  oblidaCanco();

  EstatActual = 0;
  estatMostrat = 0;
  resetEvents();

  // detener() ha d'anar DESPRÉS de resetEvents(), no abans: si un event
  // encara tenia el so actiu, resetEvents() crida pararAdvertise()
  // (stopAdvertise()), que el DFPlayer interpreta com "reprèn la música de
  // fons anterior" (el mateix mecanisme ja validat/corregit a
  // gestionarTestEvent() per al botó "Provar"). Si detener() es crida
  // ABANS, aquest resum posterior el "guanya" i queda sonant música
  // encara que el cicle ja estigui aturat — confirmat en maquinari real:
  // aturar la reproducció just abans que acabés un event de so la deixava
  // sonant tota sola, sense que el cicle avancés. Cridant-lo AL FINAL,
  // sempre és l'última ordre que rep el mòdul.
  miReproductor->detener();

  for (int i = 0; i < numeroCanals; i++) {
    actualizarCanalFix(i, EstatActual);
  }

  tempsActualEstat = tempsActualCicle = 0;
  iniciFase = iniciCicle = esp_timer_get_time();

  Serial.println(F("Parada reproducció"));
}

// Passa a la fase següent. false si el cicle s'ha acabat (i n'ha començat un
// altre o s'ha aturat).
bool CanviEstat() {
  if (EstatActual >= NumeroEscenes * 2 - 1) {
    if (EstatSelector == 1 || EstatSelector == 7) {
      NouCicle();
    } else if (EstatSelector == 2) {
      PararReproduccio();
      triggerAnterior = digitalRead(TRIGGER_PIN);
      Serial.println(F("Cicle complet finalitzat. Esperant nou flanc de trigger."));
    }
    return false;
  }

  // Des del final teòric de la fase, no des d'ara: el retard d'una volta de
  // loop() no es passa a la fase següent.
  iniciFase += duradaFaseUs(EstatActual);
  EstatActual++;
  V[10] = EstatActual + 1;
  return true;
}

void AvancarCicleSiCal() {
  const uint64_t ara = esp_timer_get_time();
  if (cicleEsperaMusica) {
    iniciCicle = iniciFase = ara;
    return;
  }
  tempsActualEstat = ara - iniciFase;
  tempsActualCicle = ara - iniciCicle;
  V[14] = (uint32_t)(tempsActualCicle / 1000000ULL);

  // while i no if: una volta de loop() pot durar més que una fase de 0,1 s.
  bool canviada = false;
  while (tempsActualEstat >= duradaFaseUs(EstatActual)) {
    if (!CanviEstat()) {
      canviada = false;
      break;
    }
    canviada = true;
    tempsActualEstat = ara - iniciFase;
  }

  if (EstatActual % 2 == 0) {
    if (canviada) {
      for (int i = 0; i < numeroCanals; i++) actualizarCanalFix(i, EstatActual);
    }
  } else if (NumeroEscenes != 1 &&
             (canviada || ara - ultimCalculTransicio >= INTERVAL_TRANSICIO_US)) {
    ultimCalculTransicio = ara;
    const uint32_t progres = progresTransicio();
    for (int i = 0; i < numeroCanals; i++) actualizarCanalTransicio(i, EstatActual, progres);
  }

  GestioEvents();
}

void PausarReproduccio() {
  text1 = ">> Pausa <<";
  EstatPlay = "Pausa";
  miReproductor->pausar();
  pausaCicleInici = esp_timer_get_time();
}

void ContinuarReproduccio() {
  text1 = ">> reproduint <<";
  EstatPlay = "Play";
  if (!cicleEsperaMusica && !cancoPendent) miReproductor->reanudar();

  const uint64_t pausaDuracio = esp_timer_get_time() - pausaCicleInici;
  iniciFase += pausaDuracio;
  iniciCicle += pausaDuracio;
}

void IniciarReproduccio() {
  if (V[12] == 0) return;
  text1 = ">> reproduint <<";
  EstatPlay = "Play";
  V[13] = 0;
  cicloEnCurso = true;
  editantEscena = false;
  NouCicle();
}

void Reproduint() {
  text1 = "... reproduint ...";
}

void GestioCicles() {
  if (V[12] == 1 && EstatPlay == "Stop") IniciarReproduccio();
  if (V[12] == 0 && (EstatPlay == "Play" || EstatPlay == "Pausa")) PararReproduccio();
  if (V[13] == 1 && EstatPlay == "Play") PausarReproduccio();
  if (V[12] == 1 && V[13] == 0 && EstatPlay == "Pausa") ContinuarReproduccio();
  if (V[12] == 1 && EstatPlay == "Play") Reproduint();
}

// Canvis de temps des de l'app v2 (V21-V28, segons acumulats). Moure un punt
// desplaça els posteriors: només canvia la durada d'aquella fase.
void GravacioIntervals() {
  const int fases = min(NumeroEscenes * 2, FASES_V2);
  for (int i = 0; i < fases; i++) {
    if (V[i + 21] == tempsMostrat[i]) continue;

    bool bona = NumeroEscenes <= ESCENES_V2;  // amb més, l'app v2 no pot canviar temps
    const float diferencia = V[i + 21] - tempsMostrat[i];
    for (int j = i + 1; j < fases; j++) V[j + 21] += diferencia;

    int32_t noves[FASES_V2];
    int32_t anterior = 0;
    for (int j = 0; j < fases && bona; j++) {
      const int32_t acumulat = lroundf(V[j + 21] * 10);
      noves[j] = acumulat - anterior;
      anterior = acumulat;
      if (noves[j] < 1 || noves[j] > 65535) bona = false;
    }
    if (bona && cicleMassaLlarg(anterior)) bona = false;

    if (bona) {
      for (int j = 0; j < fases; j++) Parametres.durades[j] = noves[j];
      markParamsDirty();
    }
    text1 = bona ? " " : "Error seqüencia";
    mostraTemps();
  }
}

void Cicle() {
  GravacioIntervals();
  GestioCicles();
}

// Inicialitza tots els canals a la primera escena.
void inicializarCanals() {
  apagarTotsElsCanals();
  aplicarSelector(0);
}

void aplicarSelector(int estat) {
  estatMostrat = estat;
  for (int i = 0; i < numeroCanals; i++) {
    actualizarCanalFix(i, estat);
  }
}

void RecuperarValorsCanals() {
  V[1] = valorFinal(Canal_1 - 1, EscenaActiva - 1);
  V[2] = valorFinal(Canal_2 - 1, EscenaActiva - 1);
  V[3] = valorFinal(Canal_3 - 1, EscenaActiva - 1);

  enviarCanalEscena(Canal_1 - 1, EscenaActiva - 1);
  enviarCanalEscena(Canal_2 - 1, EscenaActiva - 1);
  enviarCanalEscena(Canal_3 - 1, EscenaActiva - 1);
}

void InicialitzarPrograma() {
  Serial.println(F("Inicialitzar el programa"));

  resetEvents();

  numeroCanals = constrain(Parametres.NumeroCanals, 1, MAX_CANALS);
  V[40] = numeroCanals;
  V[39] = MAX_CANALS;

  NumeroEscenes = Parametres.NumeroEscenes;
  V[18] = escenesPerAppV2();

  V[16] = Parametres.NivellVolum;
  NivellVolum = Parametres.NivellVolum;
  miReproductor->ajustarVolumen(NivellVolum);

  V[0] = Parametres.NumeroMusica;
  MusicaMP3 = Parametres.NumeroMusica;

  mostraTemps();

  inicializarCanals();

  V[9] = EscenaActiva = 1;
  V[4] = Canal_1 = 1;
  V[5] = Canal_2 = 2;
  V[6] = Canal_3 = 3;

  RecuperarValorsCanals();

  V[12] = 0;
  V[13] = 0;
  V[41] = 0;
  V[42] = 0;
}

// ---------------------------------------------------------------------------
// El mode desat (Parametres.EstatSelector) és el que mana en donar corrent:
//   1 automàtic, 2 polsador, 3-6 escena 1-4 fixa, 7 no triat (tots com a la v2)
//   8-11 escena 5-8 fixa (v3). L'app v2 no els coneix: V11 li diu 7.
// V11 i EstatSelector diuen què fa ara. Quan no els canvia l'app v2 es posen
// alhora: si no, loop() hi veuria un canvi de mode, i el desaria.
// ---------------------------------------------------------------------------
int modeEscenaFixa(int escena) { return escena <= ESCENES_V2 ? escena + 2 : escena + 3; }

int escenaFixa() {
  const int mode = Parametres.EstatSelector;
  if (mode >= 3 && mode <= 6) return mode - 2;
  return mode >= 8 && mode <= MAX_ESCENES + 3 ? mode - 3 : 0;
}

int finalDesat() {
  const int mode = Parametres.EstatSelector;
  return mode == 1 || mode == 2 ? mode : escenaFixa() ? 3 : 0;
}

bool cicleGirant() { return (EstatSelector == 1 && NumeroEscenes > 1) || cicloEnCurso; }

void posaModeAra(int mode) {
  V[11] = EstatSelector = mode;
  editantEscena = modeTriat = false;
  // Si el polsador ja està premut, no compta: cal que es torni a prémer.
  triggerAnterior = digitalRead(TRIGGER_PIN);
}

void desaMode(int mode) {
  if (Parametres.EstatSelector == mode) return;
  Parametres.EstatSelector = mode;
  markParamsDirty();
}

void mostraEscena1(int mode) {
  posaModeAra(mode);
  V[35] = 0;
  V[9] = EscenaActiva = 1;
  aplicarSelector(0);
  RecuperarValorsCanals();
}

void mostraEscenaFixa() {
  const int escena = escenaFixa();
  posaModeAra(escena <= ESCENES_V2 ? modeEscenaFixa(escena) : 7);
  V[35] = 0;
  V[9] = EscenaActiva = escena <= ESCENES_V2 ? 1 : escena;
  aplicarSelector((escena - 1) * 2);
  RecuperarValorsCanals();
}

// Posa en marxa el mode de V11.
void aplicaMode() {
  // Amb una sola escena no hi ha cicle: s'ensenya, i el que hi ha desat queda.
  if (EstatSelector == 1 && NumeroEscenes == 1) V[11] = EstatSelector = 3;
  switch (EstatSelector) {
    case 1:
      NouCicle();
      break;
    case 2:
    case 3:
      aplicarSelector(0);
      break;
    case 4:
      aplicarSelector(2);
      break;
    case 5:
      aplicarSelector(4);
      break;
    case 6:
      aplicarSelector(6);
      break;
    case 7:
      RecuperarValorsCanals();
      break;
    default:
      break;
  }
}

// Canvia el nombre d'escenes actives sense tocar ni les durades ni les dades
// de cap escena. false si el cicle passaria de 70 minuts.
//
// continua: si se'n treuen amb el cicle en marxa (o en pausa), no s'atura. Si
// la fase on era ja no hi és, passa a l'escena 1.
bool canviaNombreEscenes(int nombre, bool continua = false) {
  if (nombre == NumeroEscenes) return true;
  if (cicleMassaLlarg(duradaCicleDs(nombre))) return false;
  if (escenaFixa() > nombre) desaMode(modeEscenaFixa(1));
  if (continua && nombre > 1 && nombre < NumeroEscenes && cicleEnMarxa()) {
    Parametres.NumeroEscenes = NumeroEscenes = nombre;
    Parametres.EscenaActiva = 1;
    markParamsDirty();
    V[18] = escenesPerAppV2();
    mostraTemps();
    V[35] = 0;
    V[9] = EscenaActiva = 1;
    if (EstatActual >= nombre * 2) {
      const bool enPausa = EstatPlay == "Pausa";
      NouCicle();
      if (enPausa) PausarReproduccio();
    }
    RecuperarValorsCanals();
    return true;
  }
  PararReproduccio();
  Parametres.EscenaActiva = 1;
  Parametres.NumeroEscenes = nombre;
  markParamsDirty();
  InicialitzarPrograma();
  if (finalDesat() == 3 && !cicleEnMarxa() && !editantEscena) mostraEscenaFixa();
  else aplicaMode();
  return true;
}

void Escenes() {
  // Es desa primer qualsevol edicio pendent dels 3 sliders visibles (V[1..3]
  // diferent del valor ja desat per a l'escena activa) — ABANS de mirar si
  // tambe ha arribat un canvi d'escena (V[35]) o de grup de canals (V[7])
  // en aquest mateix cicle de loop(): dos escriptures fetes molt seguides
  // des de l'app (l'usuari mou un slider i de seguida canvia d'escena/grup)
  // poden arribar totes dues abans que loop() torni a cridar Escenes(), i
  // les branques de V[35]/V[7] de mes avall surten amb "return" de seguida
  // — mai arribaven a la comprovacio de V[1..3] guardada aqui baix. A sobre,
  // aquestes branques ja criden RecuperarValorsCanals(), que sobreescriu
  // V[1..3] amb el valor antic — l'edicio es perdia en silenci sense
  // arribar-se mai a desar. Confirmat en maquinari real.
  if (V[1] != valorFinal(Canal_1 - 1, EscenaActiva - 1)) {
    guardarEnviarValor(Canal_1 - 1, EscenaActiva - 1, (int)V[1]);
  }
  if (V[2] != valorFinal(Canal_2 - 1, EscenaActiva - 1)) {
    guardarEnviarValor(Canal_2 - 1, EscenaActiva - 1, (int)V[2]);
  }
  if (V[3] != valorFinal(Canal_3 - 1, EscenaActiva - 1)) {
    guardarEnviarValor(Canal_3 - 1, EscenaActiva - 1, (int)V[3]);
  }

  if (V[35] != 0) {
    V[9] = EscenaActiva + V[35];
    if (V[9] < 1) V[9] = 1;
    // No es pot avançar més enllà de l'última
    // escena activa configurada.
    if (V[9] > NumeroEscenes) V[9] = NumeroEscenes;

    EscenaActiva = V[9];
    Parametres.EscenaActiva = EscenaActiva;

    RecuperarValorsCanals();

    const int estatCorrespondent = (EscenaActiva - 1) * 2;
    aplicarSelector(estatCorrespondent);

    V[35] = 0;
    return;
  }

  if (V[7] != 0) {
    if (Canal_1 == 1 && V[7] == -1) return;
    if (Canal_3 >= numeroCanals && V[7] == 1) return;

    Canal_1 += 3 * (int)V[7];
    Canal_2 += 3 * (int)V[7];
    Canal_3 += 3 * (int)V[7];
    V[4] = Canal_1;
    V[5] = Canal_2;
    V[6] = Canal_3;

    RecuperarValorsCanals();
    V[7] = 0;
    return;
  }
}

int ultimCanalXarxa();  // definida amb la xarxa de dispositius, més avall

void AjustVolum() {
  if (V[16] != NivellVolum) {
    NivellVolum = Parametres.NivellVolum = (int)V[16];
    markParamsDirty();
    miReproductor->ajustarVolumen(NivellVolum);
  }
}

// Deixa la v3 de fàbrica. La marca de conversió de nvs3 no es toca: si es
// perdés, en tornar a engegar es convertirien les dades antigues i
// reapareixeria la configuració esborrada. El mode (V11) es conserva, com a la
// v2.2.
void performFactoryReset() {
  const int32_t mode = Parametres.EstatSelector;
  parametresPerDefecte();
  Parametres.EstatSelector = mode;
  if (escenaFixa() > Parametres.NumeroEscenes) Parametres.EstatSelector = modeEscenaFixa(1);
  memset(nomsEscena, 0, sizeof(nomsEscena));

  for (int i = 0; i < CHANNEL_BUFFER_SIZE; i++) {
    posaCanalPerDefecte(i);
    valorActual[i] = 0;
  }
  memset(channelNames, 0, sizeof(channelNames));
  pessebeName = "";
  descripcio = "";
  memset(events, 0, sizeof(events));
  memset(dispositius, 0, sizeof(dispositius));
  memset(govern, 0, sizeof(govern));
  provaDispositiu = 0;

  saveTot();

  Serial.println(F("Reset de fàbrica complet."));

  InicialitzarPrograma();
}

void ConfiguracioParametres() {
  // Es compara amb el que V18 ensenya, no amb NumeroEscenes: amb 8 escenes,
  // V18 val 4 i això no és cap ordre de passar a 4.
  if (V[18] != escenesPerAppV2()) {
    const int nombre = (int)V[18];
    if (nombre >= 1 && nombre <= ESCENES_V2) canviaNombreEscenes(nombre);
    V[18] = escenesPerAppV2();
  }

  if (V[0] != MusicaMP3) {
    MusicaMP3 = Parametres.NumeroMusica = (int)V[0];
    markParamsDirty();
  }

  // v3: es respecta el nombre exacte, sense arrodonir a múltiple de 3.
  // No pot quedar per sota de l'últim canal que fa servir un dispositiu.
  const int novesCanals = max((int)constrain((int)V[40], 1, MAX_CANALS), ultimCanalXarxa());
  if (V[40] != novesCanals) V[40] = novesCanals;
  if (novesCanals != numeroCanals) {
    numeroCanals = Parametres.NumeroCanals = novesCanals;
    V[40] = numeroCanals;
    markParamsDirty();
    InicialitzarPrograma();
  }

  if (V[41] == 1 && V[42] == 1) {
    performFactoryReset();
    V[41] = V[42] = 0;
  }
}

// ---------------------------------------------------------------------------
// Protocol `!Vxx=valor$` / `!Vxx=?$`
// ---------------------------------------------------------------------------

// Envia una trama completa per BLE, fragmentada en trossos de com a màxim
// el MTU negociat amb el client actual — mateixa lògica que
// ardmx-one-firmware's pròpia sendFrame(), vegeu el comentari de capçalera
// d'aquest fitxer.
void sendFrame(const String &frame) {
  if (!bleClientConnected || bleNotifyCharacteristic == nullptr) return;

  const uint16_t mtu = bleServer != nullptr
      ? bleServer->getPeerMTU(bleConnHandle)
      : 0;
  const size_t chunkSize = (mtu > 23) ? (size_t)(mtu - 3) : 20;

  const size_t len = frame.length();
  size_t offset = 0;
  while (offset < len) {
    const size_t n = min(len - offset, chunkSize);
    bleNotifyCharacteristic->setValue(
        (const uint8_t *)frame.c_str() + offset, n);
    bleNotifyCharacteristic->notify();
    offset += n;
  }
}

void replyNumber(int index, float value) {
  String frame = "!V";
  if (index < 10) frame += '0';
  frame += index;
  frame += '=';
  // String(value, 2): mateix format que SerialBT.print(float) feia servir
  // per defecte (2 decimals) — es manté igual per no canviar res del que
  // l'app espera rebre.
  frame += String(value, 2);
  frame += '$';
  sendFrame(frame);
}

void replyText(int index, const char *text) {
  String frame = "!V";
  if (index < 10) frame += '0';
  frame += index;
  frame += '=';
  frame += text;
  frame += '$';
  sendFrame(frame);
}

void handleNameChange(const String &rawInput) {
  const String clean = sanitizeName(rawInput);
  if (clean.length() == 0) return;

  prefs.begin("ardmxevo", false);
  prefs.putString("btname", clean);
  prefs.end();

  btDeviceName = clean;
  replyText(63, btDeviceName.c_str());

  delay(200);
  ESP.restart();
}

// V73: l'app hi envia el PIN per autenticar-se just després de connectar.
// Sempre es processa (encara que ja calgui PIN i no s'hagi enviat encara),
// és precisament l'única manera d'arribar a autenticar-se.
void handlePinVerify(const String &rawInput) {
  const String attempt = sanitizePin(rawInput);
  pinAuthenticated = storedPin.length() > 0 && attempt == storedPin;
  replyText(73, pinAuthenticated ? "OK" : "ERROR");
}

// V74: posar/canviar el PIN — només té efecte si ja estàs autenticat (o si
// encara no hi havia cap PIN, cas en què "autenticat" ja és cert per
// definició, vegeu la comprovació al capdamunt de processFrame()).
void handlePinSet(const String &rawInput) {
  const String clean = sanitizePin(rawInput);
  if (clean.length() == 0) return;

  prefs.begin("ardmxevo", false);
  prefs.putString("pin", clean);
  prefs.end();

  storedPin = clean;
  replyText(74, "OK");
}

// V75: restableix el PIN (torna a "sense PIN"). Sempre s'accepta,
// independentment de pinAuthenticated — vegeu el comentari de storedPin
// sobre per què això és acceptable per l'amenaça real que es vol evitar.
void handlePinReset(const String &rawInput) {
  prefs.begin("ardmxevo", false);
  prefs.remove("pin");
  prefs.end();

  storedPin = "";
  pinAuthenticated = false;
  replyText(75, "OK");
}

void handleChannelNameChange(int index, const String &rawInput) {
  const int slot = index - 65;
  const int channel = (slot == 0) ? Canal_1 : (slot == 1) ? Canal_2 : Canal_3;
  const String clean = sanitizeText(rawInput, MAX_CHANNEL_NAME_LENGTH);
  clean.toCharArray(channelNames[channel - 1], MAX_CHANNEL_NAME_LENGTH + 1);
  markNamesDirty(channel - 1);
  replyText(index, channelNames[channel - 1]);
}

void handlePessebeNameChange(const String &rawInput) {
  pessebeName = sanitizeText(rawInput, MAX_PESSEBE_NAME_LENGTH);
  markNamesDirty();
  replyText(68, pessebeName.c_str());
}

void handleDescriptionChange(const String &rawInput) {
  descripcio = sanitizeText(rawInput, MAX_DESCRIPTION_LENGTH);
  markNamesDirty();
  replyText(69, descripcio.c_str());
}

// Salt% que veu l'app v2 d'una transició, i el tipus. Una finestra buida és un
// salt, sigui quina sigui la corba desada.
void transicioPerAppV2(const Transicio &tr, int &tipus, int &salt) {
  const bool esSalt = tr.tipus == SALT || tr.inici == tr.fi;
  tipus = esSalt ? SALT : tr.tipus;
  salt = esSalt ? tr.fi : 0;
}

// V71 (app v2): consulta o assignació dels valors finals de les escenes 1-4 i
// de les 4 primeres transicions d'UN canal. Les escenes 5-8 no es toquen, ni
// l'inici i el final d'una transició si no se'n canvia la corba. La transició
// s'aplica a tot l'element del canal.
//   V71=N                                          -> consulta
//   V71=N|v1|v2|v3|v4|t1|s1|t2|s2|t3|s3|t4|s4|nom  -> assigna
// Resposta (en tots dos casos): "v1|v2|v3|v4|t1|s1|t2|s2|t3|s3|t4|s4|nom"
void handleChannelBulk(const String &rawInput) {
  const int firstPipe = rawInput.indexOf('|');
  const int channel = constrain(
      (firstPipe == -1 ? rawInput : rawInput.substring(0, firstPipe)).toInt(), 1, MAX_CANALS);
  // MAX_CANALS i no numeroCanals: amb un total que no és múltiple de 3, les
  // pantalles v2 poden editar 1 o 2 canals per sobre del total. Limitar-ho a
  // numeroCanals escriuria aquella edició a sobre de l'últim canal bo.
  const int i0 = channel - 1;

  if (firstPipe != -1) {
    String rest = rawInput.substring(firstPipe + 1);
    long fields[12];
    for (int i = 0; i < 12; i++) {
      const int p = rest.indexOf('|');
      if (p == -1) {
        fields[i] = rest.toInt();
        rest = "";
      } else {
        fields[i] = rest.substring(0, p).toInt();
        rest = rest.substring(p + 1);
      }
    }
    const String nom = sanitizeText(rest, MAX_CHANNEL_NAME_LENGTH);

    for (int s = 0; s < ESCENES_V2; s++) {
      const uint8_t valor = constrain(fields[s], 0, 255);
      posaFinals(&i0, &valor, 1, s);
    }
    for (int t = 0; t < ESCENES_V2; t++) {
      const int tipus = constrain(fields[4 + t * 2], 0, 3);
      const int salt = constrain(fields[4 + t * 2 + 1], 0, 100);
      int tipusVell, saltVell;
      transicioPerAppV2(transicions[i0][t], tipusVell, saltVell);
      if (tipus == tipusVell && (tipus != SALT || salt == saltVell)) continue;
      Transicio tr = TRANSICIO_DEFECTE;
      tr.tipus = tipus;
      if (tipus == SALT) tr.inici = tr.fi = salt;
      posaTransicio(i0, t, tr);
    }
    enviarCanalEscena(i0, EscenaActiva - 1);
    nom.toCharArray(channelNames[i0], MAX_CHANNEL_NAME_LENGTH + 1);
    markNamesDirty(i0);

    // Si el canal assignat és un dels 3 actualment seleccionats als
    // sliders (Canal_1/2/3), V[1-3] queda desactualitzat — i Escenes(), que
    // segueix corrent contínuament mentre V[50]==4 (aquesta pantalla hi és
    // mapejada), detectaria V[1] com "l'usuari ha mogut l'slider" i
    // sobreescriuria el valor que acabem d'importar amb l'antic. Mateix bug
    // (i mateixa solució) que ARDMX4.ino's handleChannelBulk() amb V63.
    RecuperarValorsCanals();
  }

  String reply = "";
  for (int s = 0; s < ESCENES_V2; s++) reply += String((int)valorFinal(i0, s)) + "|";
  for (int t = 0; t < ESCENES_V2; t++) {
    int tipus, salt;
    transicioPerAppV2(transicions[i0][t], tipus, salt);
    reply += String(tipus) + "|" + String(salt) + "|";
  }
  reply += channelNames[i0];
  replyText(71, reply.c_str());
}

// V79 (v3): assigna els valors FINALS de canals consecutius en una escena.
// Vegeu el mapa de V[] a la capçalera. Tot o res: si alguna dada no és bona,
// no es desa cap valor.
constexpr int MAX_VALORS_V79 = 16;

// Enter sense signe i sense res més; -1 si no ho és. String::toInt() tornaria
// 0 per a un text buit o dolent, i aquí un 0 apagaria un llum.
int llegirEnter(const String &text, int maxXifres = 3) {
  if (text.length() == 0 || (int)text.length() > maxXifres) return -1;
  int n = 0;
  for (unsigned int i = 0; i < text.length(); i++) {
    const char c = text.charAt(i);
    if (c < '0' || c > '9') return -1;
    n = n * 10 + (c - '0');
  }
  return n;
}

constexpr int MAX_CAMPS_XARXA = 20;

int separaCamps(const String &text, String *camps, int maxim) {
  int n = 0;
  int inici = 0;
  while (n < maxim) {
    const int p = text.indexOf('|', inici);
    camps[n++] = (p == -1) ? text.substring(inici) : text.substring(inici, p);
    if (p == -1) return n;
    inici = p + 1;
  }
  return -1;  // massa camps
}

void replyError(int index, const char *motiu) {
  const String text = String("ERROR|") + motiu;
  replyText(index, text.c_str());
}

void handleChannelValues(const String &rawInput) {
  String camps[2 + MAX_VALORS_V79];
  const int n = separaCamps(rawInput, camps, 2 + MAX_VALORS_V79);
  if (n < 3) {
    replyError(79, "camps");
    return;
  }
  const int quants = n - 2;
  const int canal = llegirEnter(camps[0]);
  if (canal < 1 || canal + quants - 1 > numeroCanals) {
    replyError(79, "canal");
    return;
  }
  const int escena = llegirEnter(camps[1]);
  if (escena < 1 || escena > MAX_ESCENES) {
    replyError(79, "escena");
    return;
  }
  int canals0[MAX_VALORS_V79];
  uint8_t finals[MAX_VALORS_V79];
  for (int k = 0; k < quants; k++) {
    const int valor = llegirEnter(camps[2 + k]);
    if (valor < 0 || valor > 255) {
      replyError(79, "valor");
      return;
    }
    canals0[k] = canal - 1 + k;
    finals[k] = valor;
  }

  posaFinals(canals0, finals, quants, escena - 1);
  mostraCanalsCanviats(canal - 1, quants, escena);

  String reply = String(canal) + "|" + String(escena);
  for (int k = 0; k < quants; k++) {
    reply += "|" + String((int)valorFinal(canals0[k], escena - 1));
  }
  replyText(79, reply.c_str());
}

// ---------------------------------------------------------------------------
// Xarxa de dispositius (v3): protocol
//
//   V80=?                             -> números dels dispositius, "1,2,5"
//   V80=n                             -> "n|adreça|canals|model|nom", o "n|0"
//   V80=n|adreça|canals|model|nom     -> crea o canvia el dispositiu n (1-32)
//   V80=n|0                           -> el treu, amb elements i valors
//   V81=n                             -> "n|1,2,3": elements del dispositiu n
//   V81=n|e                           -> "n|e|nom|R:1|G:2|B:3"
//   V81=n|e|nom|R:1|G:2|B:3           -> crea o canvia l'element e. El número
//                                        de cada atribut és el canal dins del
//                                        dispositiu, comptant des de l'1
//   V81=n|e|                          -> treu l'element
//   V82=n|e|escena                    -> "n|e|escena|R:255|G:0|B:40|I:128"
//   V82=n|e|escena|R:255|I:128        -> canvia aquests atributs. Si és
//                                        l'escena activa, es veu a l'instant
//
// Un element amb R, G i B però sense canal I té intensitat virtual: a V82, R,
// G, B i W són el color i I la intensitat, i per DMX surt color x I / 255. A
// V81 aquesta I no hi surt, perquè no té canal.
//
// Tot el que assigna respon igual que la consulta, amb el que ha quedat
// desat. Si alguna dada no és bona no es canvia res i respon "ERROR|motiu".
//
// Canviar l'adreça d'un dispositiu se n'emporta els elements, els noms, els
// valors i les transicions. Els events (V77) van per número de canal i no es
// mouen.
// ---------------------------------------------------------------------------
// Marca un tros sencer de canals com a pendent de desar.
void marcaCanalsPendents(int primer0, int quants) {
  if (quants < 1) return;
  for (int t = primer0 / CHANNEL_CHUNK_SIZE; t <= (primer0 + quants - 1) / CHANNEL_CHUNK_SIZE; t++) {
    valorsPendents |= 1UL << t;
    transicionsPendents |= 1UL << t;
    governPendent |= 1UL << t;
    namesChunkDirty[t] = true;
  }
  namesDirty = true;
  lastChangeMillis = millis();
}

// Fa visible un canvi de dades d'una escena (0 = de totes). Amb el cicle en
// marxa es refresca sempre: l'escena pot ser la que surt, encara que no sigui
// l'activa a l'app.
void mostraCanalsCanviats(int primer0, int quants, int escena) {
  const bool fixa = EstatSelector >= 3 && EstatSelector <= 6;
  if (escena == 0 || fixa || escena == EscenaActiva || cicleEnMarxa()) {
    for (int i = primer0; i < primer0 + quants; i++) enviarCanalEscena(i, EscenaActiva - 1);
  }
  // Refresca V[1-3]: si no, Escenes() hi veuria un slider mogut i tornaria a
  // posar el valor antic.
  RecuperarValorsCanals();
}

void buidaCanals(int primer0, int quants) {
  if (quants < 1) return;
  for (int i = primer0; i < primer0 + quants; i++) posaCanalPerDefecte(i);
  memset(&govern[primer0], 0, quants * sizeof(GovernCanal));
  memset(&channelNames[primer0], 0, quants * sizeof(channelNames[0]));
  marcaCanalsPendents(primer0, quants);
}

// Dona a l'element e la composició nova (canals 0-based). quants = 0 el treu.
// El que es veu no canvia: els canals conserven el valor final que tenien.
//   - La transició és la que ja tenia l'element; si és nou, la del seu primer
//     canal.
//   - Si passa a tenir intensitat virtual, els valors se separen en color i
//     intensitat. Si ja en tenia i els valors no canvien, es conserven els dos.
void defineixElement(int n, int e, const int *canals, const char *atributs, int quants, const String &nom) {
  acabaProva(n, e);
  CanalsElement vell;
  llegeixElement(n, e, vell);

  CanalsElement nou;
  nou.quants = quants;
  for (int k = 0; k < quants; k++) {  // ordenats per canal
    int p = k;
    while (p > 0 && nou.canals[p - 1] > canals[k]) {
      nou.canals[p] = nou.canals[p - 1];
      nou.atributs[p] = nou.atributs[p - 1];
      p--;
    }
    nou.canals[p] = canals[k];
    nou.atributs[p] = atributs[k];
  }
  nou.virt = teIntensitatVirtual(nou.atributs, quants);

  for (int k = 0; k < vell.quants; k++) memset(channelNames[vell.canals[k]], 0, sizeof(channelNames[0]));
  for (int k = 0; k < quants; k++) memset(channelNames[nou.canals[k]], 0, sizeof(channelNames[0]));
  if (quants > 0) nom.toCharArray(channelNames[nou.canals[0]], MAX_CHANNEL_NAME_LENGTH + 1);

  bool igual = vell.quants == quants;
  for (int k = 0; k < quants && igual; k++) {
    igual = vell.canals[k] == nou.canals[k] && vell.atributs[k] == nou.atributs[k];
  }
  if (igual) return;  // només ha canviat el nom

  // Color, intensitat i valor final que tenia cada atribut de color.
  static const char COLORS[] = {'R', 'G', 'B', 'W'};
  uint8_t colorVell[4][MAX_ESCENES] = {}, finalVell[4][MAX_ESCENES] = {}, intensitatVella[MAX_ESCENES] = {};
  bool teniaW = false;
  for (int k = 0; k < vell.quants && vell.virt; k++) {
    for (int c = 0; c < 4; c++) {
      if (vell.atributs[k] != COLORS[c]) continue;
      if (c == 3) teniaW = true;
      for (int s = 0; s < MAX_ESCENES; s++) {
        colorVell[c][s] = valorsCanal[vell.canals[k]].color[s];
        intensitatVella[s] = valorsCanal[vell.canals[k]].intensitat[s];
        finalVell[c][s] = valorFinal(vell.canals[k], s);
      }
    }
  }
  Transicio tr[MAX_ESCENES];
  const int origen = vell.quants > 0 ? vell.canals[0] : nou.canals[0];
  memcpy(tr, transicions[origen], sizeof(tr));

  // Tots els canals tocats passen a tenir el seu valor final i prou.
  for (int k = 0; k < vell.quants + quants; k++) {
    const int i = k < vell.quants ? vell.canals[k] : nou.canals[k - vell.quants];
    memset(&govern[i], 0, sizeof(GovernCanal));
    for (int s = 0; s < MAX_ESCENES; s++) {
      valorsCanal[i].color[s] = valorFinal(i, s);
      valorsCanal[i].intensitat[s] = 255;
    }
  }
  for (int k = 0; k < quants; k++) {
    GovernCanal &g = govern[nou.canals[k]];
    g.dispositiu = n;
    g.element = e;
    g.atribut = nou.atributs[k];
    memcpy(transicions[nou.canals[k]], tr, sizeof(tr));
  }
  if (!nou.virt) return;

  for (int s = 0; s < MAX_ESCENES; s++) {
    uint8_t finals[MAX_ATRIBUTS];
    bool mateixos = vell.virt;
    for (int k = 0; k < quants; k++) {
      finals[k] = valorFinal(nou.canals[k], s);
      for (int c = 0; c < 4; c++) {
        if (nou.atributs[k] != COLORS[c]) continue;
        if (finals[k] != finalVell[c][s]) mateixos = false;
        // Color que quedarà si tot és negre: el que hi havia, o blanc.
        uint8_t color = c == 3 ? 0 : 255;
        if (vell.virt && (c != 3 || teniaW)) color = colorVell[c][s];
        valorsCanal[nou.canals[k]].color[s] = color;
        valorsCanal[nou.canals[k]].intensitat[s] = intensitatVella[s];
      }
    }
    if (!mateixos) separaColor(nou, finals, s);
  }
}

// En escurçar un dispositiu, treu dels elements els canals que es perden.
void retallaElements(int n, int primerPerdut0) {
  for (int e = 1; e <= 255; e++) {
    CanalsElement el;
    if (!llegeixElement(n, e, el)) continue;
    int queden = 0;
    while (queden < el.quants && el.canals[queden] < primerPerdut0) queden++;
    if (queden == el.quants) continue;
    const String nom = channelNames[el.canals[0]];
    defineixElement(n, e, el.canals, el.atributs, queden, nom);
  }
}

int ultimCanalXarxa() {
  int ultim = 0;
  for (int d = 0; d < MAX_DISPOSITIUS; d++) {
    if (dispositius[d].adreca > 0) {
      ultim = max(ultim, (int)dispositius[d].adreca + (int)dispositius[d].canals - 1);
    }
  }
  return ultim;
}

void responDispositiu(int n) {
  const Dispositiu &d = dispositius[n - 1];
  String reply = String(n) + "|" + String((int)d.adreca);
  if (d.adreca > 0) {
    reply += "|" + String((int)d.canals) + "|" + String(d.model) + "|" + String(d.nom);
  }
  replyText(80, reply.c_str());
}

void responLlistaDispositius() {
  String reply = "";
  for (int d = 0; d < MAX_DISPOSITIUS; d++) {
    if (dispositius[d].adreca == 0) continue;
    if (reply.length() > 0) reply += ",";
    reply += String(d + 1);
  }
  replyText(80, reply.c_str());
}

void handleDispositiu(const String &rawInput) {
  String camps[MAX_CAMPS_XARXA];
  const int quants = separaCamps(rawInput, camps, MAX_CAMPS_XARXA);
  const int n = quants > 0 ? llegirEnter(camps[0]) : -1;
  if (n < 1 || n > MAX_DISPOSITIUS) {
    replyError(80, "dispositiu");
    return;
  }
  if (quants == 1) {
    responDispositiu(n);
    return;
  }

  Dispositiu &d = dispositius[n - 1];
  const int adreca = llegirEnter(camps[1]);

  if (quants == 2 && adreca == 0) {
    if (d.adreca > 0) {
      acabaProva(n);
      const int primer0 = d.adreca - 1;
      const int canals = d.canals;
      buidaCanals(primer0, canals);
      memset(&d, 0, sizeof(d));
      dispositiusPendents |= 1UL << (n - 1);
      mostraCanalsCanviats(primer0, canals, 0);
    }
    responDispositiu(n);
    return;
  }

  const int canals = quants == 5 ? llegirEnter(camps[2]) : -1;
  if (adreca < 1 || canals < 1 || adreca + canals - 1 > MAX_CANALS) {
    replyError(80, "canals");
    return;
  }
  for (int o = 0; o < MAX_DISPOSITIUS; o++) {
    const Dispositiu &x = dispositius[o];
    if (o == n - 1 || x.adreca == 0) continue;
    if (adreca <= x.adreca + x.canals - 1 && x.adreca <= adreca + canals - 1) {
      const String motiu = "trepitja|" + String(o + 1);
      replyError(80, motiu.c_str());
      return;
    }
  }

  acabaProva(n);
  if (d.adreca > 0) {
    const int vell0 = d.adreca - 1;
    const int nou0 = adreca - 1;
    const int comuns = min((int)d.canals, canals);
    if (canals < d.canals) {
      retallaElements(n, vell0 + canals);
      marcaCanalsPendents(vell0, canals);
      buidaCanals(vell0 + canals, d.canals - canals);
      mostraCanalsCanviats(vell0 + canals, d.canals - canals, 0);
    }
    if (nou0 != vell0) {
      // memmove: els dos blocs es poden trepitjar (moure un sol canal).
      memmove(&valorsCanal[nou0], &valorsCanal[vell0], comuns * sizeof(ValorsCanal));
      memmove(&transicions[nou0], &transicions[vell0], comuns * sizeof(transicions[0]));
      memmove(&govern[nou0], &govern[vell0], comuns * sizeof(GovernCanal));
      memmove(&channelNames[nou0], &channelNames[vell0], comuns * sizeof(channelNames[0]));
      marcaCanalsPendents(nou0, comuns);
      // El que queda enrere i no és del bloc nou, es buida.
      for (int i = vell0; i < vell0 + comuns; i++) {
        if (i < nou0 || i >= nou0 + comuns) buidaCanals(i, 1);
      }
      mostraCanalsCanviats(vell0, comuns, 0);
    }
  }

  d.adreca = adreca;
  d.canals = canals;
  memset(d.model, 0, sizeof(d.model));
  memset(d.nom, 0, sizeof(d.nom));
  sanitizeText(camps[3], MAX_MODEL).toCharArray(d.model, sizeof(d.model));
  sanitizeText(camps[4], MAX_NOM_DISPOSITIU).toCharArray(d.nom, sizeof(d.nom));
  dispositiusPendents |= 1UL << (n - 1);
  lastChangeMillis = millis();

  // Els canals que s'envien han d'arribar fins a l'últim dispositiu. Es toca
  // també V[40]: si no, ConfiguracioParametres() ho desfaria.
  if (ultimCanalXarxa() > numeroCanals) {
    numeroCanals = Parametres.NumeroCanals = ultimCanalXarxa();
    V[40] = numeroCanals;
    markParamsDirty();
  }
  mostraCanalsCanviats(adreca - 1, canals, 0);
  responDispositiu(n);
}

// Primer canal (0-based) de l'element, o -1 si no existeix.
int primerCanalElement(int n, int e) {
  const Dispositiu &d = dispositius[n - 1];
  for (int i = d.adreca - 1; i < d.adreca - 1 + d.canals; i++) {
    if (govern[i].dispositiu == n && govern[i].element == e) return i;
  }
  return -1;
}

void responElement(int n, int e) {
  const Dispositiu &d = dispositius[n - 1];
  const int primer = primerCanalElement(n, e);
  String reply = String(n) + "|" + String(e) + "|";
  if (primer >= 0) {
    reply += channelNames[primer];
    for (int i = primer; i < d.adreca - 1 + d.canals; i++) {
      if (govern[i].dispositiu != n || govern[i].element != e) continue;
      reply += "|";
      reply += govern[i].atribut;
      reply += ":" + String(i - (d.adreca - 1) + 1);
    }
  }
  replyText(81, reply.c_str());
}

bool atributConegut(char c) {
  return c == 'I' || c == 'R' || c == 'G' || c == 'B' || c == 'W' || c == 'E' || c == 'X';
}

// "R:12" -> atribut 'R', numero 12. false si no té aquesta forma.
bool llegirAtribut(const String &text, char &atribut, int &numero) {
  if (text.length() < 3 || text.charAt(1) != ':') return false;
  atribut = text.charAt(0);
  numero = llegirEnter(text.substring(2));
  return atributConegut(atribut) && numero >= 0;
}

void handleElement(const String &rawInput) {
  String camps[MAX_CAMPS_XARXA];
  const int quants = separaCamps(rawInput, camps, MAX_CAMPS_XARXA);
  const int n = quants > 0 ? llegirEnter(camps[0]) : -1;
  if (n < 1 || n > MAX_DISPOSITIUS || dispositius[n - 1].adreca == 0) {
    replyError(81, "dispositiu");
    return;
  }
  const Dispositiu &d = dispositius[n - 1];
  const int base0 = d.adreca - 1;

  if (quants == 1) {
    String reply = String(n) + "|";
    bool primer = true;
    for (int e = 1; e <= 255; e++) {
      if (primerCanalElement(n, e) < 0) continue;
      if (!primer) reply += ",";
      reply += String(e);
      primer = false;
    }
    replyText(81, reply.c_str());
    return;
  }

  const int e = llegirEnter(camps[1]);
  if (e < 1 || e > 255) {
    replyError(81, "element");
    return;
  }
  if (quants == 2) {
    responElement(n, e);
    return;
  }

  // Es comprova tot abans de tocar res.
  const int quantsAtributs = quants - 3;
  char atributs[MAX_CAMPS_XARXA];
  int canals[MAX_CAMPS_XARXA];
  for (int k = 0; k < quantsAtributs; k++) {
    if (!llegirAtribut(camps[3 + k], atributs[k], canals[k])) {
      replyError(81, "atribut");
      return;
    }
    if (canals[k] < 1 || canals[k] > d.canals) {
      replyError(81, "canal");
      return;
    }
    for (int j = 0; j < k; j++) {
      if (canals[j] == canals[k] || (atributs[j] == atributs[k] && atributs[k] != 'X')) {
        replyError(81, "repetit");
        return;
      }
    }
    const GovernCanal &g = govern[base0 + canals[k] - 1];
    if (g.dispositiu != 0 && g.element != e) {
      const String motiu = "ocupat|" + String((int)g.element);
      replyError(81, motiu.c_str());
      return;
    }
  }

  int canals0[MAX_CAMPS_XARXA];
  for (int k = 0; k < quantsAtributs; k++) canals0[k] = base0 + canals[k] - 1;
  defineixElement(n, e, canals0, atributs, quantsAtributs, sanitizeText(camps[2], MAX_CHANNEL_NAME_LENGTH));
  marcaCanalsPendents(base0, d.canals);
  responElement(n, e);
}

// Error respost i false si el dispositiu o l'element no existeixen.
bool comprovaElement(int index, int n, int e, CanalsElement &el) {
  if (n < 1 || n > MAX_DISPOSITIUS || dispositius[n - 1].adreca == 0) {
    replyError(index, "dispositiu");
    return false;
  }
  if (e < 1 || e > 255 || !llegeixElement(n, e, el)) {
    replyError(index, "element");
    return false;
  }
  return true;
}

void handleEstatElement(const String &rawInput) {
  String camps[MAX_CAMPS_XARXA];
  const int quants = separaCamps(rawInput, camps, MAX_CAMPS_XARXA);
  const int n = quants >= 3 ? llegirEnter(camps[0]) : -1;
  const int e = quants >= 3 ? llegirEnter(camps[1]) : -1;
  const int escena = quants >= 3 ? llegirEnter(camps[2]) : -1;
  CanalsElement el;
  if (!comprovaElement(82, n, e, el)) return;
  if (escena < 1 || escena > MAX_ESCENES) {
    replyError(82, "escena");
    return;
  }
  const int s = escena - 1;

  // Es comprova tot abans de tocar res.
  constexpr int INTENSITAT_VIRTUAL = -1;
  int canal0[MAX_CAMPS_XARXA];
  int valors[MAX_CAMPS_XARXA];
  for (int k = 3; k < quants; k++) {
    char atribut;
    bool trobat = false;
    if (llegirAtribut(camps[k], atribut, valors[k]) && valors[k] <= 255) {
      if (el.virt && atribut == 'I') {
        canal0[k] = INTENSITAT_VIRTUAL;
        trobat = true;
      }
      for (int j = 0; j < el.quants && !trobat; j++) {
        if (el.atributs[j] != atribut) continue;
        canal0[k] = el.canals[j];
        trobat = true;
      }
    }
    if (!trobat) {
      replyError(82, "atribut");
      return;
    }
  }
  for (int k = 3; k < quants; k++) {
    if (canal0[k] != INTENSITAT_VIRTUAL) {
      valorsCanal[canal0[k]].color[s] = valors[k];
      marcaValors(canal0[k]);
      continue;
    }
    for (int j = 0; j < el.quants; j++) {
      if (!esDeColor(el.atributs[j])) continue;
      valorsCanal[el.canals[j]].intensitat[s] = valors[k];
      marcaValors(el.canals[j]);
    }
  }
  if (quants > 3) {
    for (int j = 0; j < el.quants; j++) mostraCanalsCanviats(el.canals[j], 1, escena);
  }

  String reply = String(n) + "|" + String(e) + "|" + String(escena);
  int intensitat = 0;
  for (int j = 0; j < el.quants; j++) {
    reply += "|";
    reply += el.atributs[j];
    reply += ":" + String((int)valorsCanal[el.canals[j]].color[s]);
    if (esDeColor(el.atributs[j])) intensitat = valorsCanal[el.canals[j]].intensitat[s];
  }
  if (el.virt) reply += "|I:" + String(intensitat);
  replyText(82, reply.c_str());
}

// ---------------------------------------------------------------------------
// Transicions i escenes (v3): protocol
//
//   V83=n|e|t                      -> "n|e|t|corba|inici|final"
//   V83=n|e|t|corba|inici|final    -> canvia la transició t (1-8: de l'escena t
//                                     a la següent) de tot l'element. Corba:
//                                     0 lineal, 1 salt (inici = final),
//                                     2 lent al principi, 3 lent al final
//   V84=?                          -> "0|nombre|màxim" d'escenes
//   V84=0|nombre                   -> canvia el nombre. No toca les durades ni
//                                     cap escena. Si n'hi ha menys, el cicle
//                                     continua; si n'hi ha més, s'atura (o
//                                     torna a començar, en Automàtic)
//   V84=escena                     -> "escena|nom|durada|transició"
//   V84=escena|nom|durada|transició-> canvia. Dècimes de segon, mínim 1; el
//                                     cicle no pot passar de 70 minuts
//   V85=escena                     -> atura el cicle i ensenya l'escena. Passa
//                                     al mode 7 sense desar-ho: en engegar, es
//                                     torna al mode que hi havia
//
// Errors com a V80-V82: "ERROR|motiu", i no es canvia res.
// ---------------------------------------------------------------------------
void handleTransicio(const String &rawInput) {
  String camps[MAX_CAMPS_XARXA];
  const int quants = separaCamps(rawInput, camps, MAX_CAMPS_XARXA);
  if (quants != 3 && quants != 6) {
    replyError(83, "camps");
    return;
  }
  const int n = llegirEnter(camps[0]);
  const int e = llegirEnter(camps[1]);
  const int t = llegirEnter(camps[2]);
  CanalsElement el;
  if (!comprovaElement(83, n, e, el)) return;
  if (t < 1 || t > MAX_ESCENES) {
    replyError(83, "transicio");
    return;
  }

  if (quants == 6) {
    const int corba = llegirEnter(camps[3]);
    const int inici = llegirEnter(camps[4]);
    const int fi = llegirEnter(camps[5]);
    if (corba < LINEAL || corba > EASE_OUT) {
      replyError(83, "corba");
      return;
    }
    if (inici < 0 || fi > 100 || inici > fi || (corba == SALT && inici != fi)) {
      replyError(83, "percentatge");
      return;
    }
    Transicio tr;
    tr.tipus = corba;
    tr.inici = inici;
    tr.fi = fi;
    posaTransicio(el.canals[0], t - 1, tr);
    if (cicleEnMarxa()) {
      for (int k = 0; k < el.quants; k++) recalcularCanalNormal(el.canals[k]);
    }
  }

  const Transicio &tr = transicions[el.canals[0]][t - 1];
  const String reply = String(n) + "|" + String(e) + "|" + String(t) + "|" + String((int)tr.tipus) +
                       "|" + String((int)tr.inici) + "|" + String((int)tr.fi);
  replyText(83, reply.c_str());
}

// Després de canviar durades: si la fase actual ja ha passat del temps nou,
// s'acaba ara. Sense això, el temps que sobra es menjaria les següents.
void faseEscurcada() {
  if (!cicleEnMarxa() || tempsActualEstat <= duradaFaseUs(EstatActual)) return;
  tempsActualEstat = duradaFaseUs(EstatActual);
  iniciFase = (EstatPlay == "Pausa" ? pausaCicleInici : (uint64_t)esp_timer_get_time()) - tempsActualEstat;
}

void responNombreEscenes() {
  const String reply = "0|" + String(NumeroEscenes) + "|" + String(MAX_ESCENES);
  replyText(84, reply.c_str());
}

void handleEscena(const String &rawInput) {
  String camps[MAX_CAMPS_XARXA];
  const int quants = separaCamps(rawInput, camps, MAX_CAMPS_XARXA);
  const int escena = quants > 0 ? llegirEnter(camps[0]) : -1;
  if (escena < 0 || escena > MAX_ESCENES) {
    replyError(84, "escena");
    return;
  }

  if (escena == 0) {
    if (quants > 2) {
      replyError(84, "camps");
      return;
    }
    if (quants == 2) {
      const int nombre = llegirEnter(camps[1]);
      if (nombre < 1 || nombre > MAX_ESCENES) {
        replyError(84, "nombre");
        return;
      }
      if (!canviaNombreEscenes(nombre, true)) {
        replyError(84, "cicle");
        return;
      }
    }
    responNombreEscenes();
    return;
  }

  const int fase = (escena - 1) * 2;
  if (quants != 1) {
    if (quants != 4) {
      replyError(84, "camps");
      return;
    }
    const int durada = llegirEnter(camps[2], 5);
    const int transicio = llegirEnter(camps[3], 5);
    if (durada < 1 || transicio < 1 || durada > 65535 || transicio > 65535) {
      replyError(84, "durada");
      return;
    }
    // Una escena inactiva no compta per al cicle, però ha de cabre-hi.
    const uint32_t altres = escena <= NumeroEscenes
        ? duradaCicleDs(NumeroEscenes) - Parametres.durades[fase] - Parametres.durades[fase + 1]
        : 0;
    const uint32_t total = altres + durada + transicio;
    if (escena <= NumeroEscenes ? cicleMassaLlarg(total) : total > MAX_CICLE_DS) {
      replyError(84, "cicle");
      return;
    }
    Parametres.durades[fase] = durada;
    Parametres.durades[fase + 1] = transicio;
    faseEscurcada();
    markParamsDirty();
    memset(nomsEscena[escena - 1], 0, sizeof(nomsEscena[0]));
    sanitizeText(camps[1], MAX_NOM_ESCENA).toCharArray(nomsEscena[escena - 1], MAX_NOM_ESCENA + 1);
    nomsEscenaDirty = true;
    mostraTemps();
  }

  const String reply = String(escena) + "|" + String(nomsEscena[escena - 1]) + "|" +
                       String((int)Parametres.durades[fase]) + "|" +
                       String((int)Parametres.durades[fase + 1]);
  replyText(84, reply.c_str());
}

void handleMostraEscena(const String &rawInput) {
  const int escena = llegirEnter(rawInput);
  if (escena < 1 || escena > NumeroEscenes) {
    replyError(85, "escena");
    return;
  }
  // V[11] i EstatSelector alhora, i Parametres.EstatSelector no: si no, loop()
  // hi veuria un canvi de mode i el desaria.
  V[11] = EstatSelector = 7;
  editantEscena = true;
  modeTriat = false;
  PararReproduccio();
  V[35] = 0;
  V[9] = EscenaActiva = escena;
  aplicarSelector((escena - 1) * 2);
  RecuperarValorsCanals();
  replyText(85, String(escena).c_str());
}

// ---------------------------------------------------------------------------
// Què fa el pessebre i cicle (v3.2): protocol
//
//   V88=?               -> "estat|fase|temps_fase|temps_cicle|total|final|
//                          escena_fixa|configurant", amb els temps en dècimes
//       estat       = 0 aturat (o ensenyant una escena), 1 cicle engegat, 2 en
//                     pausa, 3 esperant el polsador
//       fase        = 1 escena 1, 2 transició de l'1 a la 2, 3 escena 2... 0 si
//                     el cicle no està en marxa
//       final       = el que hi ha desat: 1 cicle automàtic, 2 cicle amb
//                     polsador, 3 escena fixa, 0 no triat
//       escena_fixa = l'escena, si el final és 3; si no, 0
//       configurant = l'escena que es configura (V85), o 0
//   V88=final|1         -> cicle automàtic
//   V88=final|2         -> cicle amb polsador
//   V88=final|3|escena  -> escena fixa: atura el cicle i l'ensenya
//                          Es desa, i és el que fa en donar corrent. L'1 i el 2
//                          no engeguen ni aturen res
//   V88=1               -> engega des del principi, o continua si és en pausa.
//                          Amb una escena fixa és una prova: no desa res. Si no
//                          hi havia res triat, desa "cicle automàtic"
//   V88=2               -> pausa
//   V88=0               -> atura el cicle: escena fixa si n'hi ha, si no la 1.
//                          Amb el final 2, el polsador queda a punt
//   V88=desat           -> surt de configurar i fa el que hi ha desat. Si l'app
//                          es desconnecta mentre es configura i passen 5 minuts
//                          sense que ningú es connecti, es fa sol
//
// Tots responen l'estat que ha quedat; repetir-ne un no canvia res. Amb una
// sola escena no hi ha cicle: "ERROR|escenes".
// ---------------------------------------------------------------------------
void responCicle() {
  const bool girant = cicleGirant();
  const int estat = girant ? (EstatPlay == "Pausa" ? 2 : 1) : EstatSelector == 2 ? 3 : 0;
  uint32_t fase = 0, cicle = 0;
  if (girant) {
    fase = min(tempsActualEstat, duradaFaseUs(EstatActual)) / 100000ULL;
    cicle = fase;
    for (int f = 0; f < EstatActual; f++) cicle += Parametres.durades[f];
  }
  const String reply = String(estat) + "|" + String(girant ? EstatActual + 1 : 0) + "|" +
                       String((int)fase) + "|" + String((int)cicle) + "|" +
                       String((int)duradaCicleDs(NumeroEscenes)) + "|" + String(finalDesat()) + "|" +
                       String(escenaFixa()) + "|" + String(editantEscena ? EscenaActiva : 0);
  replyText(88, reply.c_str());
}

void engegaCicle() {
  if (cicleGirant()) {
    if (EstatPlay != "Pausa") return;
    V[13] = 0;
    ContinuarReproduccio();
    return;
  }
  if (finalDesat() == 0) desaMode(1);
  posaModeAra(finalDesat() == 2 ? 2 : 1);
  V[12] = V[13] = 0;
  V[35] = 0;
  EstatPlay = "Play";
  cicloEnCurso = EstatSelector == 2;
  NouCicle();
}

void pausaCicle() {
  if (!cicleGirant() || EstatPlay == "Pausa") return;
  if (EstatSelector == 7) V[13] = 1;  // engegat des de les pantalles v2
  PausarReproduccio();
}

void aturaCicle() {
  if (!cicleGirant()) return;
  PararReproduccio();
  if (finalDesat() == 3) mostraEscenaFixa();
  else mostraEscena1(finalDesat() == 2 ? 2 : 7);
}

void triaCicle(int mode) {
  const int abans = finalDesat();
  desaMode(mode);
  if (cicleGirant()) {
    if (EstatSelector == mode) return;
    posaModeAra(mode);
    cicloEnCurso = mode == 2;
    V[12] = V[13] = 0;  // ja no el porten les pantalles v2
  } else if (abans != mode && !editantEscena) {
    mostraEscena1(mode == 2 ? 2 : 7);
  }
}

void triaEscenaFixa(int escena) {
  if (escenaFixa() == escena && !cicleGirant() && !editantEscena) return;
  desaMode(modeEscenaFixa(escena));
  if (cicleGirant()) PararReproduccio();
  mostraEscenaFixa();
}

void fesElDesat() {
  const int que = finalDesat();
  if (!editantEscena) {
    if (que == 1 || que == 2 ? cicleGirant() || EstatSelector == 2 : !cicleGirant()) {
      if (EstatPlay == "Pausa") engegaCicle();
      return;
    }
    if (cicleGirant()) PararReproduccio();
  }
  if (que == 3) mostraEscenaFixa();
  else if (que == 1 && NumeroEscenes > 1) engegaCicle();
  else mostraEscena1(que == 1 ? 3 : que == 2 ? 2 : 7);
}

// Mentre es configura una escena, el pessebre està parat: si ningú torna, que
// no s'hi quedi.
constexpr uint32_t CONFIGURACIO_ABANDONADA_MS = 5 * 60 * 1000UL;

void vigilaConfiguracio() {
  static uint32_t darrerAmbApp = 0;
  if (!editantEscena || bleClientConnected) {
    darrerAmbApp = millis();
  } else if (millis() - darrerAmbApp >= CONFIGURACIO_ABANDONADA_MS) {
    Serial.println(F("Configuració abandonada: es torna al que hi ha desat."));
    fesElDesat();
  }
}

void handleCicle(const String &rawInput) {
  if (rawInput == "0") {
    aturaCicle();
  } else if (rawInput == "2") {
    pausaCicle();
  } else if (rawInput == "desat") {
    fesElDesat();
  } else if (rawInput == "1" || rawInput == "final|1" || rawInput == "final|2") {
    if (NumeroEscenes < 2) {
      replyError(88, "escenes");
      return;
    }
    if (rawInput == "1") engegaCicle();
    else triaCicle(rawInput == "final|1" ? 1 : 2);
  } else if (rawInput.startsWith("final|3|")) {
    const int escena = llegirEnter(rawInput.substring(8));
    if (escena < 1 || escena > NumeroEscenes) {
      replyError(88, "escena");
      return;
    }
    triaEscenaFixa(escena);
  } else {
    replyError(88, "ordre");
    return;
  }
  responCicle();
}

// ---------------------------------------------------------------------------
// Prova d'un element i lectura d'una escena (v3.1): protocol
//
//   V87=n|e      -> "n|e|30": l'element fa pampallugues 30 dècimes de segon.
//                   Una prova nova acaba la que hi hagués. No s'ha de fer servir
//                   en relés, motors ni màquines de fum.
//   V87=0        -> "0": acaba la prova
//   V89=s|n|des  -> "s|n|des|segueix|llargada|element|element...": l'escena s
//                   dels elements del dispositiu n que van després del número
//                   des (0 = des del primer).
//                   segueix  = l'últim element del tros si en falten, o 0
//                   llargada = bytes de la part dels elements: si es perd un
//                              paquet pel camí, no quadra
//                   element  = "e:valors:corba,inici,final", amb els valors
//                              desats (no els que surten pel DMX) en l'ordre de
//                              V81 i la intensitat virtual al final
//
// Cada tros cap en un paquet BLE, i l'app els demana d'un en un: sendFrame() no
// s'assabenta dels paquets que es perden si se n'envien molts de seguits.
// ---------------------------------------------------------------------------
void handleProva(const String &rawInput) {
  if (rawInput == "0") {
    provaDispositiu = 0;
    replyText(87, "0");
    return;
  }
  String camps[MAX_CAMPS_XARXA];
  if (separaCamps(rawInput, camps, MAX_CAMPS_XARXA) != 2) {
    replyError(87, "camps");
    return;
  }
  const int n = llegirEnter(camps[0]);
  const int e = llegirEnter(camps[1]);
  CanalsElement el;
  if (!comprovaElement(87, n, e, el)) return;

  bool res = true;
  for (int k = 0; k < el.quants; k++) {
    if (el.atributs[k] != 'E' && el.atributs[k] != 'X') res = false;
  }
  if (res) {
    replyError(87, "atribut");
    return;
  }
  provaCanals = el;
  provaDispositiu = n;
  provaElement = e;
  provaPrimerEnces = llumQueEsVeu(el) < PROVA_MOLT_ENCES;
  provaInici = millis();
  const String reply = String(n) + "|" + String(e) + "|" + String((int)(DURADA_PROVA_MS / 100));
  replyText(87, reply.c_str());
}

// El número d'element més petit del dispositiu n que passa de des, o 0.
int seguentElement(int n, int des) {
  const Dispositiu &d = dispositius[n - 1];
  int trobat = 0;
  for (int i = d.adreca - 1; i < d.adreca - 1 + d.canals; i++) {
    const int e = govern[i].element;
    if (govern[i].dispositiu == n && e > des && (trobat == 0 || e < trobat)) trobat = e;
  }
  return trobat;
}

void handleTrosEscena(const String &rawInput) {
  constexpr int MAX_TROS = 240;     // trama sencera; amb MTU 247 hi caben 244
  constexpr int MAX_CAPCALERA = 23;  // "!V89=8|32|255|255|217|" i "$"
  String camps[MAX_CAMPS_XARXA];
  const int quants = separaCamps(rawInput, camps, MAX_CAMPS_XARXA);
  const int escena = quants == 3 ? llegirEnter(camps[0]) : -1;
  const int n = quants == 3 ? llegirEnter(camps[1]) : -1;
  const int des = quants == 3 ? llegirEnter(camps[2]) : -1;
  if (quants != 3 || des < 0 || des > 255) {
    replyError(89, "camps");
    return;
  }
  if (escena < 1 || escena > MAX_ESCENES) {
    replyError(89, "escena");
    return;
  }
  if (n < 1 || n > MAX_DISPOSITIUS || dispositius[n - 1].adreca == 0) {
    replyError(89, "dispositiu");
    return;
  }
  const int s = escena - 1;

  String elements = "";
  int ultim = des, segueix = 0;
  for (int e = seguentElement(n, des); e > 0; e = seguentElement(n, e)) {
    CanalsElement el;
    llegeixElement(n, e, el);
    String text = String(e) + ":";
    int intensitat = 0;
    for (int j = 0; j < el.quants; j++) {
      const ValorsCanal &c = valorsCanal[el.canals[j]];
      if (j > 0) text += ",";
      text += String((int)c.color[s]);
      if (esDeColor(el.atributs[j])) intensitat = c.intensitat[s];
    }
    if (el.virt) text += "," + String(intensitat);
    const Transicio &tr = transicions[el.canals[0]][s];
    text += ":" + String((int)tr.tipus) + "," + String((int)tr.inici) + "," + String((int)tr.fi);

    const int separador = elements.length() > 0 ? 1 : 0;
    if ((int)(elements.length() + separador + text.length()) > MAX_TROS - MAX_CAPCALERA) {
      segueix = ultim;
      break;
    }
    if (separador) elements += "|";
    elements += text;
    ultim = e;
  }

  const String reply = String(escena) + "|" + String(n) + "|" + String(des) + "|" + String(segueix) +
                       "|" + String((int)elements.length()) + "|" + elements;
  replyText(89, reply.c_str());
}

// V77: consulta o assignació massiva d'UN event explícit (0-9), mateix
// patró que V71.
//   V77=N                                  -> consulta
//   V77=N|moment|durada|pista|canal|valor  -> assigna
// Resposta (en tots dos casos): "moment|durada|pista|canal|valor"
void handleEventBulk(const String &rawInput) {
  const int firstPipe = rawInput.indexOf('|');
  const int idx = constrain(
      (firstPipe == -1 ? rawInput : rawInput.substring(0, firstPipe)).toInt(), 0, MAX_EVENTS - 1);

  if (firstPipe != -1) {
    String rest = rawInput.substring(firstPipe + 1);
    long fields[5];
    for (int i = 0; i < 5; i++) {
      const int p = rest.indexOf('|');
      if (p == -1) {
        fields[i] = rest.toInt();
        rest = "";
      } else {
        fields[i] = rest.substring(0, p).toInt();
        rest = rest.substring(p + 1);
      }
    }

    // Si aquest event ja estava disparat/actiu amb la definició anterior
    // (canal forçat o so en curs), s'allibera abans d'assignar-li els nous
    // paràmetres — evita deixar un canal penjat amb un valor forçat d'un
    // event que ja no existeix (p.ex. si l'usuari l'edita mentre el cicle
    // és actiu).
    if (eventActiu[idx]) revertirEvent(idx);
    eventDisparat[idx] = false;

    EventData &ev = events[idx];
    ev.momentS = (uint16_t)constrain(fields[0], 0, 65535);
    ev.duradaS = (uint16_t)constrain(fields[1], 0, 65535);
    ev.pistaSo = (uint8_t)constrain(fields[2], 0, 255);
    ev.canal = (uint16_t)constrain(fields[3], 0, MAX_CANALS);
    ev.valor = (uint8_t)constrain(fields[4], 0, 255);

    // Com a mínim un dels dos (so/canal) — un event sense cap dels dos no
    // té sentit i es descarta (validació mínima al firmware; l'app ja ho
    // valida abans d'enviar-lo).
    if (ev.pistaSo == 0 && ev.canal == 0) {
      ev.momentS = 0;
      ev.duradaS = 0;
      ev.valor = 0;
    }

    markEventsDirty();
  }

  const EventData &ev = events[idx];
  String reply = String(ev.momentS) + "|" + String(ev.duradaS) + "|" +
                 String(ev.pistaSo) + "|" + String(ev.canal) + "|" + String(ev.valor);
  replyText(77, reply.c_str());
}

void handleWrite(int index, float value) {
  if (index < 0 || index >= V_SIZE) return;
  // L'app v2 pot triar el que ja s'està fent sense que sigui el que hi ha desat
  // (p. ex. provant el cicle amb una escena fixa): també ho ha de desar.
  if (index == 11) {
    modeTriat = (int)value == EstatSelector &&
                (Parametres.EstatSelector != EstatSelector || editantEscena);
  }
  V[index] = value;
}

void handleRequest(int index) {
  if (index >= 0 && index < V_SIZE) {
    replyNumber(index, V[index]);
    return;
  }
  switch (index) {
    case 62:
      replyText(62, FIRMWARE_VERSION_TEXT);
      break;
    case 63:
      replyText(63, btDeviceName.c_str());
      break;
    case 64:
      replyText(64, buildIdentifyJson().c_str());
      break;
    case 65:
    case 66:
    case 67: {
      const int slot = index - 65;
      const int channel = (slot == 0) ? Canal_1 : (slot == 1) ? Canal_2 : Canal_3;
      replyText(index, channelNames[channel - 1]);
      break;
    }
    case 80:
      responLlistaDispositius();
      break;
    case 84:
      responNombreEscenes();
      break;
    case 88:
      responCicle();
      break;
    case 68:
      replyText(68, pessebeName.c_str());
      break;
    case 69:
      replyText(69, descripcio.c_str());
      break;
    case 76:
      // Índex separat del 74 (que és l'ACK "OK"/"ERROR" d'activar el PIN) a
      // propòsit: si es reutilitzés el 74, l'app rebria l'ACK de la
      // desada com si fos el valor del PIN. Només es pot arribar aquí ja
      // autenticat (o sense PIN) — vegeu el "gated" a processFrame() —
      // així que ensenyar-lo no exposa res que qui pregunta no hagi pogut
      // demostrar ja que sap.
      replyText(76, storedPin.c_str());
      break;
    default:
      break;
  }
}

void processFrame(const String &body) {
  if (body.length() < 2 || body[0] != 'V') return;
  const int eq = body.indexOf('=');
  if (eq < 2) return;

  const int index = body.substring(1, eq).toInt();
  const String rhs = body.substring(eq + 1);

  // Mentre calgui PIN i encara no s'hagi enviat el correcte, només es
  // processen V64 (identificació — cal per saber que fa falta PIN), V73
  // (verificar-lo) i V75 (restablir-lo) — tota la resta es descarta en
  // silenci, tant lectures (més avall) com escriptures.
  const bool gated = storedPin.length() > 0 && !pinAuthenticated;
  if (gated && index != 64 && index != 73 && index != 75) return;

  if (rhs == "?") {
    handleRequest(index);
    return;
  }

  if (index == 63) {
    handleNameChange(rhs);
  } else if (index >= 65 && index <= 67) {
    handleChannelNameChange(index, rhs);
  } else if (index == 68) {
    handlePessebeNameChange(rhs);
  } else if (index == 69) {
    handleDescriptionChange(rhs);
  } else if (index == 71) {
    handleChannelBulk(rhs);
  } else if (index == 79) {
    handleChannelValues(rhs);
  } else if (index == 80) {
    handleDispositiu(rhs);
  } else if (index == 81) {
    handleElement(rhs);
  } else if (index == 82) {
    handleEstatElement(rhs);
  } else if (index == 83) {
    handleTransicio(rhs);
  } else if (index == 84) {
    handleEscena(rhs);
  } else if (index == 85) {
    handleMostraEscena(rhs);
  } else if (index == 87) {
    handleProva(rhs);
  } else if (index == 88) {
    handleCicle(rhs);
  } else if (index == 89) {
    handleTrosEscena(rhs);
  } else if (index == 77) {
    handleEventBulk(rhs);
  } else if (index == 78) {
    dispararEventTest(constrain(rhs.toInt(), 0, MAX_EVENTS - 1));
    replyText(78, "OK");
  } else if (index == 73) {
    handlePinVerify(rhs);
  } else if (index == 74) {
    handlePinSet(rhs);
  } else if (index == 75) {
    handlePinReset(rhs);
  } else {
    handleWrite(index, rhs.toFloat());
  }
}

// Alimenta UN byte a l'acumulador de trames — abans el cos del while() de
// pollBluetooth(), ara cridat des de drainBleRxQueue() per cada byte rebut
// per BLE.
void feedByte(char c) {
  if (c == '!') {
    btFrameBuffer = "";
  } else if (c == '$') {
    processFrame(btFrameBuffer);
    btFrameBuffer = "";
  } else {
    btFrameBuffer += c;
    if (btFrameBuffer.length() > 512) btFrameBuffer = "";
  }
}

// Buida la cua de trossos rebuts per BLE (omplerta pel callback onWrite(),
// que corre a la tasca de l'stack BLE, no a loop()) i alimenta cada byte a
// feedByte() — aquí, dins loop(), és on realment es crida processFrame()/
// handleWrite() i es toca tot l'estat global (V[], valorsCanal...), mai
// directament des del callback (vegeu el comentari de capçalera
// "Concurrència").
void drainBleRxQueue() {
  BleRxChunk chunk;
  while (xQueueReceive(bleRxQueue, &chunk, 0) == pdTRUE) {
    for (size_t i = 0; i < chunk.length; i++) {
      feedByte((char)chunk.data[i]);
    }
  }
}

// ---------------------------------------------------------------------------
// Callbacks de NimBLE — s'executen a la tasca de l'stack BLE, no a loop().
// NimBLE-Arduino 1.4.x fa servir ble_gap_conn_desc* en aquests callbacks
// (no NimBLEConnInfo&, que és de la 2.x) — confirmat compilant contra la
// versió que resol aquest platformio.ini, mateixa troballa que a
// ardmx-one-firmware.
// ---------------------------------------------------------------------------

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *server, ble_gap_conn_desc *desc) override {
    bleClientConnected = true;
    bleConnHandle = desc->conn_handle;
    pinAuthenticated = false;
  }

  void onDisconnect(NimBLEServer *server, ble_gap_conn_desc *desc) override {
    bleClientConnected = false;
    bleConnHandle = BLE_HS_CONN_HANDLE_NONE;
    NimBLEDevice::startAdvertising();
  }
};

class WriteCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *characteristic,
               ble_gap_conn_desc *desc) override {
    const std::string value = characteristic->getValue();
    size_t offset = 0;
    while (offset < value.size()) {
      BleRxChunk chunk;
      chunk.length = min(value.size() - offset, BLE_RX_CHUNK_MAX);
      memcpy(chunk.data, value.data() + offset, chunk.length);
      xQueueSend(bleRxQueue, &chunk, 0);
      offset += chunk.length;
    }
  }
};

void bleInit() {
  NimBLEDevice::init(btDeviceName.c_str());
  NimBLEDevice::setMTU(BLE_PREFERRED_MTU);

  bleServer = NimBLEDevice::createServer();
  bleServer->setCallbacks(new ServerCallbacks());

  NimBLEService *service = bleServer->createService(BLE_SERVICE_UUID);

  NimBLECharacteristic *writeCharacteristic = service->createCharacteristic(
      BLE_WRITE_CHAR_UUID,
      NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  writeCharacteristic->setCallbacks(new WriteCallbacks());

  bleNotifyCharacteristic = service->createCharacteristic(
      BLE_NOTIFY_CHAR_UUID, NIMBLE_PROPERTY::NOTIFY);

  service->start();

  NimBLEAdvertising *advertising = NimBLEDevice::getAdvertising();
  advertising->addServiceUUID(BLE_SERVICE_UUID);
  advertising->start();
}

// ---------------------------------------------------------------------------
// Setup / loop
// ---------------------------------------------------------------------------

void setup() {
  Serial.begin(115200);
  pinMode(STATUS_LED_PIN, OUTPUT);
  pinMode(TRIGGER_PIN, INPUT_PULLUP);

  memset(V, 0, sizeof(V));
  memset(canalForcatPerEvent, -1, sizeof(canalForcatPerEvent));

  carregaDades();
  loadBtName();
  loadPin();

  dmxInit();
  dfSerial.begin(9600, SERIAL_8N1, /*RX=*/16, /*TX=*/17);
  miReproductor = new Reproductor(dfSerial);

  bleRxQueue = xQueueCreate(8, sizeof(BleRxChunk));
  bleInit();

  InicialitzarPrograma();

  V[11] = Parametres.EstatSelector;
  EstatSelector = Parametres.EstatSelector;

  if (escenaFixa() > ESCENES_V2) mostraEscenaFixa();
  else aplicaMode();

  V[41] = 0;
  actualitzarModeLed();

  Serial.println(F("ARDMX EVO iniciat"));
}

void loop() {
  drainBleRxQueue();
  AjustVolum();
  GestioDFPlayer();
  gestionarTestEvent();
  actualitzarModeLed();
  updateStatusLed();
  vigilaConfiguracio();

  // Detectar canvi de selector principal (V11)
  if (V[11] != EstatSelector || modeTriat) {
    Parametres.EstatSelector = EstatSelector = (int)V[11];
    editantEscena = false;
    if (modeTriat) V[9] = EscenaActiva = 1;
    modeTriat = false;
    V[10] = 0;

    PararReproduccio();
    markParamsDirty();

    aplicaMode();
  }

  if (EstatSelector == 1 && NumeroEscenes != 1 && EstatPlay != "Pausa") {
    AvancarCicleSiCal();
  }

  // EstatSelector == 2: trigger extern
  if (EstatSelector == 2) {
    const bool triggerActual = digitalRead(TRIGGER_PIN);
    if (!triggerActual && triggerAnterior && !cicloEnCurso) {
      cicloEnCurso = true;
      NouCicle();
    }
    triggerAnterior = triggerActual;

    if (cicloEnCurso && EstatPlay != "Pausa") {
      AvancarCicleSiCal();
    }
  }

  // EstatSelector == 7: pantalles de configuració/escenes/cicle de l'app
  if (EstatSelector == 7) {
    if (V[50] == 3 && (EstatPlay == "Play" || EstatPlay == "Pausa")) PararReproduccio();
    if (V[50] == 4) ConfiguracioParametres();
    if (V[50] == 1) Cicle();
    // V[50]==8 (pantalla RGB) tracta els mateixos V[1]/V[2]/V[3] que la
    // pantalla de Canals (V[50]==5) — sense aquesta crida, els canvis fets
    // des de la roda RGB es quedaven a V[] sense aplicar-se mai a
    // valorsCanal/DMX fins que l'usuari tornava a la pantalla de Canals
    // (que sí crida Escenes()). Ja hi era al firmware clàssic
    // (ARDMX4.ino), es va perdre en portar el codi aquí.
    if (V[50] == 5 || V[50] == 8) Escenes();

    if (cicloEnCurso && EstatPlay == "Play") {
      AvancarCicleSiCal();
    }
  }

  // Desats amb debounce — com a màxim UN per volta (else if): cada desat ja
  // bloqueja loop()/DMX uns ms mentre escriu a flash, i com que
  // totes les dades comparteixen el mateix lastChangeMillis, més d'una podia arribar dirty alhora (p.ex. V71 marca
  // valors i noms junts) i apilar-se en un sol bloqueig llarg
  // dins la mateixa volta — mateix motiu que a ardmx-one-firmware.
  if (paramsDirty && millis() - lastChangeMillis > SAVE_DEBOUNCE_MS) {
    saveParams();
  } else if (valorsPendents && millis() - lastChangeMillis > SAVE_DEBOUNCE_MS) {
    saveValors();
  } else if (transicionsPendents && millis() - lastChangeMillis > SAVE_DEBOUNCE_MS) {
    saveTransicions();
  } else if (namesDirty && millis() - lastChangeMillis > SAVE_DEBOUNCE_MS) {
    saveNames();
  } else if (nomsEscenaDirty && millis() - lastChangeMillis > SAVE_DEBOUNCE_MS) {
    saveNomsEscena();
  } else if (eventsDirty && millis() - lastChangeMillis > SAVE_DEBOUNCE_MS) {
    saveEvents();
  } else if ((dispositiusPendents || governPendent) && millis() - lastChangeMillis > SAVE_DEBOUNCE_MS) {
    saveXarxa();
  }

  // Enviament DMX limitat en freqüència
  static uint32_t lastDmxSendMillis = 0;
  const uint32_t now = millis();
  if (now - lastDmxSendMillis >= DMX_SEND_INTERVAL_MS) {
    dmxSendFrame();
    lastDmxSendMillis = now;
  }
}
