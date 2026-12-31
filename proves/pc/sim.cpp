// Executa un main.cpp sencer al PC, amb maquinari i rellotge simulats.
//   sim <fitxer nvs>   ordres per l'entrada estàndard, una per línia:
//     tx <trama>            envia !Vxx=...$ i n'escriu la resposta
//     run <us> <min> <max>  loop() durant <us>, amb voltes de min a max us
//     val <a> <b>           valors DMX dels canals a..b
//     dmx <a> <b>           el que surt pel DMX als canals a..b
//     ble <0|1>             talla o torna la connexió
//     pin <0|1>             prem (0) o deixa anar (1) el polsador
//     musica                ordres rebudes pel reproductor des de l'última consulta
//     sona                  1 si el reproductor simulat està tocant
//     hora                  rellotge simulat, en us des de l'arrencada
//     paquets               mida de cada paquet de l'última resposta
//     traca <canal> <us> <min> <max>   "t:valor" cada cop que canvia el canal
//     corbes                empremta de interpolar() per a cada percentatge
//     separa                comprova separar color i intensitat (totes les combinacions)
//     zona <nom>            empremta d'una zona NVS
//     fi                    desa la NVS i surt
// Variables: TALL=n (talla el corrent a la n-èsima escriptura a nvs3),
// MUSICA=com va el reproductor (vegeu simulat/DFRobotDFPlayerMini.h), MTU=n, NVS3=corrupta|morta, RELLOTGE=us inicials, LLAVOR=n.
#include FIRMWARE
#include <iostream>
#include <map>
#include <random>
#include <sstream>

uint64_t rellotgeUs = 0;
std::string rebut;
std::vector<int> paquets;
unsigned char dmxSortit[513];
SerieSimulada Serial;
EspSimulat ESP;
std::map<std::string, Zona> nvs;
static std::string fitxer, modeNvs3;
static int tall = 0, escrites3 = 0, escritesAntiga = 0;

static void desaNvs() {
  FILE *f = fopen(fitxer.c_str(), "wb");
  for (auto &z : nvs)
    for (auto &k : z.second) {
      fprintf(f, "%s %s %u\n", z.first.c_str(), k.first.c_str(), (unsigned)k.second.size());
      fwrite(k.second.data(), 1, k.second.size(), f);
    }
  fclose(f);
}
static void llegeixNvs() {
  FILE *f = fopen(fitxer.c_str(), "rb");
  if (!f) return;
  char z[32], k[32];
  unsigned n;
  while (fscanf(f, "%31s %31s %u", z, k, &n) == 3) {
    fgetc(f);
    std::string d(n, 0);
    if (n) fread(&d[0], 1, n, f);
    nvs[z][k] = d;
  }
  fclose(f);
}
void escrita(const std::string &z) {
  if (z == "nvs") { escritesAntiga++; return; }
  if (++escrites3 == tall) { desaNvs(); std::cout << "TALL" << std::endl; _exit(0); }
}
bool zonaBona(const std::string &z) { return z != "nvs3" || modeNvs3.empty(); }
esp_err_t nvs_flash_init_partition(const char *z) { return zonaBona(z) ? ESP_OK : ESP_FAIL; }
esp_err_t nvs_flash_deinit_partition(const char *) { return ESP_OK; }
esp_err_t nvs_flash_erase_partition(const char *z) {
  if (std::string(z) != "nvs3") { std::cout << "ESBORRADA LA ZONA ANTIGA" << std::endl; exit(8); }
  if (modeNvs3 == "morta") return ESP_FAIL;
  modeNvs3.clear();
  nvs["nvs3"].clear();
  return ESP_OK;
}
esp_err_t nvs_flash_erase() { return nvs_flash_erase_partition("nvs"); }

static std::mt19937 atzar;
static void volta(int a, int b) {
  loop();
  rellotgeUs += a + (b > a ? atzar() % (b - a + 1) : 0);
}
static uint32_t fnv(uint32_t h, uint8_t b) { return (h ^ b) * 16777619u; }

