#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>
enum { DFPlayerCardOnline, DFPlayerUSBOnline, DFPlayerUSBInserted, DFPlayerCardUSBOnline, DFPlayerUSBRemoved, DFPlayerPlayFinished, DFPlayerFeedBack };
// Reproductor simulat, amb la variable MUSICA (sense, no n'hi ha):
//   cap        no n'hi ha, i les ordres sense resposta fan esperar mig segon
//   1          va bé (ja tenia corrent)
//   fred       s'engega alhora que l'EVO: si rep un reset durant els primers
//              4 s, contesta però no toca res fins a un altre reset
//   encallat   no toca fins al segon reset, encara que el primer arribi tard
//   mai        contesta sempre i no toca mai
//   clon       toca, però no contesta mai si està tocant
//   curta      les cançons duren 2 s
//   lent       no contesta els resets dels primers 20 s
// S'apunta cada ordre que rep, i "sona" diu si ara se sent alguna cosa.
inline std::string ordresMusica;
struct DFRobotDFPlayerMini {
  struct Missatge { uint64_t quan; uint8_t tipus, ordre; uint16_t valor; };
  std::string com = getenv("MUSICA") ? getenv("MUSICA") : "";
  std::deque<Missatge> cua;
  uint8_t tipus = 0, ordre = 0;
  uint16_t valor = 0;
  const bool nHiHa = com != "" && com != "cap";
  bool _isSending = false, encallat = false;
  int resets = 0, estatAra = 0;  // 0 aturat, 1 tocant, 2 pausa
  uint64_t tocaDesDe = 0;
  static inline DFRobotDFPlayerMini *ell = nullptr;

  DFRobotDFPlayerMini() {
    ell = this;
    if (com == "fred") cua.push_back({1500000, DFPlayerUSBOnline, 0x3F, 1});  // avís espontani
  }
  void apunta(const std::string &o) { if (nHiHa) ordresMusica += o + " "; }
  void envia() {  // la llibreria espera mig segon si l'última ordre no va tenir resposta
    if (_isSending) rellotgeUs += 500000;
    _isSending = com == "cap";
  }
  void passaTemps() {
    if (com == "curta" && estatAra == 1 && rellotgeUs - tocaDesDe >= 2000000) {
      estatAra = 0;
      cua.push_back({rellotgeUs, DFPlayerPlayFinished, 0x3D, 1});
    }
    while (serieEscrit.size() >= 10) {
      const std::string t = serieEscrit.substr(0, 10);
      serieEscrit.erase(0, 10);
      int suma = 0;
      for (int i = 1; i < 7; i++) suma += (uint8_t)t[i];
      if ((uint8_t)t[0] != 0x7E || (uint8_t)t[9] != 0xEF || ((-suma) & 0xFFFF) != (((uint8_t)t[7] << 8) | (uint8_t)t[8])) {
        apunta("TRAMA-DOLENTA");
      } else if ((uint8_t)t[3] == 0x42 && nHiHa && com != "clon") {
        cua.push_back({rellotgeUs + 30000, DFPlayerFeedBack, 0x42, (uint16_t)(0x100 + estatAra)});
      }
    }
  }
  bool begin(HardwareSerial &, bool = true, bool doReset = true) {
    if (doReset && nHiHa) {
      rep_reset();
      rellotgeUs += 900000;
    }
    return !doReset || nHiHa;
  }
  bool available() {
    passaTemps();
    if (cua.empty() || cua.front().quan > rellotgeUs) return false;
    tipus = cua.front().tipus; ordre = cua.front().ordre; valor = cua.front().valor;
    cua.pop_front();
    return true;
  }
  uint8_t readType() { return tipus; }
  uint8_t readCommand() { return ordre; }
  uint16_t read() { return valor; }
  void volume(int v) { envia(); if (getenv("VOLUM")) apunta("volum" + std::to_string(v)); }
  void play(int n) {
    envia();
    apunta("toca" + std::to_string(n));
    if (!encallat && nHiHa) { estatAra = 1; tocaDesDe = rellotgeUs; }
  }
  void pause() { envia(); apunta("pausa"); if (estatAra == 1) estatAra = 2; }
  void start() { envia(); apunta("segueix"); if (!encallat) estatAra = 1; }
  void stop() { envia(); apunta("atura"); estatAra = 0; }
  void rep_reset() {
    resets++;
    if (getenv("RESETS")) apunta("reset");
    estatAra = 0;
    encallat = com == "mai" || (com == "encallat" && resets < 2) || (com == "fred" && rellotgeUs < 4000000);
  }
  void reset() {
    envia();
    if (!nHiHa) return;
    rep_reset();
    if (com != "lent" || rellotgeUs > 20000000) cua.push_back({rellotgeUs + 900000, DFPlayerUSBOnline, 0x3F, 1});
  }
  void advertise(int n) { envia(); apunta("so" + std::to_string(n)); }
  void stopAdvertise() { envia(); apunta("fi-so"); }
};
