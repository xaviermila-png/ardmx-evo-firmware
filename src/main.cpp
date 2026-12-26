/*
  ARDMX EVO — firmware ESP32
  Equivalent funcional de l'ARDMX4 (Arduino Mega): controlador DMX512 amb 4
  escenes i transicions, cicle sincronitzat amb música MP3 (DFPlayer Mini),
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
  handleWrite() i tota la resta d'estat global (V[], canalsData...) seguint
  tocant-se només des de loop(), mai des del callback onWrite() — encara més
  important aquí que a l'ARDMX One, ja que l'estat de cicle/escenes d'aquest
  firmware és molt més gran i una condició de carrera hi seria molt pitjor.

  La lògica de cicle/escenes/transicions (NouCicle, CanviEstat,
  AvancarCicleSiCal, cridaTransicio, GravacioIntervals...) i la gestió del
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
    V09      escena activa (1-4)
    V10      estat actual del cicle (1-8, 0 = aturat)
    V11      selector principal (1=Automàtic,2=Trigger,3-6=Escena fixa,7=Config)
    V12/V13  Play/Pausa (pantalla de Cicle)
    V14/V15  temps transcorregut / temps total del cicle (s)
    V16      volum DFPlayer (0-30)
    V18      nombre d'escenes actives (1-4)
    V21-V28  temps acumulats dels 8 períodes del cicle (s)
    V31-V33  (retirat) antic mode de transició global dels 3 canals visibles
             — cada canal té ara les seves 4 transicions pròpies (vegeu V71)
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
    V71      consulta/assignació massiva d'UN canal explícit: els 4 valors
             d'escena I les 4 transicions pròpies (tipus+%salt) de cop, més
             el nom — no toca la selecció dels sliders:
               V71=N                                          -> consulta
               V71=N|v1|v2|v3|v4|t1|s1|t2|s2|t3|s3|t4|s4|nom  -> assigna
             Resposta sempre "v1|v2|v3|v4|t1|s1|t2|s2|t3|s3|t4|s4|nom".
    V79      (v3) valors de canals consecutius d'UNA escena, sense passar per
             la finestra de 3 sliders ni tocar transicions ni noms. Pensat per
             a un element sencer (1 canal, RGB, RGBW...) i per arrossegar un
             control en directe:
               V79=canal|escena|v1|v2|...  (d'1 a 16 valors)
             Si l'escena és l'activa, es veu a l'instant. Resposta amb els
             valors desats, "canal|escena|v1|v2|...", o "ERROR" si el canal,
             l'escena o el nombre de valors no són bons (i no es desa res).
    V80-V82  (v3) xarxa de dispositius: què hi ha connectat, quins elements té
             cada dispositiu, quins atributs té cada element i quin canal
             governa cada atribut. Vegeu la secció "Xarxa de dispositius".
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
    - DFPlayer Mini per UART1: GPIO17 (TX ESP32, amb resistència sèrie
      ~1kΩ) -> RX DFPlayer; TX DFPlayer -> divisor de tensió (1kΩ+2kΩ) ->
      GPIO16 (RX ESP32). Alimentat a 5V.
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

const char *FIRMWARE_VERSION_TEXT = "ARDMX EVO v3.0";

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
  String json = "{\"tipus\":\"ARDMX_EVO\",\"firmware\":\"3.0.0\",";
  json += "\"num_canals_max\":510,\"pin\":";
  json += (storedPin.length() > 0) ? "true" : "false";
  json += "}";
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

// ---- Transicions globals (substitueixen el mode per canal 0/1/2) ----
// Cada transició s'aplica a TOTS els canals alhora durant el pas d'escena
// i+1 -> ((i+1)%4)+1. SALT és l'únic tipus que fa servir saltPercent
// (percentatge del temps de la transició en què es produeix el salt
// instantani); la resta l'ignoren.
enum TipusTransicio : uint8_t { LINEAL = 0, SALT = 1, EASE_IN = 2, EASE_OUT = 3 };

struct Transicio {
  TipusTransicio tipus;
  uint8_t saltPercent;  // 0-100, només rellevant si tipus==SALT
};

// Interpola el valor (0-255) d'un canal entre l'escena origen (v0) i destí
// (v1) segons el progrés de la transició (t_pct, 0-1000 mil·lèsimes). Tot en
// enters (sense floats) per eficiència a l'ESP32.
uint8_t interpolar(uint8_t v0, uint8_t v1, uint16_t t_pct, TipusTransicio tipus, uint8_t salt_pct) {
  switch (tipus) {
    case SALT:
      return (t_pct < (uint16_t)salt_pct * 10) ? v0 : v1;
    case EASE_OUT: {
      // Ràpid al principi, s'alenteix al final: f(t) = 1-(1-t)^2
      int32_t inv = 1000 - (int32_t)t_pct;
      int32_t f = 1000 - (inv * inv) / 1000;
      return (uint8_t)(v0 + ((int32_t)(v1 - v0) * f) / 1000);
    }
    case EASE_IN: {
      // Lent al principi, accelera al final: f(t) = t^2
      int32_t f = ((int32_t)t_pct * t_pct) / 1000;
      return (uint8_t)(v0 + ((int32_t)(v1 - v0) * f) / 1000);
    }
    case LINEAL:
    default:
      return (uint8_t)(v0 + ((int32_t)(v1 - v0) * t_pct) / 1000);
  }
}

// ---- Paràmetres generals (equivalent de ParametresGenerals del Mega) ----
struct ParametresGenerals {
  int EscenaActiva;
  int NumeroEscenes;
  int NumeroMusica;
  int NivellVolum;
  int EstatSelector;
  uint32_t tempsPeriodes[8];  // microsegons
  int NumeroCanals;
};
ParametresGenerals Parametres;
bool paramsDirty = false;

// ---- Dades de canal: 4 valors (0-255) I les 4 transicions (tipus+%salt)
// PRÒPIES de cada canal — ja NO hi ha un mode per canal (0/1/2) ni
// transicions globals compartides: cada canal DMX pot fer, p.ex., un SALT
// sobtat mentre un altre fa un LINEAL suau durant la mateixa transició
// d'escena.
struct CanalData {
  uint8_t valors[4];
  Transicio transicions[4];  // transicions[i]: escena i+1 -> escena ((i+1)%4)+1
};
CanalData canalsData[CHANNEL_BUFFER_SIZE];
float valorActual[CHANNEL_BUFFER_SIZE];  // valor DMX que s'està enviant ara mateix (per la interpolació)
bool canalsDirty = false;
// Quins dels 16 trossos NVS tenen canvis pendents — editar UN canal (p.ex.
// arrossegar un slider o canviar-li la transició) només toca 1-2 trossos,
// pero saveCanals() reescrivia sempre els 16 sencers a cada desat
// debounced. Cada escriptura NVS bloqueja loop()/DMX uns ms; amb
// SAVE_DEBOUNCE_MS tan curt (500ms) i 16 trossos sencers a cada desat, un
// simple ús normal (moure sliders, canviar transicions) es notava com un
// petit "encallament" periòdic. Ara saveCanals()/saveNames() només
// reescriuen els trossos marcats aquí (mateix mecanisme a ardmx-one-firmware).
bool canalsChunkDirty[CHANNEL_CHUNK_COUNT] = {false};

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

int num_periodes = NumeroEscenes * 2;
uint32_t Temps[8];             // durada de cada període, microsegons
uint32_t TempsAcumulat[8];     // temps acumulat (per validar seqüència), segons
uint32_t tiempoTotalCiclo = 0; // microsegons

uint32_t tempsActualEstat = 0, referenciaTempsEstat = 0;
uint32_t tempsActualCicle = 0, referenciaTempsCicle = 0;
uint32_t tempsActualTransicio = 0, referenciaTempsTransicio = 0;
uint32_t contadorPuntTransicio = 0, numeroPuntsTransicio = 0;
constexpr uint32_t tempsCiclesTransicio = 10000;  // microsegons, >= 10000
int EstatActual = 0, EstatAntic = 0;

uint32_t pausaCicleInici = 0;  // per descomptar la pausa dels rellotges del cicle en reprendre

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
void markCanalsDirty(int channelIndex0);
void markNamesDirty(int channelIndex0 = -1);
void markParamsDirty();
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

  // Estat del reintent NO bloquejant (vegeu iniciarReintent()/
  // comprovarReintentPendent()) — substitueix cridar intentarInicializar()
  // (que fa un player->begin() capaç de quedar-se fins a 2.2s esperant
  // resposta) cada cop que GestioDFPlayer() torna a provar. Només
  // s'utilitza quan NO hi ha USB a l'arrencada (la primera inicialització,
  // al constructor, sí que pot bloquejar un moment — passa un sol cop
  // abans que loop() ni hagi començat, no és el problema).
  bool esperantReintent = false;
  uint32_t inicReintent = 0;
  static const uint32_t TIMEOUT_REINTENT_MS = 2000;

 public:
  Reproductor(HardwareSerial &serialPort) : inicializado(false), volumen(20), pista(1) {
    player = new DFRobotDFPlayerMini();
    intentarInicializar(serialPort);
  }

  bool intentarInicializar(HardwareSerial &serialPort) {
    inicializado = false;

    Serial.println(F("Intentant inicialitzar DFPlayer Mini..."));

    if (!player->begin(serialPort)) {
      inicializado = false;
      dfplayerUSBDisponible = false;
      Serial.println(F("DFPlayer no disponible. Sortida d'audio en repòs."));
      return false;
    }

    inicializado = true;
    player->volume(volumen);
    dfplayerUSBDisponible = true;

    // Marge perquè el DFPlayer s'acabi d'assentar just després de begin()
    // — confirmat en maquinari real que, sense això, la primera ordre
    // play() immediatament posterior es pot perdre en silenci.
    delay(1500);

    Serial.println(F("DFPlayer Mini inicialitzat correctament."));
    return true;
  }

  // Comença una comprovació de si el DFPlayer ja respon, SENSE bloquejar:
  // envia el reset i torna de seguida — comprovarReintentPendent() fa el
  // seguiment en voltes posteriors de loop(). El _serial intern ja va
  // quedar lligat al constructor (primera crida a intentarInicializar()),
  // així que no cal tornar a cridar begin().
  void iniciarReintent(HardwareSerial &serialPort) {
    if (esperantReintent) return;
    Serial.println(F("Intentant inicialitzar DFPlayer Mini..."));
    player->reset();
    esperantReintent = true;
    inicReintent = millis();
  }

  // Cal cridar-ho a cada volta de loop() mentre esperantReintent sigui
  // true. Torna true quan la comprovació ja ha acabat (amb èxit o sense) —
  // false mentre encara espera resposta, sense haver fet cap espera
  // bloquejant pròpia.
  bool comprovarReintentPendent() {
    if (!esperantReintent) return true;

    if (player->available()) {
      const uint8_t tipus = player->readType();
      if (tipus == DFPlayerCardOnline || tipus == DFPlayerUSBOnline) {
        inicializado = true;
        player->volume(volumen);
        dfplayerUSBDisponible = true;
        esperantReintent = false;
        Serial.println(F("DFPlayer Mini inicialitzat correctament."));
        return true;
      }
    }

    if (millis() - inicReintent >= TIMEOUT_REINTENT_MS) {
      inicializado = false;
      dfplayerUSBDisponible = false;
      esperantReintent = false;
      Serial.println(F("DFPlayer no disponible. Sortida d'audio en repòs."));
      return true;
    }

    return false;
  }

  bool teReintentPendent() { return esperantReintent; }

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
    volumen = nuevoVolumen;
    if (!inicializado) return;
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

// ---------------------------------------------------------------------------
// Canals — funcions equivalents a la classe CanalDMX del Mega, adaptades a
// un model de dades pla (array de structs) en lloc d'objectes amb
// persistència EEPROM incrustada.
// ---------------------------------------------------------------------------

// Aplica directament el valor d'una escena fixa al canal i el transmet.
// Rep un "estat" de cicle (0-7: parell=escena fixa, senar=transició), no un
// índex d'escena directe — tots els punts de crida (NouCicle, CanviEstat,
// aplicarSelector des d'Escenes()/EstatSelector) passen EstatActual o un
// valor derivat d'ell sense dividir per 2, igual que feia originalment
// `actualizarCanalsFix()` al Mega (`valores[EstatActual/2]`). Sense aquesta
// divisió, l'escena 2 llegia els valors de l'escena 3 i les escenes 3/4
// llegien fora dels límits de `valors[4]` (mida 4) — confirmat en maquinari
// real: canviar d'escena barrejava valors d'altres escenes.
void actualizarCanalFix(int i, int estat) {
  if (canalForcatPerEvent[i] != -1) return;  // un event té el control d'aquest canal ara mateix
  const int escenaIndex = estat / 2;
  valorActual[i] = canalsData[i].valors[escenaIndex];
}

// Un pas d'interpolació entre l'escena origen i la següent, segons el tipus
// de transició PRÒPIA d'aquest canal (canalsData[i].transicions[escenaIndex])
// — substitueix l'antic mode per canal (0/1/2), però ara cada canal té el
// seu propi tipus/percentatge, no un de compartit per tots. t_pct (0-1000)
// és el progrés ja calculat per cridaTransicio(), compartit per tots els
// canals d'aquest tick (només el tipus de corba varia per canal).
void actualizarCanalTransicio(int i, int estatActual, uint16_t t_pct) {
  if (canalForcatPerEvent[i] != -1) return;  // un event té el control d'aquest canal ara mateix
  const int escenaIndex = estatActual / 2;  // mateixa divisió que actualizarCanalFix (bug-fix #1)
  const uint8_t v0 = canalsData[i].valors[escenaIndex];
  // % NumeroEscenes (no % 4 fix): amb menys de 4 escenes actives, la
  // darrera transició torna a l'escena 1, no a la següent posició fixa
  // de l'array (que podria ser una escena inactiva/no configurada).
  const uint8_t v1 = canalsData[i].valors[(escenaIndex + 1) % NumeroEscenes];
  const Transicio &tr = canalsData[i].transicions[escenaIndex];
  valorActual[i] = interpolar(v0, v1, t_pct, tr.tipus, tr.saltPercent);
}

// canalForcatPerEvent guard aquí també: sense això, RecuperarValorsCanals()
// (cridada en navegar d'escena, obrir la pantalla de canals...) esborraria
// el valor forçat per un event si el canal afectat coincideix amb un dels 3
// sliders visibles (Canal_1/2/3) — mateix problema, mateixa solució, que
// l'app sobreescrivint per error un valor important amb el que tenia desat
// (vegeu el comentari de handleChannelBulk() sobre aquest mateix patró).
void enviarCanalEscena(int i, int escenaIndex) {
  if (escenaIndex < 0 || escenaIndex >= 4) return;
  if (canalForcatPerEvent[i] != -1) return;
  valorActual[i] = canalsData[i].valors[escenaIndex];
}

// Assigna un valor a una escena concreta d'un canal, des de l'edició en
// directe dels 3 sliders visibles (V01-03) — desa immediatament (com feia
// el Mega), a diferència de la resta de canals d'una assignació massiva
// (V71) que no desen fins que se'ls demana explícitament.
void guardarEnviarValor(int i, int escenaIndex, int nuevoValor) {
  if (escenaIndex < 0 || escenaIndex >= 4) return;
  canalsData[i].valors[escenaIndex] = constrain(nuevoValor, 0, 255);
  valorActual[i] = canalsData[i].valors[escenaIndex];
  markCanalsDirty(i);
}

// ---------------------------------------------------------------------------
// DMX
// ---------------------------------------------------------------------------

uint8_t dmxData[DMX_PACKET_SIZE];  // índex 0 = start code (sempre 0), 1..N = canals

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
    dmxData[i + 1] = (uint8_t)constrain((int)valorActual[i], 0, 255);
  }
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

void loadParams() {
  prefs.begin("ardmxevo", false);
  if (prefs.isKey("params")) {
    const size_t bytesRead = prefs.getBytes("params", &Parametres, sizeof(Parametres));
    if (bytesRead != sizeof(Parametres)) {
      Serial.println(F("ERROR llegint paràmetres — es descarten."));
      memset(&Parametres, 0, sizeof(Parametres));
    }
  } else {
    memset(&Parametres, 0, sizeof(Parametres));
  }
  prefs.end();

  if (Parametres.NumeroEscenes < 1 || Parametres.NumeroEscenes > 4) {
    // Primer arrencada o dada invàlida: valors de fàbrica.
    Parametres.EscenaActiva = 1;
    Parametres.NumeroEscenes = 4;
    Parametres.NumeroMusica = 0;
    Parametres.NivellVolum = 20;
    Parametres.EstatSelector = 7;
    for (int i = 0; i < 8; i++) Parametres.tempsPeriodes[i] = 5000000UL;
    Parametres.NumeroCanals = DEFAULT_NUMERO_CANALS;
  }
  Parametres.NumeroCanals = constrain(Parametres.NumeroCanals, 1, MAX_CANALS);
}

void saveParams() {
  prefs.begin("ardmxevo", false);
  if (prefs.putBytes("params", &Parametres, sizeof(Parametres)) != sizeof(Parametres)) {
    Serial.println(F("ERROR desant paràmetres a NVS"));
  }
  prefs.end();
  paramsDirty = false;
}

void markParamsDirty() {
  paramsDirty = true;
  lastChangeMillis = millis();
}

// Trossos de 32 canals (256 bytes/tros: 32 × 8 bytes de CanalData) — mai
// un blob únic (nvs_set_blob té un límit pràctic de pocs KB per entrada,
// confirmat que falla en silenci si es supera, vegeu ARDMX One).
void loadCanals() {
  prefs.begin("ardmxevo", false);
  const size_t chunkBytes = CHANNEL_CHUNK_SIZE * sizeof(CanalData);
  Serial.printf("[NVS] loadCanals: chunkBytes=%u sizeof(CanalData)=%u\n", (unsigned)chunkBytes,
                (unsigned)sizeof(CanalData));
  // Validació per tros independent, NO tot-o-res: abans, un sol tros amb
  // la mida antiga (p.ex. desat abans que CanalData guanyés
  // transicions[4]) feia caure TOT canalsData a 0, esborrant també els
  // trossos correctes — i com que saveCanals() ara només reescriu els
  // trossos tocats (canalsChunkDirty[]), un tros mai editat es podia
  // quedar amb la mida antiga indefinidament. Confirmat en maquinari real
  // (ardmx-one-firmware, mateix bug): valors/noms/transicions ja editats
  // van desaparèixer sencers en arrencar de nou.
  for (int chunk = 0; chunk < CHANNEL_CHUNK_COUNT; chunk++) {
    const String key = "chv" + String(chunk);
    void *dest = &canalsData[chunk * CHANNEL_CHUNK_SIZE];
    bool chunkOk = prefs.isKey(key.c_str());
    if (chunkOk) {
      const size_t bytesRead = prefs.getBytes(key.c_str(), dest, chunkBytes);
      chunkOk = (bytesRead == chunkBytes);
      if (!chunkOk) {
        Serial.printf("[NVS] loadCanals: clau %s ha llegit %u bytes (esperava %u), es reinicia nomes aquest tros\n",
                      key.c_str(), (unsigned)bytesRead, (unsigned)chunkBytes);
      }
    } else {
      Serial.printf("[NVS] loadCanals: clau %s no existeix, es reinicia nomes aquest tros\n", key.c_str());
    }
    if (!chunkOk) {
      memset(dest, 0, chunkBytes);
    }
  }
  prefs.end();

  for (int i = 0; i < CHANNEL_BUFFER_SIZE; i++) {
    valorActual[i] = canalsData[i].valors[0];
  }
}

void saveCanals() {
  Serial.println(F("[NVS] saveCanals: començant..."));
  prefs.begin("ardmxevo", false);
  const size_t chunkBytes = CHANNEL_CHUNK_SIZE * sizeof(CanalData);
  for (int chunk = 0; chunk < CHANNEL_CHUNK_COUNT; chunk++) {
    if (!canalsChunkDirty[chunk]) continue;
    const String key = "chv" + String(chunk);
    const void *src = &canalsData[chunk * CHANNEL_CHUNK_SIZE];
    const size_t written = prefs.putBytes(key.c_str(), src, chunkBytes);
    if (written != chunkBytes) {
      Serial.printf("[NVS] ERROR desant dades de canal (tros %d): escrits %u de %u bytes\n", chunk,
                    (unsigned)written, (unsigned)chunkBytes);
    }
    canalsChunkDirty[chunk] = false;
  }
  prefs.end();
  canalsDirty = false;
  Serial.println(F("[NVS] saveCanals: fet"));
}

// channelIndex0 (0-based): marca només el tros que conté aquest canal com a
// pendent (vegeu canalsChunkDirty[]) — un simple canvi d'1 canal ja no força
// reescriure els 16 trossos sencers.
void markCanalsDirty(int channelIndex0) {
  Serial.println(F("[NVS] markCanalsDirty"));
  canalsChunkDirty[channelIndex0 / CHANNEL_CHUNK_SIZE] = true;
  canalsDirty = true;
  lastChangeMillis = millis();
}

// Només per a un reset de fàbrica (memset complet, cal reescriure-ho tot).
void markAllCanalsDirty() {
  for (int i = 0; i < CHANNEL_CHUNK_COUNT; i++) canalsChunkDirty[i] = true;
  canalsDirty = true;
}

void loadNames() {
  prefs.begin("ardmxevo", false);
  // Validació per tros independent — mateix motiu que loadCanals().
  const size_t chunkBytes = CHANNEL_CHUNK_SIZE * (MAX_CHANNEL_NAME_LENGTH + 1);
  for (int chunk = 0; chunk < CHANNEL_CHUNK_COUNT; chunk++) {
    const String key = "chn" + String(chunk);
    char *dest = &channelNames[chunk * CHANNEL_CHUNK_SIZE][0];
    bool chunkOk = prefs.isKey(key.c_str());
    if (chunkOk) {
      const size_t bytesRead = prefs.getBytes(key.c_str(), dest, chunkBytes);
      chunkOk = (bytesRead == chunkBytes);
    }
    if (!chunkOk) {
      memset(dest, 0, chunkBytes);
    }
  }

  pessebeName = prefs.isKey("pessebe") ? prefs.getString("pessebe", "") : "";
  descripcio = prefs.isKey("descripcio") ? prefs.getString("descripcio", "") : "";

  prefs.end();
}

void saveNames() {
  prefs.begin("ardmxevo", false);
  const size_t chunkBytes = CHANNEL_CHUNK_SIZE * (MAX_CHANNEL_NAME_LENGTH + 1);
  for (int chunk = 0; chunk < CHANNEL_CHUNK_COUNT; chunk++) {
    if (!namesChunkDirty[chunk]) continue;
    const String key = "chn" + String(chunk);
    const char *src = &channelNames[chunk * CHANNEL_CHUNK_SIZE][0];
    if (prefs.putBytes(key.c_str(), src, chunkBytes) != chunkBytes) {
      Serial.printf("ERROR desant noms de canal (tros %d)\n", chunk);
    }
    namesChunkDirty[chunk] = false;
  }
  if (prefs.putString("pessebe", pessebeName) == 0 && pessebeName.length() > 0) {
    Serial.println(F("ERROR desant el nom del pessebre"));
  }
  if (prefs.putString("descripcio", descripcio) == 0 && descripcio.length() > 0) {
    Serial.println(F("ERROR desant la descripció"));
  }
  prefs.end();
  namesDirty = false;
}

// channelIndex0 (0-based, -1 = pessebeName/descripcio, que no viuen en cap
// tros i saveNames() sempre reescriu igualment): mateix mecanisme que
// markCanalsDirty().
void markNamesDirty(int channelIndex0) {
  if (channelIndex0 >= 0) namesChunkDirty[channelIndex0 / CHANNEL_CHUNK_SIZE] = true;
  namesDirty = true;
  lastChangeMillis = millis();
}

void markAllNamesDirty() {
  for (int i = 0; i < CHANNEL_CHUNK_COUNT; i++) namesChunkDirty[i] = true;
  namesDirty = true;
}

// Un sol blob (10 events, pocs bytes cadascun) — molt per sota del límit
// pràctic de nvs_set_blob, no cal fer chunking com amb canalsData/noms.
void loadEvents() {
  prefs.begin("ardmxevo", false);
  if (prefs.isKey("events")) {
    const size_t bytesRead = prefs.getBytes("events", events, sizeof(events));
    if (bytesRead != sizeof(events)) {
      Serial.println(F("ERROR llegint events — es descarten."));
      memset(events, 0, sizeof(events));
    }
  } else {
    memset(events, 0, sizeof(events));
  }
  prefs.end();
}

void saveEvents() {
  prefs.begin("ardmxevo", false);
  if (prefs.putBytes("events", events, sizeof(events)) != sizeof(events)) {
    Serial.println(F("ERROR desant events a NVS"));
  }
  prefs.end();
  eventsDirty = false;
}

void markEventsDirty() {
  eventsDirty = true;
  lastChangeMillis = millis();
}

// ---------------------------------------------------------------------------
// Xarxa de dispositius (v3): dades
//
// Dispositiu: aparell de la xarxa DMX (número, adreça, canals, model, nom).
// Element:    allò que volem que faci una cosa (una tira, un focus, un llum).
// Atribut:    característica d'un element: I intensitat, R vermell, G verd,
//             B blau, W blanc, E estroboscopi, X no determinat.
//
// La relació es guarda des del canal: per a cada canal DMX, quin atribut de
// quin element de quin dispositiu governa. Els valors de les escenes i les
// transicions continuen a canalsData[], i el nom d'un element és el nom del
// seu primer canal: el motor del cicle i les pantalles v2 no canvien.
// ---------------------------------------------------------------------------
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

void loadXarxa() {
  memset(dispositius, 0, sizeof(dispositius));
  memset(govern, 0, sizeof(govern));
  prefs.begin("ardmxevo", false);
  for (int d = 0; d < MAX_DISPOSITIUS; d++) {
    const String key = "dis" + String(d);
    if (!prefs.isKey(key.c_str())) continue;
    if (prefs.getBytes(key.c_str(), &dispositius[d], sizeof(Dispositiu)) != sizeof(Dispositiu)) {
      memset(&dispositius[d], 0, sizeof(Dispositiu));
    }
  }
  constexpr size_t mida = CHANNEL_CHUNK_SIZE * sizeof(GovernCanal);
  for (int t = 0; t < CHANNEL_CHUNK_COUNT; t++) {
    const String key = "gov" + String(t);
    if (!prefs.isKey(key.c_str())) continue;
    if (prefs.getBytes(key.c_str(), &govern[t * CHANNEL_CHUNK_SIZE], mida) != mida) {
      memset(&govern[t * CHANNEL_CHUNK_SIZE], 0, mida);
    }
  }
  prefs.end();
}

void saveXarxa() {
  prefs.begin("ardmxevo", false);
  for (int d = 0; d < MAX_DISPOSITIUS; d++) {
    if (!(dispositiusPendents & (1UL << d))) continue;
    const String key = "dis" + String(d);
    if (dispositius[d].adreca == 0) {
      if (prefs.isKey(key.c_str())) prefs.remove(key.c_str());
    } else if (prefs.putBytes(key.c_str(), &dispositius[d], sizeof(Dispositiu)) != sizeof(Dispositiu)) {
      Serial.printf("[NVS] ERROR desant el dispositiu %d\n", d + 1);
    }
  }
  constexpr size_t mida = CHANNEL_CHUNK_SIZE * sizeof(GovernCanal);
  for (int t = 0; t < CHANNEL_CHUNK_COUNT; t++) {
    if (!(governPendent & (1UL << t))) continue;
    const String key = "gov" + String(t);
    if (prefs.putBytes(key.c_str(), &govern[t * CHANNEL_CHUNK_SIZE], mida) != mida) {
      Serial.printf("[NVS] ERROR desant el govern dels canals (tros %d)\n", t);
    }
  }
  prefs.end();
  dispositiusPendents = 0;
  governPendent = 0;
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

void GestioDFPlayer() {
  if (MusicaMP3 <= 0) return;

  if (miReproductor->estaInicializado()) {
    miReproductor->comprobarEventos();
    return;
  }

  // Reintent en curs (iniciat en una volta anterior): mira si ja ha
  // arribat resposta o ha passat el temps d'espera, sense bloquejar gens
  // — abans aquí es cridava intentarInicializar(), que podia deixar
  // loop() (i per tant el DMX, les transicions, la recepció BLE...)
  // congelat fins a 2,2 segons cada vegada que no hi havia USB. Confirmat
  // en maquinari real: això feia pausar-se la fosa d'una transició en
  // marxa cada cop que passava.
  if (miReproductor->teReintentPendent()) {
    if (!miReproductor->comprovarReintentPendent()) return;
    inicialitzantUSB = false;
    dfplayerUSBDisponible = miReproductor->estaInicializado();
    actualitzarModeLed();
    return;
  }

  const uint32_t REINTENT_DFPLAYER_MS = 5000;
  static uint32_t ultimReintent = 0;
  if (millis() - ultimReintent < REINTENT_DFPLAYER_MS) return;
  ultimReintent = millis();

  inicialitzantUSB = true;
  actualitzarModeLed();

  miReproductor->iniciarReintent(dfSerial);
}

bool verificarSequenciaTemps(int m) {
  if (V[21] <= 0) return false;
  for (int x = 1; x < NumeroEscenes * 2; x++) {
    if (V[x + 21] <= V[x + 20]) return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// Events — disparament/superposició/revert (vegeu la definició d'EventData
// i canalForcatPerEvent/eventDisparat/eventActiu/eventFinsS/eventSoActiu
// més amunt). Un event és una acció programada en un instant concret del
// cicle (tempsActualCicle, la mateixa base de temps que AvancarCicleSiCal())
// que dura eventFinsS-moment segons abans de revertir-se.
// ---------------------------------------------------------------------------

// Recalcula immediatament valorActual[i] segons l'escena/transició normal
// — cridat just després d'alliberar canalForcatPerEvent[i], perquè el canal
// no es quedi "penjat" amb el valor forçat fins al proper tick/canvi d'escena.
void recalcularCanalNormal(int i) {
  if (EstatActual % 2 == 0 || numeroPuntsTransicio == 0) {
    actualizarCanalFix(i, EstatActual);
  } else {
    const uint16_t t_pct = (uint16_t)(((uint32_t)contadorPuntTransicio * 1000UL) / numeroPuntsTransicio);
    actualizarCanalTransicio(i, EstatActual, t_pct);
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
  for (int i = 0; i < NumeroEscenes * 2; i++) {
    if (!verificarSequenciaTemps(i)) {
      text1 = "Error seqüencia";
      Serial.println(F("Error sequencia temporal"));
      return;
    }
  }

  EstatAntic = EstatActual;
  EstatActual = 0;

  Serial.print(F("Inici Nou Cicle. Estat inicial = "));
  Serial.print(EstatActual);
  Serial.print(F(" MusicaMP3 = "));
  Serial.println(MusicaMP3);

  resetEvents();

  if (PrepararReproductorSiCal()) {
    miReproductor->reproducir(MusicaMP3);
  }

  for (int i = 0; i < numeroCanals; i++) {
    actualizarCanalFix(i, EstatActual);
  }

  referenciaTempsCicle = referenciaTempsEstat = referenciaTempsTransicio = micros();
  tempsActualCicle = tempsActualEstat = tempsActualTransicio = 0;
  contadorPuntTransicio = 0;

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

  EstatActual = 0;
  EstatAntic = 0;
  contadorPuntTransicio = 0;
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

  tempsActualEstat = tempsActualCicle = tempsActualTransicio = 0;
  referenciaTempsEstat = referenciaTempsCicle = referenciaTempsTransicio = micros();

  Serial.println(F("Parada reproducció"));
}

void cridaTransicio() {
  const uint16_t t_pct = (uint16_t)(((uint32_t)contadorPuntTransicio * 1000UL) / numeroPuntsTransicio);
  for (int i = 0; i < numeroCanals; i++) {
    actualizarCanalTransicio(i, EstatActual, t_pct);
  }
}

void CanviEstat() {
  if (EstatActual == num_periodes - 1) {
    if (EstatSelector == 1 || EstatSelector == 7) {
      NouCicle();
    } else if (EstatSelector == 2) {
      PararReproduccio();
      triggerAnterior = digitalRead(TRIGGER_PIN);
      Serial.println(F("Cicle complet finalitzat. Esperant nou flanc de trigger."));
    }
    return;
  }

  EstatAntic = EstatActual;
  EstatActual++;

  referenciaTempsEstat = referenciaTempsTransicio = micros();
  tempsActualEstat = tempsActualTransicio = 0;
  contadorPuntTransicio = 0;

  V[10] = EstatActual + 1;

  if (EstatActual % 2 == 0) {
    for (int i = 0; i < numeroCanals; i++) {
      actualizarCanalFix(i, EstatActual);
    }
  } else {
    numeroPuntsTransicio = Temps[EstatActual] / tempsCiclesTransicio;
  }
}

void AvancarCicleSiCal() {
  tempsActualEstat = micros() - referenciaTempsEstat;
  tempsActualCicle = micros() - referenciaTempsCicle;
  tempsActualTransicio = micros() - referenciaTempsTransicio;
  V[14] = tempsActualCicle / 1000000;

  for (int i = 0; i < 8; i++) {
    if (tempsActualEstat >= Temps[i] && EstatActual == i) {
      CanviEstat();
    }
  }

  if (EstatActual % 2 == 1 && tempsActualTransicio >= tempsCiclesTransicio && NumeroEscenes != 1) {
    tempsActualTransicio = 0;
    referenciaTempsTransicio = micros();
    contadorPuntTransicio++;
    if (contadorPuntTransicio <= numeroPuntsTransicio) {
      cridaTransicio();
    }
  }

  GestioEvents();
}

void PausarReproduccio() {
  text1 = ">> Pausa <<";
  EstatPlay = "Pausa";
  miReproductor->pausar();
  pausaCicleInici = micros();
}

void ContinuarReproduccio() {
  text1 = ">> reproduint <<";
  EstatPlay = "Play";
  miReproductor->reanudar();

  const uint32_t pausaDuracio = micros() - pausaCicleInici;
  referenciaTempsEstat += pausaDuracio;
  referenciaTempsCicle += pausaDuracio;
  referenciaTempsTransicio += pausaDuracio;
}

void IniciarReproduccio() {
  if (V[12] == 0) return;
  text1 = ">> reproduint <<";
  EstatPlay = "Play";
  V[13] = 0;
  cicloEnCurso = true;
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

void GravacioIntervals() {
  for (int i = 0; i < NumeroEscenes * 2; i++) {
    if (V[i + 21] != TempsAcumulat[i]) {
      // ajustarSequenciaPosteriors: desplaça els punts posteriors la
      // mateixa diferència, per conservar la seva durada relativa.
      const long diferencia = (long)V[i + 21] - (long)TempsAcumulat[i];
      for (int j = i + 1; j < NumeroEscenes * 2; j++) V[j + 21] += diferencia;

      if (verificarSequenciaTemps(i)) {
        for (int j = 0; j < NumeroEscenes * 2; j++) {
          TempsAcumulat[j] = V[j + 21];
          if (j == 0) {
            Parametres.tempsPeriodes[j] = Temps[j] = (uint32_t)TempsAcumulat[j] * 1000000UL;
          } else {
            Parametres.tempsPeriodes[j] = Temps[j] =
                (uint32_t)(TempsAcumulat[j] - TempsAcumulat[j - 1]) * 1000000UL;
          }
        }

        text1 = " ";
        tiempoTotalCiclo = 0;
        for (int k = 0; k < NumeroEscenes * 2; k++) tiempoTotalCiclo += Temps[k];
        V[15] = tiempoTotalCiclo / 1000000;

        markParamsDirty();
      } else {
        V[i + 21] = TempsAcumulat[i];
        text1 = "Error seqüencia";
      }
    }
  }
}

void Cicle() {
  GravacioIntervals();
  GestioCicles();
}

void actualitzarEstatEscenes() {
  V[18] = NumeroEscenes = Parametres.NumeroEscenes;
  num_periodes = NumeroEscenes * 2;
  EscenaActiva = Parametres.EscenaActiva;
}

// Inicialitza tots els canals des de la NVS ja carregada a canalsData[] i
// aplica l'escena actual (0 = primera escena).
void inicializarCanals() {
  apagarTotsElsCanals();
  for (int i = 0; i < numeroCanals; i++) {
    actualizarCanalFix(i, 0);
  }
}

void aplicarSelector(int estat) {
  for (int i = 0; i < numeroCanals; i++) {
    actualizarCanalFix(i, estat);
  }
}

void RecuperarValorsCanals() {
  V[1] = canalsData[Canal_1 - 1].valors[EscenaActiva - 1];
  V[2] = canalsData[Canal_2 - 1].valors[EscenaActiva - 1];
  V[3] = canalsData[Canal_3 - 1].valors[EscenaActiva - 1];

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

  V[18] = NumeroEscenes = Parametres.NumeroEscenes;
  actualitzarEstatEscenes();

  V[16] = Parametres.NivellVolum;
  NivellVolum = Parametres.NivellVolum;
  miReproductor->ajustarVolumen(NivellVolum);

  V[0] = Parametres.NumeroMusica;
  MusicaMP3 = Parametres.NumeroMusica;

  for (int i = 0; i < 8; i++) Temps[i] = Parametres.tempsPeriodes[i];

  tiempoTotalCiclo = 0;
  for (int i = 0; i < NumeroEscenes * 2; i++) tiempoTotalCiclo += Temps[i];
  V[15] = tiempoTotalCiclo / 1000000;

  V[21] = TempsAcumulat[0] = Temps[0] / 1000000;
  for (int i = 1; i < 8; i++) {
    V[i + 21] = TempsAcumulat[i] = TempsAcumulat[i - 1] + Temps[i] / 1000000;
  }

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
  if (V[1] != canalsData[Canal_1 - 1].valors[EscenaActiva - 1]) {
    guardarEnviarValor(Canal_1 - 1, EscenaActiva - 1, (int)V[1]);
  }
  if (V[2] != canalsData[Canal_2 - 1].valors[EscenaActiva - 1]) {
    guardarEnviarValor(Canal_2 - 1, EscenaActiva - 1, (int)V[2]);
  }
  if (V[3] != canalsData[Canal_3 - 1].valors[EscenaActiva - 1]) {
    guardarEnviarValor(Canal_3 - 1, EscenaActiva - 1, (int)V[3]);
  }

  if (V[35] != 0) {
    V[9] = EscenaActiva + V[35];
    if (V[9] < 1) V[9] = 1;
    // NumeroEscenes (no 4 fix): no es pot avançar més enllà de l'última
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

void performFactoryReset() {
  Parametres.EscenaActiva = 1;
  Parametres.NumeroEscenes = 4;
  Parametres.NumeroMusica = 0;
  Parametres.NivellVolum = 20;
  for (int i = 0; i < 8; i++) Parametres.tempsPeriodes[i] = 5000000UL;
  Parametres.NumeroCanals = DEFAULT_NUMERO_CANALS;
  saveParams();

  // memset ja deixa cada canal a valors=0 i transicions=LINEAL/0% (el
  // primer TipusTransicio de l'enum és LINEAL=0), no cal cap bucle a part.
  memset(canalsData, 0, sizeof(canalsData));
  for (int i = 0; i < CHANNEL_BUFFER_SIZE; i++) {
    valorActual[i] = 0;
  }
  markAllCanalsDirty();
  saveCanals();

  memset(channelNames, 0, sizeof(channelNames));
  pessebeName = "";
  descripcio = "";
  markAllNamesDirty();
  saveNames();

  memset(events, 0, sizeof(events));
  markEventsDirty();
  saveEvents();

  memset(dispositius, 0, sizeof(dispositius));
  memset(govern, 0, sizeof(govern));
  dispositiusPendents = 0xFFFFFFFFUL;
  governPendent = (1UL << CHANNEL_CHUNK_COUNT) - 1;
  saveXarxa();

  Serial.println(F("Reset de fàbrica complet."));

  InicialitzarPrograma();
}

void ConfiguracioParametres() {
  if (V[18] != NumeroEscenes) {
    Parametres.EscenaActiva = 1;
    for (int i = 0; i < 8; i++) Parametres.tempsPeriodes[i] = 5000000UL;
    NumeroEscenes = Parametres.NumeroEscenes = (int)V[18];

    actualitzarEstatEscenes();
    markParamsDirty();
    InicialitzarPrograma();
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

// V71: consulta o assignació de les 4 escenes I les 4 transicions PRÒPIES
// d'UN canal explícit. V72 (transicions globals) ha desaparegut — cada
// canal porta ara les seves pròpies, incloses aquí.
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

    CanalData &c = canalsData[channel - 1];
    for (int i = 0; i < 4; i++) {
      c.valors[i] = (uint8_t)constrain(fields[i], 0, 255);
    }
    for (int i = 0; i < 4; i++) {
      c.transicions[i].tipus = (TipusTransicio)constrain(fields[4 + i * 2], 0, 3);
      c.transicions[i].saltPercent = (uint8_t)constrain(fields[4 + i * 2 + 1], 0, 100);
    }
    if (EscenaActiva >= 1 && EscenaActiva <= 4) {
      valorActual[channel - 1] = c.valors[EscenaActiva - 1];
    }
    nom.toCharArray(channelNames[channel - 1], MAX_CHANNEL_NAME_LENGTH + 1);

    markCanalsDirty(channel - 1);
    markNamesDirty(channel - 1);

    // Si el canal assignat és un dels 3 actualment seleccionats als
    // sliders (Canal_1/2/3), V[1-3] queda desactualitzat — i Escenes(), que
    // segueix corrent contínuament mentre V[50]==4 (aquesta pantalla hi és
    // mapejada), detectaria V[1] com "l'usuari ha mogut l'slider" i
    // sobreescriuria el valor que acabem d'importar amb l'antic. Mateix bug
    // (i mateixa solució) que ARDMX4.ino's handleChannelBulk() amb V63.
    RecuperarValorsCanals();
  }

  const CanalData &c = canalsData[channel - 1];
  String reply = String(c.valors[0]) + "|" + String(c.valors[1]) + "|" +
                 String(c.valors[2]) + "|" + String(c.valors[3]);
  for (int i = 0; i < 4; i++) {
    reply += "|" + String((int)c.transicions[i].tipus) + "|" + String(c.transicions[i].saltPercent);
  }
  reply += "|" + String(channelNames[channel - 1]);
  replyText(71, reply.c_str());
}

// V79 (v3): assigna els valors de canals consecutius en una escena. Vegeu el
// mapa de V[] a la capçalera. Tot o res: si alguna dada no és bona, no es
// desa cap valor.
constexpr int MAX_VALORS_V79 = 16;

// Enter sense signe i sense res més; -1 si no ho és. String::toInt() tornaria
// 0 per a un text buit o dolent, i aquí un 0 apagaria un llum.
int llegirEnter(const String &text) {
  if (text.length() == 0 || text.length() > 3) return -1;
  int n = 0;
  for (unsigned int i = 0; i < text.length(); i++) {
    const char c = text.charAt(i);
    if (c < '0' || c > '9') return -1;
    n = n * 10 + (c - '0');
  }
  return n;
}

void handleChannelValues(const String &rawInput) {
  int camps[2 + MAX_VALORS_V79];
  int n = 0;
  int inici = 0;
  bool be = true;
  while (be) {
    const int p = rawInput.indexOf('|', inici);
    const String camp = (p == -1) ? rawInput.substring(inici) : rawInput.substring(inici, p);
    if (n >= 2 + MAX_VALORS_V79) {
      be = false;
      break;
    }
    camps[n] = llegirEnter(camp);
    if (camps[n] < 0) be = false;
    if (n >= 2 && camps[n] > 255) be = false;
    n++;
    if (p == -1) break;
    inici = p + 1;
  }

  const int quants = n - 2;
  if (!be || quants < 1 || camps[0] < 1 || camps[0] + quants - 1 > numeroCanals ||
      camps[1] < 1 || camps[1] > 4) {
    replyText(79, "ERROR");
    return;
  }

  const int primer0 = camps[0] - 1;
  const int escenaIndex = camps[1] - 1;
  bool tocaSliders = false;
  for (int k = 0; k < quants; k++) {
    const int i = primer0 + k;
    canalsData[i].valors[escenaIndex] = (uint8_t)camps[2 + k];
    if (escenaIndex == EscenaActiva - 1) enviarCanalEscena(i, escenaIndex);
    markCanalsDirty(i);
    if (i + 1 >= Canal_1 && i + 1 <= Canal_3) tocaSliders = true;
  }
  // Mateix motiu que a handleChannelBulk(): si no es refresca V[1-3],
  // Escenes() hi veuria un slider mogut i tornaria a posar el valor antic.
  if (tocaSliders) RecuperarValorsCanals();

  String reply = String(camps[0]) + "|" + String(camps[1]);
  for (int k = 0; k < quants; k++) {
    reply += "|" + String((int)canalsData[primer0 + k].valors[escenaIndex]);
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
//   V82=n|e|escena                    -> "n|e|escena|R:255|G:0|B:40"
//   V82=n|e|escena|R:255|G:0          -> canvia aquests atributs. Si és
//                                        l'escena activa, es veu a l'instant
//
// Tot el que assigna respon igual que la consulta, amb el que ha quedat
// desat. Si alguna dada no és bona no es canvia res i respon "ERROR|motiu".
//
// Canviar l'adreça d'un dispositiu se n'emporta els elements, els noms, els
// valors i les transicions. Els events (V77) van per número de canal i no es
// mouen.
// ---------------------------------------------------------------------------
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

// Marca un tros sencer de canals com a pendent de desar, sense passar per
// markCanalsDirty()/markNamesDirty() canal a canal (escriuen pel port sèrie).
void marcaCanalsPendents(int primer0, int quants) {
  if (quants < 1) return;
  for (int t = primer0 / CHANNEL_CHUNK_SIZE; t <= (primer0 + quants - 1) / CHANNEL_CHUNK_SIZE; t++) {
    canalsChunkDirty[t] = true;
    namesChunkDirty[t] = true;
    governPendent |= 1UL << t;
  }
  canalsDirty = true;
  namesDirty = true;
  lastChangeMillis = millis();
}

void mostraEscenaActiva(int primer0, int quants) {
  for (int i = primer0; i < primer0 + quants; i++) enviarCanalEscena(i, EscenaActiva - 1);
  RecuperarValorsCanals();  // els sliders v2 poden mirar aquests canals
}

void buidaCanals(int primer0, int quants) {
  if (quants < 1) return;
  memset(&canalsData[primer0], 0, quants * sizeof(CanalData));
  memset(&govern[primer0], 0, quants * sizeof(GovernCanal));
  memset(&channelNames[primer0], 0, quants * sizeof(channelNames[0]));
  marcaCanalsPendents(primer0, quants);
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
      const int primer0 = d.adreca - 1;
      const int canals = d.canals;
      buidaCanals(primer0, canals);
      memset(&d, 0, sizeof(d));
      dispositiusPendents |= 1UL << (n - 1);
      mostraEscenaActiva(primer0, canals);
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

  if (d.adreca > 0) {
    const int vell0 = d.adreca - 1;
    const int nou0 = adreca - 1;
    const int comuns = min((int)d.canals, canals);
    if (canals < d.canals) {
      buidaCanals(vell0 + canals, d.canals - canals);
      mostraEscenaActiva(vell0 + canals, d.canals - canals);
    }
    if (nou0 != vell0) {
      // memmove: els dos blocs es poden trepitjar (moure un sol canal).
      memmove(&canalsData[nou0], &canalsData[vell0], comuns * sizeof(CanalData));
      memmove(&govern[nou0], &govern[vell0], comuns * sizeof(GovernCanal));
      memmove(&channelNames[nou0], &channelNames[vell0], comuns * sizeof(channelNames[0]));
      marcaCanalsPendents(nou0, comuns);
      // El que queda enrere i no és del bloc nou, es buida.
      for (int i = vell0; i < vell0 + comuns; i++) {
        if (i < nou0 || i >= nou0 + comuns) buidaCanals(i, 1);
      }
      mostraEscenaActiva(vell0, comuns);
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
  mostraEscenaActiva(adreca - 1, canals);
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
  int primer0 = MAX_CANALS;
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
    primer0 = min(primer0, base0 + canals[k] - 1);
  }

  for (int i = base0; i < base0 + d.canals; i++) {
    if (govern[i].dispositiu != n || govern[i].element != e) continue;
    memset(&govern[i], 0, sizeof(GovernCanal));
    memset(channelNames[i], 0, sizeof(channelNames[i]));
  }
  for (int k = 0; k < quantsAtributs; k++) {
    GovernCanal &g = govern[base0 + canals[k] - 1];
    g.dispositiu = n;
    g.element = e;
    g.atribut = atributs[k];
    memset(channelNames[base0 + canals[k] - 1], 0, sizeof(channelNames[0]));
  }
  if (quantsAtributs > 0) {
    sanitizeText(camps[2], MAX_CHANNEL_NAME_LENGTH)
        .toCharArray(channelNames[primer0], MAX_CHANNEL_NAME_LENGTH + 1);
  }
  marcaCanalsPendents(base0, d.canals);
  responElement(n, e);
}

void handleEstatElement(const String &rawInput) {
  String camps[MAX_CAMPS_XARXA];
  const int quants = separaCamps(rawInput, camps, MAX_CAMPS_XARXA);
  const int n = quants >= 3 ? llegirEnter(camps[0]) : -1;
  const int e = quants >= 3 ? llegirEnter(camps[1]) : -1;
  const int escena = quants >= 3 ? llegirEnter(camps[2]) : -1;
  if (n < 1 || n > MAX_DISPOSITIUS || dispositius[n - 1].adreca == 0) {
    replyError(82, "dispositiu");
    return;
  }
  if (e < 1 || e > 255 || primerCanalElement(n, e) < 0) {
    replyError(82, "element");
    return;
  }
  if (escena < 1 || escena > 4) {
    replyError(82, "escena");
    return;
  }

  const int base0 = dispositius[n - 1].adreca - 1;
  const int fi0 = base0 + dispositius[n - 1].canals;
  int canal0[MAX_CAMPS_XARXA];
  int valors[MAX_CAMPS_XARXA];
  for (int k = 3; k < quants; k++) {
    char atribut;
    if (!llegirAtribut(camps[k], atribut, valors[k]) || valors[k] > 255) {
      replyError(82, "atribut");
      return;
    }
    canal0[k] = -1;
    for (int i = base0; i < fi0 && canal0[k] < 0; i++) {
      if (govern[i].dispositiu == n && govern[i].element == e && govern[i].atribut == atribut) {
        canal0[k] = i;
      }
    }
    if (canal0[k] < 0) {
      replyError(82, "atribut");
      return;
    }
  }
  for (int k = 3; k < quants; k++) {
    canalsData[canal0[k]].valors[escena - 1] = (uint8_t)valors[k];
    canalsChunkDirty[canal0[k] / CHANNEL_CHUNK_SIZE] = true;
    if (escena == EscenaActiva) enviarCanalEscena(canal0[k], escena - 1);
  }
  if (quants > 3) {
    canalsDirty = true;
    lastChangeMillis = millis();
    RecuperarValorsCanals();
  }

  String reply = String(n) + "|" + String(e) + "|" + String(escena);
  for (int i = base0; i < fi0; i++) {
    if (govern[i].dispositiu != n || govern[i].element != e) continue;
    reply += "|";
    reply += govern[i].atribut;
    reply += ":" + String((int)canalsData[i].valors[escena - 1]);
  }
  replyText(82, reply.c_str());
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
// handleWrite() i es toca tot l'estat global (V[], canalsData...), mai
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

  loadParams();
  loadCanals();
  loadNames();
  loadEvents();
  loadXarxa();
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

  switch (EstatSelector) {
    case 1:
      NouCicle();
      break;
    case 2:
      aplicarSelector(1);
      break;
    case 3:
      aplicarSelector(1);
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

  // Detectar canvi de selector principal (V11)
  if (V[11] != EstatSelector) {
    Parametres.EstatSelector = EstatSelector = (int)V[11];
    V[10] = 0;

    PararReproduccio();
    markParamsDirty();

    switch (EstatSelector) {
      case 1:
        NouCicle();
        break;
      case 2:
        aplicarSelector(1);
        break;
      case 3:
        aplicarSelector(1);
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

  if (EstatSelector == 1 && NumeroEscenes == 1) {
    V[11] = 3;
  }

  if (EstatSelector == 1 && NumeroEscenes != 1) {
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

    if (cicloEnCurso) {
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
    // canalsData/DMX fins que l'usuari tornava a la pantalla de Canals
    // (que sí crida Escenes()). Ja hi era al firmware clàssic
    // (ARDMX4.ino), es va perdre en portar el codi aquí.
    if (V[50] == 5 || V[50] == 8) Escenes();

    if (cicloEnCurso && EstatPlay == "Play") {
      AvancarCicleSiCal();
    }
  }

  // Desats amb debounce — com a màxim UN per volta (else if): cada desat ja
  // bloqueja loop()/DMX uns ms mentre escriu a flash, i com que
  // paramsDirty/canalsDirty/namesDirty comparteixen el mateix
  // lastChangeMillis, més d'un podia arribar dirty alhora (p.ex. V71 marca
  // canalsDirty i namesDirty juntes) i apilar-se en un sol bloqueig llarg
  // dins la mateixa volta — mateix motiu que a ardmx-one-firmware.
  if (paramsDirty && millis() - lastChangeMillis > SAVE_DEBOUNCE_MS) {
    saveParams();
  } else if (canalsDirty && millis() - lastChangeMillis > SAVE_DEBOUNCE_MS) {
    saveCanals();
  } else if (namesDirty && millis() - lastChangeMillis > SAVE_DEBOUNCE_MS) {
    saveNames();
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
