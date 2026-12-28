#pragma once
#include <cstdlib>
#include <string>
#include <vector>
typedef void *QueueHandle_t;
enum { BLE_HS_CONN_HANDLE_NONE = 0xffff, pdTRUE = 1 };
inline QueueHandle_t xQueueCreate(int, int) { return nullptr; }
inline int xQueueReceive(QueueHandle_t, void *, int) { return 0; }
inline int xQueueSend(QueueHandle_t, const void *, int) { return 1; }
namespace NIMBLE_PROPERTY { enum { WRITE = 1, WRITE_NR = 2, NOTIFY = 4 }; }
struct ble_gap_conn_desc { uint16_t conn_handle; };
extern std::string rebut;  // el que l'EVO envia al mòbil
extern std::vector<int> paquets;  // mida de cada paquet enviat
struct NimBLECharacteristic;
struct NimBLECharacteristicCallbacks { virtual void onWrite(NimBLECharacteristic *, ble_gap_conn_desc *) {} };
struct NimBLECharacteristic {
  std::string v;
  std::string getValue() { return v; }
  void setValue(const uint8_t *d, size_t n) { v.assign((const char *)d, n); }
  void notify() { paquets.push_back((int)v.size()); rebut += v; }
  void setCallbacks(NimBLECharacteristicCallbacks *) {}
};
struct NimBLEService {
  NimBLECharacteristic *createCharacteristic(const char *, int) { return new NimBLECharacteristic; }
  void start() {}
};
struct NimBLEServer;
struct NimBLEServerCallbacks {
  virtual void onConnect(NimBLEServer *, ble_gap_conn_desc *) {}
  virtual void onDisconnect(NimBLEServer *, ble_gap_conn_desc *) {}
};
struct NimBLEServer {
  uint16_t getPeerMTU(int) { return getenv("MTU") ? atoi(getenv("MTU")) : 247; }
  void setCallbacks(NimBLEServerCallbacks *) {}
  NimBLEService *createService(const char *) { return new NimBLEService; }
};
struct NimBLEAdvertising { void addServiceUUID(const char *) {} void start() {} };
struct NimBLEDevice {
  static void init(const char *) {}
  static void setMTU(int) {}
  static NimBLEServer *createServer() { return new NimBLEServer; }
  static NimBLEAdvertising *getAdvertising() { return new NimBLEAdvertising; }
  static void startAdvertising() {}
};
struct EspSimulat { void restart() { exit(0); } };
extern EspSimulat ESP;
