#pragma once
#include <cstring>
typedef int dmx_port_t;
enum { DMX_NUM_1 = 1, DMX_PACKET_SIZE = 513 };
struct dmx_config_t { int x; };
struct dmx_personality_t { int x; };
#define DMX_CONFIG_DEFAULT {0}
inline void dmx_driver_install(int, dmx_config_t *, dmx_personality_t *, int) {}
inline void dmx_set_pin(int, int, int, int) {}
extern unsigned char dmxSortit[513];  // l'últim que ha sortit pel DMX
inline void dmx_write(int, const void *d, int n) { memcpy(dmxSortit, d, n); }
inline void dmx_send_num(int, int) {}
