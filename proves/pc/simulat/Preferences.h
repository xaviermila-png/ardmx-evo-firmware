#pragma once
#include <map>
#include "Arduino.h"
typedef std::map<std::string, std::string> Zona;
extern std::map<std::string, Zona> nvs;  // "nvs" (antiga) i "nvs3"
void escrita(const std::string &zona);   // compta escriptures i simula talls de corrent
bool zonaBona(const std::string &zona);

class Preferences {
  std::string z;
  bool oberta = false, lectura = false;
  size_t posa(const char *k, const void *d, size_t n) {
    if (!oberta || lectura) return 0;
    nvs[z][k] = std::string((const char *)d, n);
    escrita(z);
    return n;
  }
 public:
  bool begin(const char *, bool nomesLectura = false, const char *particio = nullptr) {
    if (oberta) { fprintf(stderr, "begin() sense end()\n"); exit(9); }
    z = particio ? particio : "nvs";
    if (!zonaBona(z) || (nomesLectura && nvs[z].empty())) return false;
    lectura = nomesLectura;
    return oberta = true;
  }
  void end() { oberta = false; }
  bool isKey(const char *k) { return oberta && nvs[z].count(k); }
  bool remove(const char *k) { if (!isKey(k) || lectura) return false; nvs[z].erase(k); escrita(z); return true; }
  size_t putBytes(const char *k, const void *d, size_t n) { return posa(k, d, n); }
  size_t getBytesLength(const char *k) { return isKey(k) ? nvs[z][k].size() : 0; }
  size_t getBytes(const char *k, void *d, size_t n) {
    if (!isKey(k) || nvs[z][k].size() > n) return 0;
    memcpy(d, nvs[z][k].data(), nvs[z][k].size());
    return nvs[z][k].size();
  }
  size_t putString(const char *k, const String &v) { posa(k, v.c_str(), v.length()); return v.length(); }
  String getString(const char *k, const char *def) { return isKey(k) ? String(nvs[z][k]) : String(def); }
  size_t putUChar(const char *k, uint8_t v) { return posa(k, &v, 1); }
  uint8_t getUChar(const char *k, uint8_t def) { return isKey(k) ? (uint8_t)nvs[z][k][0] : def; }
};