int main(int argc, char **argv) {
  fitxer = argv[1];
  if (getenv("TALL")) tall = atoi(getenv("TALL"));
  if (getenv("NVS3")) modeNvs3 = getenv("NVS3");
  if (getenv("RELLOTGE")) rellotgeUs = strtoull(getenv("RELLOTGE"), 0, 10);
  if (getenv("LLAVOR")) atzar.seed(atoi(getenv("LLAVOR")));
  llegeixNvs();
  setup();
  bleClientConnected = true;
  std::string linia;
  while (std::getline(std::cin, linia)) {
    std::istringstream e(linia);
    std::string o;
    e >> o;
    if (o == "tx") {
      rebut.clear();
      paquets.clear();
      for (char c : linia.substr(3)) feedByte(c);
      std::cout << rebut;
    } else if (o == "run") {
      uint64_t us; int a, b;
      e >> us >> a >> b;
      for (const uint64_t fi = rellotgeUs + us; rellotgeUs < fi;) volta(a, b);
    } else if (o == "val") {
      int a, b;
      e >> a >> b;
      for (int i = a; i <= b; i++) std::cout << (int)valorActual[i - 1] << (i < b ? "," : "");
    } else if (o == "dmx") {
      int a, b;
      e >> a >> b;
      for (int i = a; i <= b; i++) std::cout << (int)dmxSortit[i] << (i < b ? "," : "");
    } else if (o == "ble") {
      int si;
      e >> si;
      bleClientConnected = si;
    } else if (o == "hora") {
      std::cout << rellotgeUs;
    } else if (o == "pin") {
      e >> polsador;
    } else if (o == "musica") {
      std::cout << ordresMusica;
      ordresMusica.clear();
    } else if (o == "sona") {
      std::cout << (DFRobotDFPlayerMini::ell->estatAra == 1);
    } else if (o == "paquets") {
      for (int n : paquets) std::cout << n << " ";
    } else if (o == "traca") {
      int c, a, b; uint64_t us;
      e >> c >> us >> a >> b;
      const uint64_t inici = rellotgeUs;
      int ultim = -1;
      while (rellotgeUs < inici + us) {
        const uint64_t t = rellotgeUs - inici;
        volta(a, b);
        if ((int)valorActual[c - 1] != ultim) std::cout << t << ":" << (ultim = (int)valorActual[c - 1]) << " ";
      }
    } else if (o == "corbes") {
      for (int tipus = 0; tipus < 4; tipus++)
        for (int salt = 0; salt <= (tipus == 1 ? 100 : 0); salt++) {
          uint32_t h = 2166136261u;
          for (int t = 0; t <= 1000; t++)
            for (int a = 0; a < 256; a += tipus == 1 ? 51 : 1)
              for (int b = 0; b < 256; b += tipus == 1 ? 51 : 1) {
#ifdef NOVA
                Transicio tr;
                tr.tipus = tipus;
                tr.inici = tipus == 1 ? salt : 0;
                tr.fi = tipus == 1 ? salt : 100;
                h = fnv(h, interpolar(a, b, t * 100, tr));
#else
                h = fnv(h, interpolar(a, b, t, (TipusTransicio)tipus, salt));
#endif
              }
          std::cout << h << " ";
        }
    } else if (o == "separa") {
#ifdef NOVA
      // Cada canal depèn només del seu valor i del màxim: provar totes les
      // parelles (valor, màxim) a cada posició cobreix totes les combinacions
      // de R, G, B i W.
      CanalsElement el = {{0, 1, 2, 3}, {'R', 'G', 'B', 'W'}, 4, true};
      long errors = 0, n = 0;
      for (int maxim = 0; maxim < 256; maxim++)
        for (int v = 0; v <= maxim; v++)
          for (int pos = 0; pos < 4; pos++)
            for (int w = 0; w < 4; w++) {  // qui porta el màxim
              if (w == pos) continue;
              uint8_t f[4] = {(uint8_t)v, (uint8_t)v, (uint8_t)v, (uint8_t)v};
              f[w] = maxim;
              separaColor(el, f, 0);
              for (int k = 0; k < 4; k++) errors += valorFinal(k, 0) != f[k];
              errors += valorsCanal[0].intensitat[0] != maxim;
              n++;
            }
      std::cout << n << " " << errors;
#endif
    } else if (o == "zona") {
      std::string z;
      e >> z;
      uint32_t h = 2166136261u;
      for (auto &k : nvs[z]) {
        for (char c : k.first + "=" + k.second) h = fnv(h, c);
      }
      std::cout << nvs[z].size() << " " << h << " " << escritesAntiga;
    } else if (o == "fi") {
      desaNvs();
      std::cout << std::endl;
      return 0;
    }
    std::cout << std::endl;
  }
}
