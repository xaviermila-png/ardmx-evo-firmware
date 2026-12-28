#pragma once
enum { DFPlayerCardOnline, DFPlayerUSBOnline, DFPlayerUSBInserted, DFPlayerCardUSBOnline, DFPlayerUSBRemoved };
struct DFRobotDFPlayerMini {
  bool begin(HardwareSerial &) { return false; }
  bool available() { return false; }
  uint8_t readType() { return 0; }
  void volume(int) {}
  void play(int) {}
  void pause() {}
  void start() {}
  void stop() {}
  void reset() {}
  void advertise(int) {}
  void stopAdvertise() {}
};
