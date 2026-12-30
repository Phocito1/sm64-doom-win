// Included inside namespace ares::Nintendo64 by the patched n64.hpp.
// Hooks for the host without a window: logs, controller input, and the settings that do change the emulation (sound clock, undefined words of the sound chip, times, the data device).
struct Headless {
  struct Dma { u32 write, dram, sp, length, count, skip, pc, task; };

  // controller 1: one movie entry is consumed per controller poll
  u32 pad = 0;
  u64 polls = 0;
  std::vector<u32> movie;

  // CPU breakpoints (interpreter only): one bit per RDRAM word
  bool cpuHook = false;
  std::vector<u8> cpuBits;
  void (*onCpu)(u32 pc) = nullptr;

  // RSP instruction callback (interpreter only)
  void (*onRsp)(u32 pc, u32 instruction) = nullptr;

  // rob_: event log and timing knobs (research only). ev = {kind, time low, time high, a, b, c}
  struct Ev { u32 kind; u32 lo, hi, a, b, c; };
  bool evLog = false;
  std::vector<Ev> ev;
  u64 total = 0;               // CPU clocks (187.5 MHz) handed out at the last synchronize
  s64 interleave = 2048 * 2;   // ares default (accuracy.hpp:10)
  s64 piExtra = 0;             // added to every PI DMA (clocks)
  s64 spExtra = 0;             // added to every SP DMA row (clocks)
  s64 aiSync = 0;              // 1 = AI_LEN reads give the up to date value
  auto log(u32 kind, u64 time, u32 a, u32 b, u32 c) -> void { if(evLog) ev.push_back({kind, (u32)time, (u32)(time >> 32), a, b, c}); }

  std::string isv;  // ISViewer text
  // cm: console sound phase, undefined RSP words
  struct Word { u32 task, pc, word, rt; };
  s64 aiPhase = 0;
  u32 rspx = 0;
  bool wordLog = false;
  std::vector<Word> words;
  bool dpIdle = false;  // Accu64 scopes only
  u64 rspSeq = 0, iobSeq = 0;
  u32 iobPc = 0, iobOld = 0;
  u64 aiCarry = 0;  // sound clock remainder
  bool dmaLog = false;
  u32 rspTasks = 0;
  u32 rdpSkip = 0;  // words left in the RDP command being consumed
  std::vector<Dma> dma;

  // ports 2-4, one list each. ares serves port 4 first and port 1 last, so they use the entry of the poll that port 1 is about to make
  std::vector<u32> extra[3];
  auto pollExtra(u32 n) -> u32 { return polls < extra[n].size() ? extra[n][polls] : 0; }

  // The data device in port 2 (docs/DEVICE.md): long replies, 51 bytes per block.
  // Time: 0.4105 ms + the bits. Fitted to measurements of others on a console (Accu64, docs/si.md: 60 byte replies in one port at 4 and at 2.3 microseconds per bit). Not measured by us.
  bool deviceOn = false;
  std::vector<u8> deviceData;
  std::vector<u32> deviceFaults;   // numbers of the reads that go wrong, from 0 on, sorted: even = one bit is wrong, odd = no answer
  double deviceCell = 2.3;         // microseconds per bit
  u32 deviceNext = 0, deviceReads = 0;
  auto deviceCycles(u32 bytes) -> u32 { return 62.5 * (410.5 + 8 * bytes * deviceCell); }
  template<typename T> auto deviceRead(T* output, u32 length) -> u32 {
    u32 n = deviceReads++, k = deviceNext++;
    bool fault = std::binary_search(deviceFaults.begin(), deviceFaults.end(), n);
    for(u32 i = 0; i < length; i++) { u64 a = u64(k) * 51 + i; output[i] = a < deviceData.size() ? deviceData[a] : 0xff; }
    if(fault && n % 2 == 0) output[n % length] = u8(output[n % length]) ^ 0x10;
    return fault && n % 2 ? 0 : 1;
  }

  // log of the four ports: port, bytes sent, bytes asked for (+ 0x80: no answer), what was sent, the reply
  bool portLogOn = false;
  std::vector<u8> portBytes;
  template<typename T> auto portLog(u32 port, u32 send, T* input, u32 recv, T* output, bool valid) -> void {
    portBytes.push_back(port), portBytes.push_back(send), portBytes.push_back(recv | (valid ? 0 : 0x80));
    for(u32 i = 0; i < send; i++) portBytes.push_back(input[i]);
    if(valid) for(u32 i = 0; i < recv; i++) portBytes.push_back(output[i]);
  }

  auto poll() -> u32 {
    if(polls < movie.size()) pad = movie[polls];
    else if(!movie.empty()) pad = 0;
    polls++;
    return pad;
  }

  auto cpuCheck(u64 address) -> void {
    u32 word = ((u32)address & 0x7fffff) >> 2;
    if((cpuBits[word >> 3] >> (word & 7)) & 1) onCpu((u32)address);
  }
};
inline Headless headless;

