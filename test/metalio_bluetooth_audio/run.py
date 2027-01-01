#!/usr/bin/env python3
from pathlib import Path
import subprocess
import tempfile
root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix='inx-bt-audio-') as directory:
    binary = str(Path(directory) / 'protocol')
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1',
                    '-I' + str(root / 'src'), str(Path(__file__).with_name('test_protocol.cpp')),
                    '-o', binary], check=True)
    subprocess.run([binary], check=True)
    # Run the actual app controller and SDK I2S handoff with mock peripherals.
    stub = Path(directory) / 'stubs'
    (stub / 'driver').mkdir(parents=True)
    (stub / 'Arduino.h').write_text('''#pragma once
#include <cstdint>
inline uint32_t fakeNow = 0;
inline uint32_t millis() { return fakeNow; }
inline void delay(unsigned ms) { fakeNow += ms; }
''')
    (stub / 'BoardConfig.h').write_text('''#pragma once
#include <Arduino.h>
namespace BoardConfig {
struct Audio { int bclk=42, lrclk=43, dout=44; };
struct Config { Audio audio; };
inline Config ACTIVE;
}
inline bool ampEnabled = false;
namespace freeink { namespace metalioplus {
constexpr unsigned PIN_AMP_ENABLE = 4;
inline bool ensureBooted() { return true; }
inline bool setOutput(unsigned pin, bool enabled) { if (pin == PIN_AMP_ENABLE) ampEnabled = enabled; return true; }
}}
''')
    (stub / 'HardwareSerial.h').write_text('''#pragma once
#include <cstddef>
#include <cstring>
#include <string>
#include <cassert>
#define SERIAL_8N1 0
inline std::string uartCommands, uartInput;
inline int uartBegins=0, uartEnds=0;
class HardwareSerial {
 public:
  explicit HardwareSerial(int n) { assert(n == 1); }
  void begin(int baud, int, int rx, int tx) { assert(baud==115200 && rx==38 && tx==39); ++uartBegins; }
  size_t print(const char* text) { uartCommands += text; return strlen(text); }
  void flush() {}
  void end() { ++uartEnds; }
  void setRxBufferSize(unsigned) {}
  unsigned available() { return uartInput.size(); }
  int read() { if (uartInput.empty()) return -1; const int c=static_cast<unsigned char>(uartInput[0]); uartInput.erase(0,1); return c; }
};
''')
    (stub / 'Preferences.h').write_text('''#pragma once
#include <vector>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <cassert>
inline std::vector<uint8_t> storedDevices;
inline bool storedEnabled=false;
inline bool bootFlashAllowed=false, legacyNamespacePresent=true;
inline unsigned nvsOpens=0, nvsWrites=0;
class Preferences {
 public:
  bool begin(const char*, bool readOnly) { assert(bootFlashAllowed && readOnly);++nvsOpens;return legacyNamespacePresent; }
  void end() { assert(bootFlashAllowed); }
  bool getBool(const char*, bool) { assert(bootFlashAllowed);return storedEnabled; }
  size_t putBool(const char*, bool) { ++nvsWrites;assert(false);return 0; }
  size_t getBytesLength(const char*) { assert(bootFlashAllowed);return storedDevices.size(); }
  size_t getBytes(const char*, void* data, size_t size) { assert(bootFlashAllowed);size=std::min(size,storedDevices.size()); if (size) memcpy(data,storedDevices.data(),size); return size; }
  size_t putBytes(const char*, const void*, size_t) { ++nvsWrites;assert(false);return 0; }
};
''')
    (stub / 'SDCardManager.h').write_text('''#pragma once
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>
inline std::map<std::string,std::vector<uint8_t>> sdFiles;
inline unsigned sdLockDepth=0;
inline bool failOpen=false,failSync=false,failClose=false,failPublish=false,shortRead=false;
inline size_t writableBytes=SIZE_MAX;
class FsFile {
 public:
  std::string path;size_t cursor=0;
  size_t size(){assert(sdLockDepth);return sdFiles.at(path).size();}
  size_t read(void* data,size_t bytes){
   assert(sdLockDepth);auto& content=sdFiles.at(path);size_t n=std::min(bytes,content.size()-cursor);
   if(shortRead&&n) { --n; }
   if(n) { memcpy(data,content.data()+cursor,n); }
   cursor+=n;return n;
  }
  size_t write(const void* data,size_t bytes){
   assert(sdLockDepth);size_t n=std::min(bytes,writableBytes);writableBytes-=n;
   const auto* p=static_cast<const uint8_t*>(data);sdFiles[path].insert(sdFiles[path].end(),p,p+n);return n;
  }
  bool sync(){assert(sdLockDepth);return !failSync;}
  bool close(){assert(sdLockDepth);return !failClose;}
};
struct SdManager {
 bool exists(const char* p){assert(sdLockDepth);return std::string(p)=="/.system"||sdFiles.count(p);}
 bool mkdir(const char*){assert(sdLockDepth);return true;}
 bool recoverWrittenFile(const char* p){assert(sdLockDepth);const std::string backup=std::string(p)+".bak";if(sdFiles.count(backup)){sdFiles[p]=sdFiles.at(backup);sdFiles.erase(backup);}return true;}
 bool remove(const char* p){assert(sdLockDepth);return sdFiles.erase(p);}
 bool openFileForRead(const char*,const char* p,FsFile& file){assert(sdLockDepth);if(!sdFiles.count(p))return false;file.path=p;file.cursor=0;return true;}
 bool openFileForWrite(const char*,const char* p,FsFile& file){assert(sdLockDepth);if(failOpen)return false;sdFiles[p]={};file.path=p;return true;}
};inline SdManager SdMan;
''')
    (stub / 'util').mkdir()
    (stub / 'util/SdIoMutex.h').write_text('''#pragma once
#include <SDCardManager.h>
namespace SdIoMutex {
class Lock {public:Lock(){++sdLockDepth;}~Lock(){--sdLockDepth;}};
inline bool publishFile(const char* from,const char* to){assert(sdLockDepth);if(failPublish)return false;sdFiles[to]=sdFiles.at(from);sdFiles.erase(from);return true;}
}
''')
    i2s = (root / 'freeink-sdk/libs/hardware/AudioManager/test/host/stubs/driver/i2s_std.h').read_text()
    i2s = i2s.replace('bool auto_clear = false;', '''bool auto_clear = false;
      int dma_desc_num=0, dma_frame_num=0, intr_priority=0, tx_destination=0, rx_destination=0;
      bool auto_clear_after_cb=false, auto_clear_before_cb=false, allow_pd=false;''')
    i2s = i2s.replace('int mclk_multiple = 256;', 'int mclk_multiple = 256, clk_src=0;')
    i2s = i2s.replace('int width, mode;', '''int width, mode;
      int data_bit_width=0, slot_bit_width=0, slot_mode=0, slot_mask=0, ws_width=0;
      bool ws_pol=false, bit_shift=false;''')
    i2s = i2s.replace('struct FakeChannel', 'constexpr int I2S_DESTINATION_DMA=1, I2S_CLK_SRC_DEFAULT=0, I2S_SLOT_BIT_WIDTH_AUTO=0, I2S_STD_SLOT_BOTH=3;\nstruct FakeChannel')
    i2s = i2s.replace('gpio_cfg.bclk == 6', 'gpio_cfg.bclk == 42').replace('gpio_cfg.dout == 7', 'gpio_cfg.dout == 44').replace('gpio_cfg.din == 17', 'gpio_cfg.din == 45')
    (stub / 'driver/i2s_std.h').write_text(i2s)
    with (stub / 'Arduino.h').open('a') as output:
        output.write("""struct FakeLog { template<class... T> void printf(const char*, T...) {} };
inline FakeLog fakeLog;
#define INX_SERIAL fakeLog
""")
    (stub / 'driver/uart.h').write_text('''#pragma once
#include <HardwareSerial.h>
#include <driver/i2s_std.h>
#include <algorithm>
constexpr int UART_NUM_1=1, UART_DATA_8_BITS=8, UART_PARITY_DISABLE=0, UART_STOP_BITS_1=1;
constexpr int UART_HW_FLOWCTRL_DISABLE=0, UART_SCLK_DEFAULT=0, UART_PIN_NO_CHANGE=-1;
struct uart_config_t {
  int baud_rate, data_bits, parity, stop_bits, flow_ctrl, rx_flow_ctrl_thresh, rx_glitch_filt_thresh, source_clk;
  struct { unsigned allow_pd; } flags;
};
inline bool nativeInstalled=false, autoAck=false;
inline int uart_driver_install(int port, int rx, int tx, int queue, void*, int) {
  assert(port==1 && rx==4096 && tx==1024 && queue==0 && !nativeInstalled);
  nativeInstalled=true; ++uartBegins; return ESP_OK;
}
inline int uart_param_config(int port, const uart_config_t* c) {
  assert(port==1 && c->baud_rate==115200 && c->data_bits==8 && c->stop_bits==1);
  assert(!c->parity && !c->flow_ctrl && !c->rx_flow_ctrl_thresh && !c->rx_glitch_filt_thresh && !c->flags.allow_pd);
  return ESP_OK;
}
inline int uart_set_pin(int port, int tx, int rx, int rts, int cts) {
  assert(port==1 && tx==39 && rx==38 && rts==-1 && cts==-1); return ESP_OK;
}
inline int uart_driver_delete(int) { nativeInstalled=false; ++uartEnds; return ESP_OK; }
inline int uart_write_bytes(int, const char* bytes, size_t size) {
  assert(nativeInstalled); uartCommands.append(bytes,size);
  if (autoAck) {
    const std::string command(bytes,size);
    if (command == "AT+GVER=1\\r\\n") uartInput += "AT+GVER=V1.00\\r\\n";
    if (command == "AT+MODE=1\\r\\n") uartInput += "SET MODE 1\\r\\n";
    if (command == "AT+MODE=2\\r\\n") uartInput += "SET MODE 2\\r\\n";
  }
  return size;
}
inline int uart_read_bytes(int, char* bytes, size_t capacity, unsigned timeout) {
  assert(nativeInstalled && timeout==0);
  const auto size=std::min(capacity,uartInput.size());
  memcpy(bytes,uartInput.data(),size); uartInput.erase(0,size); return size;
}
inline int uart_flush_input(int) { uartInput.clear(); return ESP_OK; }
''')
    (stub / 'esp_task_wdt.h').write_text('''#pragma once
#include <driver/i2s_std.h>
constexpr int ESP_ERR_NOT_FOUND=-3;
inline int esp_task_wdt_status(void*) { return ESP_OK; }
inline int esp_task_wdt_reset() { return ESP_OK; }
''')
    controller = str(Path(directory) / 'controller')
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1',
                    '-DFREEINK_METALIO_BLUETOOTH_AUDIO=1', '-I' + str(stub),
                    '-I' + str(root / 'freeink-sdk/libs/hardware/BoardConfig/include'),
                    '-I' + str(root / 'src'), str(Path(__file__).with_name('test_controller.cpp')),
                    str(root / 'src/system/MetalioBluetoothAudio.cpp'), '-o', controller], check=True)
    for arguments in ([], ["restore"], ["invalid"], ["speaker"], ["enabled-unconnected"],
                      ["device-page-mode"],
                      ["manage-offline"], ["manage-write-failure"], ["manage-scan"],
                      ["manage-connect"], ["manage-queued-connect"],
                      ["scan-on-open"], ["scan-during-startup"], ["scan-during-speaker-startup"],
                      ["scan-startup-timeout"],
                      ["sd-restore"], ["sd-disabled"], ["sd-corrupt"], ["sd-overflow"], ["sd-invalid-address"],
                      ["sd-newer"], ["sd-short-read"],
                      ["sd-backup"], ["sd-backup-with-destination"],
                      ["fail-open"], ["fail-write"], ["fail-sync"], ["fail-close"], ["fail-publish"]):
        subprocess.run([controller, *arguments], check=True)
