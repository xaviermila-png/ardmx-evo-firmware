#pragma once
#include <cstdlib>
#include <string>
enum { DFPlayerCardOnline, DFPlayerUSBOnline, DFPlayerUSBInserted, DFPlayerCardUSBOnline, DFPlayerUSBRemoved };
// Amb la variable MUSICA hi ha reproductor, i s'apunta cada ordre que rep.
inline std::string ordresMusica;
struct DFRobotDFPlayerMini {
  void apunta(const std::string &o) { ordresMusica += o + " "; }
  bool begin(HardwareSerial &) { return getenv("MUSICA") != nullptr; }
  bool available() { return false; }
  uint8_t readType() { return 0; }
  void volume(int) {}
  void play(int n) { apunta("toca" + std::to_string(n)); }
  void pause() { apunta("pausa"); }
  void start() { apunta("segueix"); }
  void stop() { apunta("atura"); }
  void reset() {}
  void advertise(int n) { apunta("so" + std::to_string(n)); }
  void stopAdvertise() { apunta("fi-so"); }
};
