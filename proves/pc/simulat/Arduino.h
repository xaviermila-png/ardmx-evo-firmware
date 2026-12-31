// Arduino, ESP-IDF i NVS simulats, just el que fa servir main.cpp.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
using std::max;
using std::min;

extern uint64_t rellotgeUs;  // el rellotge només avança quan ho diu la prova
inline int64_t esp_timer_get_time() { return (int64_t)rellotgeUs; }
inline uint32_t micros() { return (uint32_t)rellotgeUs; }
inline uint32_t millis() { return (uint32_t)(rellotgeUs / 1000); }
inline void delay(uint32_t ms) { rellotgeUs += ms * 1000ULL; }

#define F(x) x
#define constrain(v, a, b) ((v) < (a) ? (a) : ((v) > (b) ? (b) : (v)))
#define SET_LOOP_TASK_STACK_SIZE(x)
enum { LOW, HIGH, INPUT_PULLUP, OUTPUT, SERIAL_8N1 };
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}
inline int polsador = HIGH;  // LOW = premut
inline int digitalRead(int) { return polsador; }
inline bool isDigit(char c) { return c >= '0' && c <= '9'; }
inline bool isAlphaNumeric(char c) { return isDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

class String {
  std::string s;
 public:
  String(const char *t = "") : s(t) {}
  String(const std::string &t) : s(t) {}
  explicit String(char c) : s(1, c) {}
  explicit String(int n) : s(std::to_string(n)) {}
  explicit String(unsigned n) : s(std::to_string(n)) {}
  explicit String(long n) : s(std::to_string(n)) {}
  explicit String(float v, int d) { char b[48]; snprintf(b, sizeof b, "%.*f", d, v); s = b; }
  unsigned length() const { return (unsigned)s.size(); }
  char charAt(unsigned i) const { return i < s.size() ? s[i] : 0; }
  char operator[](unsigned i) const { return charAt(i); }
  const char *c_str() const { return s.c_str(); }
  int indexOf(char c, int des = 0) const { auto p = s.find(c, des); return p == s.npos ? -1 : (int)p; }
  bool startsWith(const char *p) const { return s.rfind(p, 0) == 0; }
  String substring(int a) const { return a >= (int)s.size() ? String() : String(s.substr(a)); }
  String substring(int a, int b) const { return a >= (int)s.size() ? String() : String(s.substr(a, b - a)); }
  long toInt() const { return atol(s.c_str()); }
  float toFloat() const { return (float)atof(s.c_str()); }
  void toCharArray(char *d, unsigned n) const { if (n) { strncpy(d, s.c_str(), n - 1); d[n - 1] = 0; } }
  String &operator+=(const String &o) { s += o.s; return *this; }
  String &operator+=(const char *o) { s += o; return *this; }
  String &operator+=(char c) { s += c; return *this; }
  String &operator+=(int n) { s += std::to_string(n); return *this; }
  bool operator==(const char *o) const { return s == o; }
  bool operator==(const String &o) const { return s == o.s; }
  friend String operator+(const String &a, const String &b) { return String(a.s + b.s); }
  friend String operator+(const String &a, const char *b) { return String(a.s + b); }
  friend String operator+(const char *a, const String &b) { return String(a + b.s); }
};

struct SerieSimulada {
  bool mostra = getenv("SERIE") != nullptr;
  void begin(int) {}
  template <class T> void print(T) {}
  void println(const char *t) { if (mostra) fprintf(stderr, "%s\n", t); }
  void println(int) {}
  template <class... A> void printf(const char *f, A... a) { if (mostra) fprintf(stderr, f, a...); }
};
extern SerieSimulada Serial;
inline std::string serieEscrit;  // el que s'envia al reproductor sense la llibreria
struct HardwareSerial {
  HardwareSerial(int) {}
  void begin(int, int, int, int) {}
  void write(const uint8_t *d, size_t n) { serieEscrit.append((const char *)d, n); }
};

typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1 };
esp_err_t nvs_flash_init_partition(const char *);
esp_err_t nvs_flash_deinit_partition(const char *);
esp_err_t nvs_flash_erase_partition(const char *);
esp_err_t nvs_flash_erase();
