// The play window. Runs the changed ares (n64.dll, emulator/), feeds a recorded start from power-on, then a person takes over controller 1.
//   play.exe <rom.z64> <input.n64replay or .m64> [options]     play.exe --help lists the options
// Without files it asks for the cartridge once, then for one of the episodes in the folder "episodes", and keeps what it needs in the folder "data". "Coin Operated.exe" is the same program without a console window.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <wrl/client.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <d3dcompiler.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <commdlg.h>
#include <shlobj.h>
#include <bcrypt.h>
#include <mmsystem.h>
#include <xinput.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
using Microsoft::WRL::ComPtr;
using u8 = uint8_t; using s16 = int16_t; using u32 = uint32_t; using u64 = uint64_t;
using Bytes = std::vector<u8>; using Words = std::vector<u32>;

static const double RATE = 59.826;                 // video frames per second
static const u32 FAULTED = 0x803359B4;             // the game's own crash flag, US version
static const u32 DRAWING = 0x8032D570;             // sCurrentDisplaySPTask of Mario 64: a picture is being drawn. The picture chip's settings are not in a state, so one from the middle of a picture can stop the chip
static const char* ROM_SHA1 = "9bef1128717f958171a4afac3ed78ee2bb4e86ce";
static const wchar_t* TITLE = L"Coin Operated";
static const char* USAGE = R"(play.exe [<US ROM.z64> <input.n64replay or .m64>] [options]     without files it asks for the ROM and the episode
  --expansion 1       8 MB console (default: as the input file says)
  --state file        begin with a saved state instead of power-on
  --save-state file   save the state at the moment the person takes over
  --record file       write what controller 1 did, one word per controller read
  --replay file       play such a recording, then the person goes on
  --upscale 2         draw the picture 2 or 4 times finer
  --phase n           where the console's sound clock stands at the start, 0 to 1465
  --pure              with --replay: make no state where the recording made one (for a proof from power-on)
  --boot file         the program that starts the cartridge (default: program\\boot.bin)
  --from-power-on     without files: play the start again, use no kept state
  --episode n         without files: 1 to 4, does not ask for it
  --mute, --fullscreen
for tests
  --fast              no pause between frames, no sound
  --background        behind all other windows, without the focus
  --shot file.bmp --shot-at s   picture of the window, s seconds after the person took over (-s: after the program started)
  --seconds s         stop s seconds after the person took over
  --dump file         write the game's memory at the end
  --watch address     print a word of the game's memory when it changes
keys  mouse turn (M switches it off and on)    left mouse, Ctrl Z    arrows, W, S stick    A, D C-left, C-right (strafe)
      Space A    E B    Q, R C-up, C-down (weapon)    Tab L (map)    Shift with arrows C-left, C-right    Enter START    I, J, K, L control pad
      P pause    F2 another episode (without files)    F5, F7 quick save, load (they last until the window closes)
      F8 sharp or smooth    F9 sound    F11 full screen    Esc quit
pad   left stick, right stick = C buttons (up and down only when it is clearly up or down), right trigger Z, left trigger R, A, X = B, bumpers L and R, Start)";

struct Options {
  std::wstring rom, input, state, saveState, kept, record, replay, boot, shot, dump;
  int expansion = -1, phase = 0, episode = 0; double shotAt = 5, seconds = 0; u32 watch = 0; bool mute = false, full = false, fast = false, background = false, pure = false, powerOn = false;
} opt;
static std::wstring home;  // the folder of this program, with \ at the end

// ---- helpers
static HWND window;
static double now() { static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }(); LARGE_INTEGER t; QueryPerformanceCounter(&t); return (double)t.QuadPart / f.QuadPart; }

static std::string utf8(const std::wstring& w) {
  std::string s(WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr), 0);
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr);
  return s;
}
static std::wstring format(const wchar_t* f, ...) { wchar_t b[1024]; va_list a; va_start(a, f); vswprintf(b, 1024, f, a); va_end(a); return b; }

[[noreturn]] static void leave(int code) { fflush(stdout); fflush(stderr); TerminateProcess(GetCurrentProcess(), code); for (;;) Sleep(1000); }  // the emulator's threads end with the process
[[noreturn]] static void fail(const std::wstring& text) {
  fprintf(stderr, "%s\n", utf8(text).c_str());
  DWORD id; if (GetConsoleProcessList(&id, 1) < 2 && !opt.background) MessageBoxW(window, text.c_str(), TITLE, MB_ICONERROR);
  leave(1);
}

static Bytes slurp(const std::wstring& name) {
  FILE* f = _wfopen(name.c_str(), L"rb"); if (!f) fail(L"Cannot open " + name);
  _fseeki64(f, 0, SEEK_END); Bytes b((size_t)_ftelli64(f)); rewind(f);
  if (fread(b.data(), 1, b.size(), f) != b.size()) fail(L"Cannot read " + name);
  fclose(f); return b;
}
static void spill(const std::wstring& name, std::initializer_list<std::string_view> parts) {  // through a second file, so a crash never leaves half a file
  std::wstring temp = name + L".new"; FILE* f = _wfopen(temp.c_str(), L"wb"); if (!f) { fprintf(stderr, "Cannot write %s\n", utf8(name).c_str()); return; }
  bool good = true; for (auto p : parts) good &= fwrite(p.data(), 1, p.size(), f) == p.size();
  good &= !fclose(f); if (!good || !MoveFileExW(temp.c_str(), name.c_str(), MOVEFILE_REPLACE_EXISTING)) fprintf(stderr, "Cannot write %s\n", utf8(name).c_str());
}
static std::string sha1(const void* p, size_t n) {
  BCRYPT_ALG_HANDLE a; BCRYPT_HASH_HANDLE h; u8 d[20]; BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA1_ALGORITHM, nullptr, 0); BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0);
  BCryptHashData(h, (PUCHAR)p, (ULONG)n, 0); BCryptFinishHash(h, d, 20, 0); BCryptDestroyHash(h); BCryptCloseAlgorithmProvider(a, 0);
  std::string s; char x[3]; for (u8 v : d) sprintf(x, "%02x", v), s += x;
  return s;
}

struct Json {  // the top level of a JSON object, values as text
  std::string text; std::map<std::string, std::string_view> value;
  explicit Json(std::string_view s) : text(s) {
    for (size_t i = text.find('{'); i < text.size();) {
      size_t a = text.find('"', i), z = text.find('"', a + 1), c = text.find(':', z); if (a >= text.size() || z >= text.size() || c >= text.size()) break;
      c = text.find_first_not_of(" \t\r\n", c + 1); size_t e = c; int depth = 0; bool quoted = false;
      for (; e < text.size(); e++) {
        char k = text[e];
        if (quoted) { if (k == '\\') e++; else quoted = k != '"'; }
        else if (k == '"') quoted = true;
        else if (k == '[' || k == '{') depth++;
        else if (k == ']' || k == '}') { if (!depth--) break; }
        else if (k == ',' && !depth) break;
      }
      if (e >= text.size()) break;
      value[text.substr(a + 1, z - a - 1)] = std::string_view(text).substr(c, e - c);
      if (text[e] == '}') return;
      i = e + 1;
    }
    fail(L"This is not a complete JSON object.");
  }
  bool has(const char* k) const { return value.count(k); }
  long long number(const char* k, long long otherwise) const { return has(k) ? atoll(std::string(value.at(k)).c_str()) : otherwise; }
  std::string string(const char* k) const { if (!has(k)) return {}; auto s = value.at(k); return std::string(s.size() < 2 ? s : s.substr(1, s.size() - 2)); }
  Words numbers(const char* k) const {  // [1, 2, ...]
    Words out; if (!has(k)) return out;
    std::string s(value.at(k)); for (size_t i = 0; i < s.size(); i++) if (isdigit((u8)s[i])) { out.push_back((u32)strtoul(&s[i], nullptr, 10)); while (i < s.size() && isdigit((u8)s[i])) i++; }
    return out;
  }
  std::vector<Words> lists(const char* k) const {  // ["hex", ...] or [["hex", ...], ...]
    std::vector<Words> out; if (!has(k)) return out;
    auto s = value.at(k);
    for (size_t i = 0; i < s.size(); i++) {
      if (s[i] == '[') out.emplace_back();
      if (s[i] == '"') { u32 v = 0; for (i++; i < s.size() && s[i] != '"'; i++) v = v << 4 | ((s[i] & 15) + (s[i] > '9' ? 9 : 0)); out.back().push_back(v); }
    }
    if (out.size() > 1 && out[0].empty()) out.erase(out.begin());
    return out;
  }
};

// ---- the input file: docs/DEVICE.md describes the replay file with the data device, an .m64 is a Mupen64 movie with four controllers
struct Film {
  std::vector<Words> pads = std::vector<Words>(4); Bytes data; double cell = 0; std::string facts;
  static u32 crc(const u8* p, size_t n) { static u32 t[256]; if (!t[1]) for (u32 i = 0; i < 256; i++) { u32 c = i; for (int k = 0; k < 8; k++) c = c >> 1 ^ (c & 1 ? 0xEDB88320 : 0); t[i] = c; } u32 c = ~0u; while (n--) c = c >> 8 ^ t[(c ^ *p++) & 255]; return ~c; }
  explicit Film(const Bytes& b) {
    auto be = [&](size_t o) { return (u32)b[o] << 24 | b[o + 1] << 16 | b[o + 2] << 8 | b[o + 3]; }; size_t at = 1024, n = 0, facts0 = 0x300, facts1 = 0x400;
    if (b.size() > 1024 && !memcmp(b.data(), "N64REPLY", 8)) {
      if (be(8) != 2) fail(L"This replay file has another version.");
      at = be(32), n = be(36); size_t from = be(44), size = (size_t)be(48) * be(72); cell = be(64) / 1000.0, facts0 = 76, facts1 = 512;
      if (be(68) != 2 || at + 16 * n > b.size() || from + size > b.size() || crc(&b[at], 16 * n) != be(40) || crc(&b[from], size) != be(52)) fail(L"The replay file is damaged.");
      data.assign(b.begin() + from, b.begin() + from + size);
    } else if (b.size() > 1024 && !memcmp(b.data(), "M64\x1a", 4)) n = (b.size() - 1024) / 16;
    else fail(L"The input file is neither an .n64replay nor an .m64.");
    for (auto& p : pads) p.reserve(n);
    for (size_t i = 0; i < 4 * n; i++) pads[i & 3].push_back(be(at + 4 * i));
    facts.assign((const char*)&b[facts0], strnlen((const char*)&b[facts0], facts1 - facts0));
  }
};

// ---- the emulator
#define CALLS(X) X(int, init, const char*, const char*, const char*, int, int) X(void, frame) X(void, recompiler, int, int) X(void, pad, u32) X(void, movie, const u32*, u32) \
  X(void, ports, int) X(void, movie_port, u32, const u32*, u32) X(u64, polls) X(u32, r32, u32) X(void, read, u32, u8*, u32) X(u32, save_state) X(void, state_copy, u8*) \
  X(int, load_state, const u8*, u32) X(u32, image, u32*, u32) X(void, rob_knob, int, long long) X(u32, sound, s16*, u32) \
  X(void, device, const u8*, u32, double, const u32*, u32)
#define DECLARE(r, n, ...) static r (*n64_##n)(__VA_ARGS__);
CALLS(DECLARE)
// In the fast mode n64_frame() changes xmm7, which a Windows function has to leave as it was (measured). Naming the registers here makes the compiler save and restore them around the call.
static __attribute__((noinline)) void runFrame() { n64_frame(); asm volatile("" ::: "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15"); }

// ---- sound: the emulator gives about 802 frames of 48 kHz sound per video frame, Windows takes 480 every 10 ms.
// The speed is changed by up to 0.5 % to keep the ring at the same level, so the two clocks may differ.
struct Audio {
  static constexpr u32 N = 1 << 16;
  std::mutex lock; std::vector<float> ring = std::vector<float>(N * 2);
  u64 put = 0, got = 0; double at = 0, fill = 1680; u32 target = 1680, gaps = 0, late = 0; bool primed = false; float last[2] = {}, gain = 0;
  std::atomic<bool> mute{false}, open{false};

  void push(const s16* s, u32 n) {
    std::lock_guard<std::mutex> g(lock);
    for (u32 i = 0; i < n; i++, put++) for (u32 c = 0; c < 2; c++) ring[put % N * 2 + c] = s[i * 2 + c] / 32768.0f;
    if (put - got > N / 2) got = put - target;
    fill += ((double)(put - got) - fill) * 0.05;
  }
  void flush() { std::lock_guard<std::mutex> g(lock); got = put, at = 0, fill = target, primed = false; }
  void mix(float* out, u32 n) {
    std::lock_guard<std::mutex> g(lock);
    if (!primed && put - got >= target) primed = true, gain = 0;
    double step = 1 + std::clamp((fill - target) / 480, -1.0, 1.0) * 0.005;
    for (u32 i = 0; i < n; i++) {
      if (primed && put - got < 4) primed = false, gaps++, target = std::min(target + 240, 4800u);
      for (u32 c = 0; c < 2; c++) {
        if (primed) {  // cubic between the second and the third of four samples
          auto x = [&](u32 k) { return ring[(got + k) % N * 2 + c]; }; float t = (float)at, a = x(0), b = x(1), d = x(2), e = x(3);
          last[c] = gain * (b + 0.5f * t * (d - a + t * (2 * a - 5 * b + 4 * d - e + t * (3 * (b - d) + e - a))));
        } else last[c] *= 0.995f;
        out[i * 2 + c] = mute ? 0 : last[c];
      }
      if (!primed) continue;
      gain = std::min(1.0f, gain + 1 / 256.0f);
      for (at += step; at >= 1; at--) got++;
    }
  }
  HRESULT serve() {
    ComPtr<IMMDeviceEnumerator> all; ComPtr<IMMDevice> device; ComPtr<IAudioClient> client; ComPtr<IAudioRenderClient> render; UINT32 size, used; BYTE* p; HRESULT r;
    WAVEFORMATEX f{WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 48000 * 8, 8, 32, 0}; static HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
#define TRY(x) if (FAILED(r = (x))) return r
    TRY(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&all)));
    TRY(all->GetDefaultAudioEndpoint(eRender, eConsole, &device));
    TRY(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)client.GetAddressOf()));
    TRY(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 200000, 0, &f, nullptr));
    TRY(client->SetEventHandle(event)); TRY(client->GetBufferSize(&size)); TRY(client->GetService(IID_PPV_ARGS(&render)));
    for (bool started = false;; started = true) {
      if (started) {
        if (WaitForSingleObject(event, 1000)) return E_FAIL;
        TRY(client->GetCurrentPadding(&used));
        if (!used && primed) late++;
      } else used = 0;
      if (used < size) { TRY(render->GetBuffer(size - used, &p)); mix((float*)p, size - used); TRY(render->ReleaseBuffer(size - used, 0)); }
      if (!started) { TRY(client->Start()); open = true; }
    }
  }
  void run() {
    DWORD task = 0; CoInitializeEx(nullptr, COINIT_MULTITHREADED); AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
    for (;; Sleep(500)) serve(), open = false;  // the device went away or changed: open the new one
  }
} audio;

// ---- picture
static const char* SHADER = R"(
cbuffer C : register(b0) { float2 size, scale; float alpha, sharp; float2 unused; };
Texture2D t; SamplerState s;
void vs(uint i : SV_VertexID, out float4 p : SV_Position, out float2 uv : TEXCOORD) { uv = float2(i & 1, i >> 1); p = float4(uv.x * 2 - 1, 1 - uv.y * 2, 0, 1); }
float4 ps(float4 p : SV_Position, float2 uv : TEXCOORD) : SV_Target {
  if (sharp > 0) {  // square pixels, only their borders are blended
    float2 x = uv * size, f = frac(x) - 0.5, r = max(0.5 - 0.5 / scale, 0);
    uv = (floor(x) + (f - clamp(f, -r, r)) * max(scale, 1) + 0.5) / size;
  }
  return float4(t.Sample(s, uv).rgb, alpha);
})";
static std::atomic<int> clientW{0}, clientH{0};
static std::atomic<bool> sharp{false};

struct Picture {
  struct Layer { ComPtr<ID3D11Texture2D> texture; ComPtr<ID3D11ShaderResourceView> view; UINT w = 0, h = 0; };
  ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context; ComPtr<IDXGISwapChain1> chain; ComPtr<ID3D11RenderTargetView> target; ComPtr<ID3D11Buffer> constants;
  Layer game, strip; Words px = Words(2560 * 2304); int w = 0, h = 0, dpi = 96; HDC dc = CreateCompatibleDC(nullptr); HBITMAP bitmap = nullptr; void* bits = nullptr; std::wstring shown; double bar = -1;

  static void check(HRESULT r, const wchar_t* what) { if (FAILED(r)) fail(format(L"Direct3D: %ls failed, %08lx", what, (unsigned long)r)); }
  void open() {
    for (auto type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
      if (SUCCEEDED(D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context))) break;
    check(device ? S_OK : E_FAIL, L"the device");
    ComPtr<IDXGIDevice> dxgi; ComPtr<IDXGIAdapter> adapter; ComPtr<IDXGIFactory2> factory; device.As(&dxgi); dxgi->GetAdapter(&adapter); adapter->GetParent(IID_PPV_ARGS(&factory));
    DXGI_SWAP_CHAIN_DESC1 d{}; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = 3; d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    check(factory->CreateSwapChainForHwnd(device.Get(), window, &d, nullptr, nullptr, &chain), L"the swap chain"); factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
    ComPtr<ID3DBlob> code[2]; ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps; ComPtr<ID3D11SamplerState> sampler; ComPtr<ID3D11BlendState> blend;
    check(D3DCompile(SHADER, strlen(SHADER), nullptr, nullptr, nullptr, "vs", "vs_4_0", 0, 0, &code[0], nullptr), L"the vertex shader");
    check(D3DCompile(SHADER, strlen(SHADER), nullptr, nullptr, nullptr, "ps", "ps_4_0", 0, 0, &code[1], nullptr), L"the pixel shader");
    device->CreateVertexShader(code[0]->GetBufferPointer(), code[0]->GetBufferSize(), nullptr, &vs); device->CreatePixelShader(code[1]->GetBufferPointer(), code[1]->GetBufferSize(), nullptr, &ps);
    D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX; device->CreateSamplerState(&sd, &sampler);
    D3D11_BLEND_DESC bd{}; bd.RenderTarget[0] = {TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
    device->CreateBlendState(&bd, &blend); D3D11_BUFFER_DESC cd{32, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER}; device->CreateBuffer(&cd, nullptr, &constants);
    context->VSSetShader(vs.Get(), nullptr, 0); context->PSSetShader(ps.Get(), nullptr, 0); context->PSSetSamplers(0, 1, sampler.GetAddressOf()); context->PSSetConstantBuffers(0, 1, constants.GetAddressOf());
    context->OMSetBlendState(blend.Get(), nullptr, ~0u); context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
  }
  void upload(Layer& l, const void* data, UINT lw, UINT lh) {
    if (l.w != lw || l.h != lh) {
      l = {}; l.w = lw, l.h = lh; D3D11_TEXTURE2D_DESC d{lw, lh, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, 0};
      check(device->CreateTexture2D(&d, nullptr, &l.texture), L"a texture"); device->CreateShaderResourceView(l.texture.Get(), nullptr, &l.view);
    }
    D3D11_MAPPED_SUBRESOURCE m; if (FAILED(context->Map(l.texture.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    for (UINT y = 0; y < lh; y++) memcpy((u8*)m.pData + y * m.RowPitch, (const u32*)data + y * lw, lw * 4);
    context->Unmap(l.texture.Get(), 0);
  }
  void place(Layer& l, float x, float y, float lw, float lh, float alpha, bool square) {
    D3D11_VIEWPORT v{x, y, lw, lh, 0, 1}; float c[8] = {(float)l.w, (float)l.h, lw / l.w, lh / l.h, alpha, square ? 1.f : 0.f};
    context->RSSetViewports(1, &v); context->UpdateSubresource(constants.Get(), 0, nullptr, c, 0, 0); context->PSSetShaderResources(0, 1, l.view.GetAddressOf()); context->Draw(4, 0);
  }
  void write(const std::wstring& text, double part) {  // the line at the bottom, part = progress 0 to 1 or -1
    int d = GetDpiForWindow(window), lh = 32 * d / 96; part = part < 0 ? -1 : floor(part * w) / w;
    if (text == shown && part == bar && (int)strip.w == w && d == dpi) return;
    if (!bits || (int)strip.w != w || d != dpi) {
      BITMAPINFO bi{}; bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -lh, 1, 32, BI_RGB}; HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
      SelectObject(dc, b); if (bitmap) DeleteObject(bitmap); bitmap = b; dpi = d; SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(240, 240, 240));
      DeleteObject(SelectObject(dc, CreateFontW(-15 * d / 96, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI")));
    }
    shown = text, bar = part; RECT all{0, 0, w, lh}, done{0, lh - lh / 8, (int)(part * w), lh}, line{lh / 3, 0, w - lh / 3, lh - lh / 8}; SetBkColor(dc, RGB(18, 20, 26)); ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &all, L"", 0, nullptr);
    if (part > 0) SetBkColor(dc, RGB(255, 205, 0)), ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &done, L"", 0, nullptr);
    DrawTextW(dc, text.c_str(), -1, &line, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS); GdiFlush(); upload(strip, bits, w, lh);
  }
  void show(const std::wstring& text, double part, bool fresh = true) {
    if (!clientW || !clientH) return;
    if (w != clientW || h != clientH) { w = clientW, h = clientH; target.Reset(); check(chain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0), L"a new size"); }
    if (!target) { ComPtr<ID3D11Texture2D> back; chain->GetBuffer(0, IID_PPV_ARGS(&back)); check(device->CreateRenderTargetView(back.Get(), nullptr, &target), L"the target"); }
    context->OMSetRenderTargets(1, target.GetAddressOf(), nullptr); float black[4] = {0, 0, 0, 1}; context->ClearRenderTargetView(target.Get(), black);
    if (fresh) { u32 size = n64_image(px.data(), (u32)px.size()); if (size >> 16 > 1 && (size & 0xffff) > 1) upload(game, px.data(), size >> 16, size & 0xffff); }
    if (game.w) { float k = std::min(w / 4.f, h / 3.f), gw = roundf(k * 4), gh = roundf(k * 3); place(game, floorf((w - gw) / 2), floorf((h - gh) / 2), gw, gh, 1, sharp); }
    if (!text.empty()) write(text, part), place(strip, 0, (float)(h - strip.h), (float)w, (float)strip.h, 0.85f, false);
  }
  void flip() { chain->Present(0, 0); }
  // a page with a title, rows of which one is chosen, and a line below. -> the row at this place of the window, or -1
  Layer sheet; HDC sheetDc = CreateCompatibleDC(nullptr); HBITMAP sheetMap = nullptr; void* sheetBits = nullptr;
  int page(const std::wstring& title, const std::vector<std::wstring>& rows, int chosen, const std::wstring& foot, POINT at) {
    show(L"", -1, false); if (!w || !h) return -1;
    if (!sheetBits || (int)sheet.w != w || (int)sheet.h != h) {
      BITMAPINFO bi{}; bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB}; HBITMAP b = CreateDIBSection(sheetDc, &bi, DIB_RGB_COLORS, &sheetBits, nullptr, 0);
      SelectObject(sheetDc, b); if (sheetMap) DeleteObject(sheetMap); sheetMap = b; SetBkMode(sheetDc, TRANSPARENT);
    }
    int u = std::min(w / 4, h / 3), wide = std::min(w, 4 * u), left = (w - wide) / 2, top = (h - 3 * u) / 2, hit = -1; RECT all{0, 0, w, h}; SetBkColor(sheetDc, RGB(18, 20, 26)); ExtTextOutW(sheetDc, 0, 0, ETO_OPAQUE, &all, L"", 0, nullptr);
    auto line = [&](const std::wstring& t, double y, double size, COLORREF c) {
      HGDIOBJ old = SelectObject(sheetDc, CreateFontW(-(int)(size * u), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI")); RECT r{left, top + (int)(y * u), left + wide, top + (int)((y + size * 1.6) * u)};
      SetTextColor(sheetDc, c); DrawTextW(sheetDc, t.c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX); DeleteObject(SelectObject(sheetDc, old));
    };
    line(title, 0.32, 0.30, RGB(255, 205, 0));
    for (int i = 0; i < (int)rows.size(); i++) {
      double y = 1.05 + 0.34 * i; RECT r{left + wide / 8, top + (int)(y * u), left + wide - wide / 8, top + (int)((y + 0.30) * u)}; if (PtInRect(&r, at)) hit = i;
      if (i == chosen) SetBkColor(sheetDc, RGB(58, 62, 78)), ExtTextOutW(sheetDc, 0, 0, ETO_OPAQUE, &r, L"", 0, nullptr);
      line(rows[i], y + 0.006, 0.18, i == chosen ? RGB(255, 255, 255) : RGB(170, 174, 186));
    }
    line(foot, 2.62, 0.095, RGB(150, 154, 166)); GdiFlush(); SetBkMode(sheetDc, TRANSPARENT);
    upload(sheet, sheetBits, w, h); place(sheet, 0, 0, (float)w, (float)h, 1, false); return hit;
  }
  void shot(const std::wstring& name) {
    ComPtr<ID3D11Texture2D> back, copy; chain->GetBuffer(0, IID_PPV_ARGS(&back)); D3D11_TEXTURE2D_DESC d; back->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ, d.MiscFlags = 0; check(device->CreateTexture2D(&d, nullptr, &copy), L"the copy"); context->CopyResource(copy.Get(), back.Get());
    D3D11_MAPPED_SUBRESOURCE m; check(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m), L"reading the copy"); Words all; for (int y = 0; y < h; y++) { auto* p = (u32*)((u8*)m.pData + y * m.RowPitch); all.insert(all.end(), p, p + w); }
    context->Unmap(copy.Get(), 0);
    BITMAPINFOHEADER b{sizeof b, w, -h, 1, 32, BI_RGB}; DWORD bytes = (DWORD)all.size() * 4; BITMAPFILEHEADER f{0x4D42, 54 + bytes, 0, 0, 54};
    spill(name, {{(char*)&f, 14}, {(char*)&b, 40}, {(char*)all.data(), bytes}}); printf("window picture %d x %d (game picture %u x %u) -> %s\n", w, h, game.w, game.h, utf8(name).c_str());
  }
};

// ---- what the person does
enum { SAVE = 1, LOAD = 2, QUIT = 4 };
static std::atomic<u32> commands{0};
static std::atomic<bool> key[256], tapped[256], mouseLook{true}, playing{false}, paused{false}, asking{false}, focused{false}, live{false}, menu{false}, other{false}, startKept{false};
static std::atomic<int> mouseX{0}, padSlot{-1};
static void press(int k) { tapped[k] = true, key[k] = true; }
static void releaseAll() { for (int k = 0; k < 256; k++) key[k] = false, tapped[k] = false; }
static void forget() { mouseX = 0; for (auto& t : tapped) t = false; }  // what came while nobody plays: a click or a turn must not wait for later

struct Input {  // Shift with an arrow is a step to the side like A and D: the mouse goes on turning meanwhile
  double turn = 0, fit = 0; int held = 0; bool keyTurn = false, seen[256] = {};  // a tap shorter than the time between two controller reads is kept until the next read. turn: degrees that the mouse asks for, fit: what this word does of them
  static int stick(double v, double most) { return (int)lround(std::clamp(v, -most, most)); }
  // The other way round of stick() and turning() in src/player.c: degrees in one frame -> stick. A full stick turns 6.68 degrees, and only the mouse may go above 104, up to three times that.
  static constexpr double FULL = 6.68;
  static double forTurn(double d) {
    double f = std::min(fabs(d) / FULL, 3.0), v = f < 0.004 ? 0 : f <= 1 ? 8 + 60 * (sqrt(0.2025 + 2.2 * f) - 0.45) / 1.1 : 104 + (f - 1) * 11.5;
    return d < 0 ? -v : v;
  }
  static double byStick(double v) { double f = std::clamp((fabs(v) - 8) / 60, 0.0, 1.0); return (v < 0 ? -FULL : FULL) * f * (0.45 + 0.55 * f); }  // stick up to 80 -> degrees in one frame
  u32 word() {
    static const struct { int vk; u32 bit; } MAP[] = {{VK_SPACE, 0x8000}, {'E', 0x4000}, {VK_CONTROL, 0x2000}, {VK_LBUTTON, 0x2000}, {VK_RETURN, 0x1000}, {'I', 0x0800}, {'K', 0x0400}, {'J', 0x0200}, {'L', 0x0100},
      {VK_TAB, 0x0020}, {'Q', 0x0008}, {'R', 0x0004}, {'A', 0x0002}, {'D', 0x0001}};
    bool on[256]; for (int k = 0; k < 256; k++) seen[k] = tapped[k], on[k] = key[k] || seen[k];
    u32 b = 0; for (auto& m : MAP) if (on[m.vk]) b |= m.bit;
    if (on[VK_SHIFT]) b |= (on[VK_LEFT] ? 2 : 0) | (on[VK_RIGHT] ? 1 : 0);
    double x = on[VK_SHIFT] ? 0 : on[VK_RIGHT] - on[VK_LEFT], y = (on[VK_UP] || on['W']) - (on[VK_DOWN] || on['S']); keyTurn = x; if (!x) held = 0; x *= held < 5 && playing ? 30 : 80, y *= 80;  // a short press turns a little, for aiming
    turn = mouseLook && playing ? std::clamp(turn + mouseX.exchange(0) * 0.12, -90.0, 90.0) : 0; if (!playing) mouseX = 0;
    XINPUT_STATE s; int slot = padSlot;
    if (slot >= 0 && focused) {
      if (XInputGetState(slot, &s)) padSlot = -1;
      else {
        auto& g = s.Gamepad; static const struct { WORD x; u32 bit; } PAD[] = {{XINPUT_GAMEPAD_A, 0x8000}, {XINPUT_GAMEPAD_X, 0x4000}, {XINPUT_GAMEPAD_START, 0x1000}, {XINPUT_GAMEPAD_DPAD_UP, 0x0800}, {XINPUT_GAMEPAD_DPAD_DOWN, 0x0400},
          {XINPUT_GAMEPAD_DPAD_LEFT, 0x0200}, {XINPUT_GAMEPAD_DPAD_RIGHT, 0x0100}, {XINPUT_GAMEPAD_LEFT_SHOULDER, 0x0020}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, 0x0010}};
        for (auto& m : PAD) if (g.wButtons & m.x) b |= m.bit;
        if (g.bRightTrigger > 60) b |= 0x2000;
        if (g.bLeftTrigger > 60) b |= 0x0010;
        bool upright = abs(g.sThumbRY) > 2 * abs(g.sThumbRX);  // a crooked step to the side must not change the weapon
        b |= (upright && g.sThumbRY > 16000 ? 8 : 0) | (upright && g.sThumbRY < -16000 ? 4 : 0) | (g.sThumbRX < -16000 ? 2 : 0) | (g.sThumbRX > 16000 ? 1 : 0);
        double lx = g.sThumbLX, ly = g.sThumbLY, n = sqrt(lx * lx + ly * ly);
        if (n > 7849) { double f = std::min(1.0, (n - 7849) / (32000 - 7849)) * 80 / n; x += lx * f, y += ly * f; }
      }
    }
    x = std::clamp(x, -80.0, 80.0); double other = byStick(x); fit = std::clamp(turn, -3 * FULL - other, 3 * FULL - other); if (!forTurn(fit)) fit = 0;  // mouse and stick or arrows together
    return b << 16 | (stick(fit ? forTurn(other + fit) : x, 127) & 255) << 8 | (stick(y, 80) & 255);
  }
  void used() {  // the game read the controller: of the mouse only what did not fit is kept
    turn -= fit, fit = 0, held += keyTurn; for (int k = 0; k < 256; k++) if (seen[k]) tapped[k] = seen[k] = false;
  }
};

// ---- the emulator thread
struct StateHead { char magic[8]; char input[40], dll[40]; u32 expansion, phase; u64 polls, size; };

struct Machine {
  Picture& picture; Input input; Bytes file = slurp(opt.input); Film film{file}; std::vector<Words>& pads = film.pads; Json info{film.facts};
  std::string inputSha = sha1(file.data(), file.size()), dllSha, stateSha;
  u64 reads, code, frame = 0, first = 0, liveFrames = 0; double began = now(); HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  // The frames at which a state was made, 0 = at the take-over. A state empties the emulator's store of translated code, and that moves its timing a little.
  // So every state that is made is also loaded at once (then going on and loading it later are the same), and a repeat does it at the same frames.
  Words saves, knownSaves;
  Words words, known; u64 knownFirst = 0, knownFrames = 0, knownReads = 0; std::string knownHash, knownGame; bool feeding = false;  // words: controller 1 since the take-over. known: the recording that is played
  std::vector<s16> sound = std::vector<s16>(400000); std::wstring message; double messageEnd = 0; u32 quickLoads = 0, watched = 0; int result = 0;

  void wait(double until) {
    double d = until - now(); if (d <= 0) return;
    LARGE_INTEGER t; t.QuadPart = -(LONGLONG)(d * 1e7); SetWaitableTimer(timer, &t, 0, nullptr, nullptr, FALSE); WaitForSingleObject(timer, 1000);
  }
  void say(const std::string& text) { printf("frame %7llu  read %7llu  %7.1f s  %s\n", (unsigned long long)frame, (unsigned long long)n64_polls(), now() - began, text.c_str()); fflush(stdout); }
  void note(const std::wstring& text, double seconds = 2.5) { message = text, messageEnd = now() + seconds; }
  Bytes memory(u32 address, u32 size) { Bytes b(size + 3 & ~3u); n64_read(address, b.data(), (u32)b.size()); b.resize(size); return b; }
  Bytes all() { return memory(0x80000000, opt.expansion ? 0x800000 : 0x400000); }
  std::string hash() { Bytes b = all(); return sha1(b.data(), b.size()); }
  std::string gameHash() {  // the places that the input file lists ("state": address, size, ..), or Mario, all 240 objects, the frame counter
    Bytes b;
    if (auto l = info.numbers("state"); !l.empty()) { for (size_t i = 0; i + 1 < l.size(); i += 2) { Bytes p = memory(l[i], l[i + 1]); b.insert(b.end(), p.begin(), p.end()); } return sha1(b.data(), b.size()); }
    for (auto [at, size] : {std::pair{0x8033B170u, 0xC8u}, {0x8033D488u, 240 * 0x260u}, {0x8032D5D4u, 4u}}) { Bytes p = memory(at, size); b.insert(b.end(), p.begin(), p.end()); }
    return sha1(b.data(), b.size());
  }

  void step() {
    runFrame(); frame++;
    if (opt.watch) {
      u32 v = n64_r32(opt.watch); if (v != watched) { char b[64]; sprintf(b, "%08x = %08x", opt.watch, v); say(b); }
      watched = v;
    }
  }
  void start() {
    std::wstring dll = home + L"n64.dll"; Bytes image = slurp(dll); dllSha = sha1(image.data(), image.size()); HMODULE m = LoadLibraryW(dll.c_str()); if (!m) fail(L"Cannot load " + dll);
#define FIND(r, n, ...) if (!(n64_##n = (r (*)(__VA_ARGS__))(void*)GetProcAddress(m, "n64_" #n))) fail(L"n64.dll has no n64_" #n);
    CALLS(FIND)
    wchar_t full[MAX_PATH * 4]; if (opt.boot.empty()) opt.boot = home + L"program\\boot.bin";
    GetFullPathNameW(opt.boot.c_str(), MAX_PATH * 4, full, nullptr); std::string boot = utf8(full); slurp(full); GetFullPathNameW(opt.rom.c_str(), MAX_PATH * 4, full, nullptr);
    Bytes rom = slurp(full); if (sha1(rom.data(), rom.size()) != ROM_SHA1) fail(L"This is not the US version as a big-endian .z64 file.");
    reads = info.number("take", pads[0].size()), code = std::min(reads, (u64)info.number("loader", 0)); if (opt.expansion < 0) opt.expansion = (int)info.number("expansion", 0);
    pads[0].resize(reads);  // from here on controller 1 is the person's. The others go on in an .m64
    n64_ports(4); if (int e = n64_init(utf8(full).c_str(), boot.c_str(), "", opt.expansion, 0)) fail(e == -4 ? std::wstring(L"The emulator needs a graphics card with a driver for Vulkan 1.1 or newer. An update of the graphics driver often helps.") : format(L"The emulator did not start (%d).", e));
    n64_rob_knob(3, 32); n64_rob_knob(4, opt.phase); n64_rob_knob(5, 5);  // console sound timing, as in play.py
    n64_movie(pads[0].data(), (u32)reads); for (u32 i = 1; i < 4; i++) n64_movie_port(i + 1, pads[i].data(), (u32)pads[i].size());
    if (film.data.size()) n64_device(film.data.data(), (u32)film.data.size(), film.cell, nullptr, 0);  // the data device in port 2
  }

  // The controllers play the same start for every episode, only what the device sends afterwards is different. So one state, taken just before our loader runs, serves all of them.
  std::string startSha() { Words all; for (auto& p : pads) all.insert(all.end(), p.begin(), p.begin() + std::min((size_t)code, p.size())); return sha1(all.data(), all.size() * 4); }
  bool takeKept() {
    FILE* f = _wfopen(opt.kept.c_str(), L"rb"); if (!f) return false;
    fclose(f); Bytes b = slurp(opt.kept); StateHead h{}; if (b.size() < sizeof h) return false;
    memcpy(&h, b.data(), sizeof h); if (memcmp(h.magic, "N64START", 8) || h.size != b.size() - sizeof h || memcmp(h.input, startSha().data(), 40) || memcmp(h.dll, dllSha.data(), 40) || (int)h.expansion != opt.expansion || (int)h.phase != opt.phase) return false;
    stateSha = sha1(b.data(), b.size()); b.erase(b.begin(), b.begin() + sizeof h); put(b); return startKept = true;
  }
  void keep() {
    Bytes b(n64_save_state()); n64_state_copy(b.data()); StateHead h{}; memcpy(h.magic, "N64START", 8); memcpy(h.input, startSha().data(), 40); memcpy(h.dll, dllSha.data(), 40);
    h.expansion = opt.expansion, h.phase = opt.phase, h.polls = n64_polls(), h.size = b.size(); spill(opt.kept, {{(char*)&h, sizeof h}, {(char*)b.data(), b.size()}}); put(b), startKept = true;  // loaded at once, so that this play goes on like the later ones
  }

  // from power-on: exact mode until our loader runs, then the fast mode
  void load() {
    say("start from power-on, " + std::to_string(opt.expansion ? 8 : 4) + " MB, " + std::to_string(reads) + " controller reads"); double t = now(), shown = 0, guess[2] = {0.0645, 0.0003}, each[2] = {guess[0], guess[1]}; u64 from = 0, fromFrame = 0; bool fast = false; u32 runs = (u32)info.number("runs", 0);  // a word that is not 0 any more when our game runs
    bool kept = opt.kept.empty(); if (!kept && !opt.powerOn && takeKept()) kept = true, from = n64_polls(), say("SHORTCUT: begins with the kept state just before our loader, not at power-on");
    for (;;) {
      u64 polls = n64_polls();
      if (!kept && !fast && polls + 20 >= code && polls < code && !n64_r32(DRAWING)) kept = true, keep(), say("the state just before our loader is kept for the next time and for the other episodes");
      if (!fast && polls >= code) n64_recompiler(1, 1), fast = true, from = polls, fromFrame = frame, t = now(), say("our loader runs, fast mode");
      if (polls >= reads && (!runs || n64_r32(runs))) { for (int i = 0; i < 120 && n64_r32(DRAWING); i++) step(), n64_sound(sound.data(), (u32)sound.size()); return; }
      step(); n64_sound(sound.data(), (u32)sound.size());
      if (n64_r32(FAULTED)) say("THE GAME CRASHED"), leave(3);
      if (fast && frame == fromFrame + 7200) fail(L"The game did not start. The glitch at the beginning seems to have missed.");
      if (polls > from) each[fast] = (now() - t + guess[fast] * 1000) / (polls - from + 1000);  // the guess counts as 1000 reads
      if (now() - shown < 0.016) continue;
      double left = (fast ? 0 : (code - polls) * each[0]) + 5, part = std::min(1.0, (double)polls / code * 0.98);
      picture.show(fast ? L"Coin Operated comes in through the controller ports" : format(L"The recorded start plays Super Mario 64 from power-on, about %d:%02d left%ls", (int)left / 60, (int)left % 60, opt.kept.empty() ? L"" : L". Only this once"), part);
      if (opt.shotAt < 0 && now() - began > -opt.shotAt && !opt.shot.empty()) picture.shot(opt.shot), opt.shot.clear();
      picture.flip(); shown = now(); if (commands.exchange(0) & QUIT) leave(0);
      while (asking || paused) Sleep(20);
    }
  }
  void readState() {
    Bytes b = slurp(opt.state); StateHead h; if (b.size() < sizeof h) fail(L"This is not a state file."); memcpy(&h, b.data(), sizeof h);
    if (memcmp(h.magic, "N64PLAY1", 8) || h.size != b.size() - sizeof h) fail(L"This is not a complete state file.");
    if (memcmp(h.input, inputSha.data(), 40)) fail(L"This state was made with another input file."); if (memcmp(h.dll, dllSha.data(), 40)) fail(L"This state was made with another n64.dll.");
    if ((int)h.expansion != opt.expansion || (int)h.phase != opt.phase) fail(format(L"This state needs --expansion %u --phase %u.", h.expansion, h.phase));
    n64_recompiler(1, 1); stateSha = sha1(b.data(), b.size()); saves = {0}; b.erase(b.begin(), b.begin() + sizeof h); put(b);
    say("SHORTCUT: this play begins with a saved state, not at power-on. It proves nothing about the run from power-on.");
  }
  void put(const Bytes& b) { audio.flush(); Sleep(40); if (n64_load_state(b.data(), (u32)b.size())) fail(L"The emulator refuses this state."); }  // the emulator's picture thread has to be done first, loading rebuilds the graphics device
  Words states;  // address of struct Game
  Bytes state() { Bytes b(n64_save_state()); n64_state_copy(b.data()); put(b); if (saves.empty() || saves.back() != liveFrames) saves.push_back((u32)liveFrames); return b; }
  void writeState(const Bytes& b) {
    StateHead h{}; memcpy(h.magic, "N64PLAY1", 8); memcpy(h.input, inputSha.data(), 40); memcpy(h.dll, dllSha.data(), 40); h.expansion = opt.expansion, h.phase = opt.phase, h.polls = n64_polls(), h.size = b.size();
    spill(opt.saveState, {{(char*)&h, sizeof h}, {(char*)b.data(), b.size()}}); say("state saved, " + std::to_string(b.size() >> 10) + " KB. A play from it is a shortcut, not the proof from power-on.");
  }
  void writeRecord(bool end) {
    if (opt.record.empty()) return;
    auto hex = [](const Words& w) { std::string s; s.reserve(w.size() * 12); char b[16]; for (u32 v : w) sprintf(b, "%s\"%08x\"", s.empty() ? "" : ",", v), s += b; return s; }; std::string list = hex(words);
    auto field = [](const char* k, const std::string& v) { return std::string("\"") + k + "\": " + v + ", "; }; auto text = [](const std::string& s) { return "\"" + s + "\""; };
    std::string head = "{" + field("what", text("controller 1, one word per controller read since the take-over")) + field("input_sha1", text(inputSha)) + field("expansion", std::to_string(opt.expansion)) + field("phase", std::to_string(opt.phase)) +
      field("begin", text(stateSha.empty() ? "power-on" : "saved state")) + field("state_sha1", text(stateSha)) + field("quick_loads", std::to_string(quickLoads)) + field("first_read", std::to_string(first)) + "\"saves\": [" + hex(saves) + "], " +
      field("frames", std::to_string(liveFrames)) + field("reads", std::to_string(n64_polls())) + field("memory_sha1", text(end ? hash() : "")) + field("game_sha1", text(end ? gameHash() : "")) + "\"words\": [";
    spill(opt.record, {head, list, "]}"});
  }
  void readRecord() {
    Bytes b = slurp(opt.replay); Json r(std::string_view((const char*)b.data(), b.size())); auto l = r.lists("words"); if (l.empty()) fail(L"The recording has no list \"words\".");
    known = l[0], knownFrames = r.number("frames", 0), knownReads = r.number("reads", 0), knownHash = r.string("memory_sha1"), knownGame = r.string("game_sha1"); if (auto k = r.lists("saves"); !k.empty() && !opt.pure) knownSaves = k[0];
    if (r.string("input_sha1") != inputSha) fail(L"This recording was made with another input file."); knownFirst = r.number("first_read", 0);
    if (r.number("expansion", 0) != opt.expansion || r.number("phase", 0) != opt.phase) fail(L"This recording was made with another --expansion or --phase.");
  }

  // one frame with the person's or the recorded input. Inputs belong to controller reads: a live word is constant for a whole n64_frame(), so counting the reads of the frame gives the exact list.
  void turn() {
    u64 before = n64_polls(), end = first + known.size(); u32 word = 0; bool replay = before < end;
    if (bool p = !replay && (states.empty() || (n64_r32(states[0]) == 1 && !n64_r32(states[0] + 52))); p != playing) playing = p, PostMessageW(window, WM_APP + 1, 0, 0);  // struct Game: state G_PLAY, not paused. The mouse is free in menus and while a recording plays
    if (replay && !feeding) { Words all = pads[0]; all.resize(first); all.insert(all.end(), known.begin(), known.end()); n64_movie(all.data(), (u32)all.size()); feeding = true; }
    if (!replay) n64_pad(word = input.word()), feeding = false; else forget();
    step(); liveFrames++;
    u64 after = n64_polls(); for (u64 i = before; i < after; i++) words.push_back(i < end ? known[i - first] : word);
    if (after > before) input.used();
    if (liveFrames == knownFrames && !knownHash.empty()) {
      bool same = after == knownReads && hash() == knownHash; bool game = after == knownReads && gameHash() == knownGame; result = same ? 0 : game ? 5 : 4;
      say(same ? "REPEAT EXACT: same number of reads and the same memory as in the recording" : game ? "REPEAT OF THE GAME EXACT: same reads, Mario, objects and frame counter. Other memory (sound, buffers) differs" : "REPEAT DIFFERS from the recording"); knownHash.clear();
    }
  }
  void play() {
    first = n64_polls(); if (known.empty()) say("the person has controller 1 now");
    else {
      if (knownFirst != first) fail(L"This recording begins at another controller read.");
      say("playing a recording of " + std::to_string(known.size()) + " controller reads"); if (!opt.pure && (knownSaves.empty() || knownSaves[0]) && !stateSha.empty()) say("note: the recording comes from a play without a state at its beginning, small differences are possible");
    }
    if (info.has("movie_sha1") && info.has("movie_address")) { Bytes b = memory((u32)info.number("movie_address", 0), (u32)info.number("movie_size", 0)); say(std::string("loaded data in memory equal to the input file: ") + (sha1(b.data(), b.size()) == info.string("movie_sha1") ? "yes" : "NO")); }
    if (auto l = info.numbers("state"); !l.empty()) states = {l[l.size() > 2 ? 2 : 0]};
    n64_pad(0); live = true; mouseX = 0; audio.flush(); u32 gaps = audio.gaps, late = audio.late, heard = gaps;
    note(L"Mouse turn   W, A, S, D walk   Click shoot   Space jump   E open   Q, R weapon   Tab map   Enter start", 10);
    struct { Bytes data; u64 polls, frame, live; } quick{}; double due = now(), liveBegan = due, idle = 0, busy = 0, worst = 0, longest = 0, second = now(), saved = now(); int wantSave = 0; u32 slow = 0, slips = 0, count = 0, total = 0; bool shot = opt.shot.empty(), look = mouseLook, quiet = audio.mute, isPaused = false;
    for (;;) {
      u32 c = commands.exchange(0);
      if (c & QUIT || (opt.seconds && liveFrames >= opt.seconds * RATE)) break;
      if (c & SAVE) wantSave = 120;  // at the end of a picture
      if (wantSave && !--wantSave) note(L"No quick save, please press F5 again");
      if (wantSave && !n64_r32(DRAWING)) wantSave = 0, quick = {state(), n64_polls(), frame, liveFrames}, note(L"Quick save"), writeRecord(false), due = now();
      else if (std::find(knownSaves.begin(), knownSaves.end(), (u32)liveFrames) != knownSaves.end() && (saves.empty() || saves.back() != liveFrames)) state(), due = now();
      if (c & LOAD && quick.data.size()) {
        put(quick.data); frame = quick.frame, liveFrames = quick.live, words.resize(quick.polls - first), feeding = false, quickLoads++; while (saves.back() > liveFrames) saves.pop_back();
        note(L"Quick load"); say("quick load"); due = now();
      }
      if (look != mouseLook) look = mouseLook, note(look ? L"Mouse look on: the mouse turns, M switches it off" : L"Mouse look off");
      if (quiet != audio.mute) quiet = audio.mute, note(quiet ? L"Sound off" : L"Sound on");
      if (paused || asking) {
        if (!isPaused) audio.flush(), isPaused = true;
        forget();
        picture.show(L"Pause (P)", -1, false); picture.flip(); Sleep(15); idle += now() - due, due = now(); continue;
      }
      if (isPaused) isPaused = false, due = now();
      double t = now(); turn(); u32 n = n64_sound(sound.data(), (u32)sound.size()); if (!opt.fast) audio.push(sound.data(), n);
      double work = now() - t; busy += work, worst = std::max(worst, work), slow += work > 1 / RATE, count++, total++;
      if (audio.gaps != heard) heard = audio.gaps, say("a gap in the sound");
      if (n64_r32(FAULTED)) note(L"The game crashed. F7 loads the last quick save.", 1);
      due += 1 / RATE; if (!opt.fast) wait(std::min(due, now() + 0.002));  // the picture is ready a moment after n64_frame
      if (!opt.fast || liveFrames % 8 == 0 || !shot) {
        picture.show(now() < messageEnd ? message : L"", -1);
        if (!shot && liveFrames >= opt.shotAt * RATE) picture.shot(opt.shot), shot = true;
        picture.flip();
      }
      if (!opt.fast) wait(due); else due = now();
      longest = std::max(longest, now() - t); if (now() - due > 0.1) due = now(), slips++;
      if (now() - second >= 1) PostMessageW(window, WM_APP, (WPARAM)(count / (now() - second) * 10), (LPARAM)(busy / total * 10000)), second = now(), count = 0;
      if (now() - saved > 20) writeRecord(false), saved = now();
    }
    double spent = now() - liveBegan - idle, level = audio.fill / 48; audio.flush(); writeRecord(true); char b[400]; std::string h = hash();
    sprintf(b, "played %u frames, %zu reads in %.2f s = %.3f frames per second. Emulation %.2f ms per frame, worst %.1f (with picture and waiting %.1f), %u frames above 16.7 ms, %u times behind by more than 0.1 s", total, words.size(), spent, total / spent, busy / std::max(1u, total) * 1000, worst * 1000, longest * 1000, slow, slips); say(b);
    sprintf(b, "sound: device %s, %u gaps, %u late device buffers, ring level %.1f ms, wanted %.1f ms", audio.open ? "open" : "NOT OPEN", audio.gaps - gaps, audio.late - late, level, audio.target / 48.0); say(b);
    say("memory sha1 " + h); if (!opt.dump.empty()) { Bytes m = all(); spill(opt.dump, {{(char*)m.data(), m.size()}}); }
  }
  void run() {
    start();
    if (!opt.replay.empty()) readRecord();
    if (opt.state.empty()) load(); else readState();
    if (!opt.saveState.empty()) writeState(state());
    else if (saves.empty() && knownSaves.size() && !knownSaves[0]) state(), say("the recording began with a state: made and loaded one here to follow it exactly. --pure leaves this out");
    play();
    if (other) {  // F2: the same program once more, and it asks for the episode
      std::wstring line = std::wstring(GetCommandLineW()) + L" --episode 0" + (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION ? L"" : L" --fullscreen"); STARTUPINFOW si{}; si.cb = sizeof si; PROCESS_INFORMATION pi{};
      CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
    }
    leave(result);
  }
};

// ---- without files on the command line: ask for the cartridge once and for the episode, keep everything in the folder "data"
struct Setup {
  Picture& picture; std::wstring data = home + L"data\\", rom;

  static std::wstring wide(const std::string& s) { std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size()); return w; }
  static bool exists(const std::wstring& n) { return GetFileAttributesW(n.c_str()) != INVALID_FILE_ATTRIBUTES; }
  static bool usable(const std::wstring& folder) {
    CreateDirectoryW(folder.c_str(), nullptr); std::wstring n = folder + L"test.tmp"; FILE* f = _wfopen(n.c_str(), L"wb"); if (!f) return false;
    fclose(f); DeleteFileW(n.c_str()); return true;
  }
  static std::wstring pick(const wchar_t* title, const wchar_t* filter) {
    wchar_t name[MAX_PATH * 4] = L""; OPENFILENAMEW o{}; o.lStructSize = sizeof o; o.hwndOwner = window; o.lpstrFilter = filter; o.lpstrFile = name; o.nMaxFile = MAX_PATH * 4; o.lpstrTitle = title; o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) leave(0);
    return name;
  }
  static void tell(const std::wstring& t) { MessageBoxW(window, t.c_str(), TITLE, MB_ICONINFORMATION); }

  bool goodRom(const std::wstring& name) {  // also takes the two other byte orders and keeps a copy in the usual one
    if (!exists(name)) return false;
    Bytes b = slurp(name); if (b.size() != 0x800000) return false;
    int swap = b[0] == 0x37 ? 1 : b[0] == 0x40 ? 3 : 0; if (swap) for (size_t i = 0; i < b.size(); i++) if (size_t j = i ^ swap; j > i) std::swap(b[i], b[j]);
    if (sha1(b.data(), b.size()) != ROM_SHA1) return false;
    rom = name; if (swap) rom = data + L"cartridge.z64", spill(rom, {{(char*)b.data(), b.size()}});
    return true;
  }

  static std::wstring file(int episode) { return home + format(L"episodes\\episode-%d.n64replay", episode); }

  int choose(int last) {
    static const std::vector<std::wstring> rows = {L"1   Outpost Outbreak", L"2   Military Labs", L"3   Event Horizon", L"4   Double Impact"};
    int k = last - 1; POINT before{-1, -1}; GetCursorPos(&before); bool held = true; double began = now(); forget(); menu = true;
    auto hit = [](int vk) { return tapped[vk].exchange(false); };
    for (;;) {
      if (commands.exchange(0) & QUIT) leave(0);
      POINT p; GetCursorPos(&p); bool moved = p.x != before.x || p.y != before.y; before = p; ScreenToClient(window, &p);
      int over = picture.page(L"Coin Operated", rows, k, L"Which episode?   Arrows and Enter, 1 to 4, or a click.   F2 brings you back here", p); picture.flip();
      if (opt.shotAt < 0 && !opt.shot.empty() && now() - began > -opt.shotAt) picture.shot(opt.shot), leave(0);
      if (moved && over >= 0) k = over;
      int step = 0, take = -1; if (hit(VK_UP) || hit('W')) step--; if (hit(VK_DOWN) || hit('S')) step++;
      if (hit(VK_RETURN) || hit(VK_SPACE)) take = k;
      if (hit(VK_LBUTTON) && over >= 0) take = over;
      for (int i = 0; i < 4; i++) if (hit('1' + i) || hit(VK_NUMPAD1 + i)) take = i;
      XINPUT_STATE s; int slot = padSlot;
      if (slot >= 0 && focused && !XInputGetState(slot, &s)) {
        auto& g = s.Gamepad; int d = (g.wButtons & XINPUT_GAMEPAD_DPAD_DOWN || g.sThumbLY < -16000) - (g.wButtons & XINPUT_GAMEPAD_DPAD_UP || g.sThumbLY > 16000); bool a = g.wButtons & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START);
        if (!held && d) step = d;
        if (!held && a) take = k;
        held = d || a;
      }
      k = (k + step + 4) % 4;
      if (take >= 0) { menu = false, paused = false; releaseAll(), forget(); return take + 1; }
      Sleep(15);
    }
  }

  void run() {
    if (!usable(data)) {
      wchar_t* p; if (SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) fail(L"There is no folder to write to."); data = std::wstring(p) + L"\\Coin Operated\\"; CoTaskMemFree(p);
      if (!usable(data)) fail(L"Cannot write to " + data);
    }
    for (int e = 1; e <= 4; e++) if (!exists(file(e))) fail(file(e) + L" is missing. Was the whole folder unpacked?");
    std::wstring list = data + L"files.txt"; std::string lines[2];  // the cartridge, the last episode
    if (exists(list)) { Bytes b = slurp(list); size_t k = 0; for (u8 c : b) if (c == '\n') { if (++k > 1) break; } else if (c != '\r') lines[k] += (char)c; }
    rom = wide(lines[0]); int last = lines[1].size() == 1 && lines[1][0] >= '1' && lines[1][0] <= '4' ? lines[1][0] - '0' : 1;
    if (!goodRom(rom)) {
      tell(L"Coin Operated runs inside Super Mario 64, which is not included. You need your own copy of it, the US version, as a ROM file (.z64, .n64 or .v64).\n\nPlease choose it now. It is only read, and nothing leaves this computer.");
      while (!goodRom(pick(L"Super Mario 64 (US)", L"Nintendo 64 ROM\0*.z64;*.n64;*.v64\0All files\0*.*\0"))) tell(L"This is not the unmodified US version of Super Mario 64. Other versions do not work, the start needs exactly this one.");
      spill(list, {utf8(rom) + "\n" + std::to_string(last) + "\n"});
    }
    if (opt.episode < 1 || opt.episode > 4) opt.episode = choose(last);
    spill(list, {utf8(rom) + "\n" + std::to_string(opt.episode) + "\n"});
    opt.rom = rom, opt.input = file(opt.episode), opt.kept = data + L"start.state";
  }
};

// ---- window
static void clip() {  // mouse look keeps the pointer inside the window
  static bool held = false; bool want = mouseLook && playing && focused && !asking && !paused; RECT r;
  if (want) GetClientRect(window, &r), MapWindowPoints(window, nullptr, (POINT*)&r, 2), ClipCursor(&r); else if (held) ClipCursor(nullptr);
  held = want;
}

static void fullscreen() {
  static WINDOWPLACEMENT before{sizeof before}; LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
  if (style & WS_CAPTION) {
    MONITORINFO m{sizeof m}; GetWindowPlacement(window, &before); GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &m); SetWindowLongPtrW(window, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
    SetWindowPos(window, opt.background ? HWND_BOTTOM : HWND_TOP, m.rcMonitor.left, m.rcMonitor.top, m.rcMonitor.right - m.rcMonitor.left, m.rcMonitor.bottom - m.rcMonitor.top, SWP_FRAMECHANGED | (opt.background ? SWP_NOACTIVATE : 0));
  } else { SetWindowLongPtrW(window, GWL_STYLE, style | WS_OVERLAPPEDWINDOW); SetWindowPlacement(window, &before); SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED); }
}

static LRESULT CALLBACK proc(HWND hwnd, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
  case WM_KEYDOWN: case WM_SYSKEYDOWN:
    if (m == WM_SYSKEYDOWN && w != VK_F10) break;
    if (l & 1 << 30) return 0;  // the key repeats
    press(w & 255);
    if (w == 'P') paused = !paused, clip();
    if (w == 'M') mouseLook = !mouseLook, mouseX = 0, clip();
    if (w == VK_F2 && live && !opt.kept.empty()) PostMessageW(hwnd, WM_APP + 2, 0, 0);
    if (w == VK_F5) commands |= SAVE;
    if (w == VK_F7) commands |= LOAD;
    if (w == VK_F8) sharp = !sharp;
    if (w == VK_F9) audio.mute = !audio.mute;
    if (w == VK_F11) fullscreen(), clip();
    if (w == VK_ESCAPE) PostMessageW(hwnd, WM_CLOSE, 0, 0);
    return 0;
  case WM_KEYUP: case WM_SYSKEYUP: key[w & 255] = false; if (m == WM_SYSKEYUP) break; return 0;
  case WM_LBUTTONDOWN: press(VK_LBUTTON); SetCapture(hwnd); return 0;
  case WM_LBUTTONUP: key[VK_LBUTTON] = false; ReleaseCapture(); return 0;
  case WM_MOUSEACTIVATE: return focused ? MA_ACTIVATE : MA_ACTIVATEANDEAT;  // the click that brings the window to the front does not shoot
  case WM_SETFOCUS: focused = true; clip(); return 0;
  case WM_KILLFOCUS: focused = false; releaseAll(); clip(); return 0;
  case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT && ((mouseLook && playing && focused && !paused) || (!menu && !(GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CAPTION)))) { SetCursor(nullptr); return TRUE; } break;
  case WM_INPUT: { RAWINPUT r; UINT n = sizeof r; if (mouseLook && GetRawInputData((HRAWINPUT)l, RID_INPUT, &r, &n, sizeof(RAWINPUTHEADER)) != ~0u && r.header.dwType == RIM_TYPEMOUSE && !(r.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) mouseX += r.data.mouse.lLastX; break; }
  case WM_SIZE: clientW = LOWORD(l), clientH = HIWORD(l); clip(); return 0;
  case WM_MOVE: clip(); return 0;
  case WM_DPICHANGED: { auto* r = (RECT*)l; SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); return 0; }
  case WM_TIMER: if (padSlot < 0) { XINPUT_STATE s; for (int i = 0; i < 4; i++) if (!XInputGetState(i, &s)) { padSlot = i; break; } } return 0;
  case WM_APP + 1: clip(); return 0;
  case WM_APP: SetWindowTextW(hwnd, format(L"%ls - %.1f frames per second, %.1f of 16.7 ms used", TITLE, w / 10.0, l / 10.0).c_str()); return 0;
  case WM_ERASEBKGND: return 1;
  case WM_APP + 2: {
    if (asking) return 0;
    asking = true; clip(); if (MessageBoxW(hwnd, L"Choose another episode?\n\nThis game ends here. To come back to it later, write down the password of the pause page.", TITLE, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) other = true, commands |= QUIT;
    asking = false; releaseAll(); clip(); return 0;
  }
  case WM_CLOSE: {
    if (menu) { commands |= QUIT; return 0; }
    if (asking) return 0;
    asking = true; clip(); bool go = MessageBoxW(hwnd, live || startKept ? L"Quit the game?" : L"Quit? The start has to be played again from power-on next time.", TITLE, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
    if (go) commands |= QUIT;
    asking = false; releaseAll(); clip(); return 0;
  }
  }
  return DefWindowProcW(hwnd, m, w, l);
}

int wmain(int argc, wchar_t** argv) {
  std::vector<std::wstring> plain;
  for (int i = 1; i < argc; i++) opt.background |= !wcscmp(argv[i], L"--background");
  for (int i = 1; i < argc; i++) {
    std::wstring a = argv[i]; auto is = [&](const wchar_t* n) { return a == n; }; if (a.compare(0, 2, L"--")) { plain.push_back(a); continue; }
    if (is(L"--mute")) { opt.mute = true; continue; } if (is(L"--fullscreen")) { opt.full = true; continue; } if (is(L"--fast")) { opt.fast = true; continue; } if (is(L"--background")) continue; if (is(L"--pure")) { opt.pure = true; continue; } if (is(L"--from-power-on")) { opt.powerOn = true; continue; } if (is(L"--help")) { puts(USAGE); return 0; }
    if (i + 1 >= argc) fail(L"What comes after " + a + L"?"); std::wstring v = argv[++i];
    if (is(L"--expansion")) opt.expansion = _wtoi(v.c_str()) != 0; else if (is(L"--state")) opt.state = v; else if (is(L"--save-state")) opt.saveState = v; else if (is(L"--record")) opt.record = v; else if (is(L"--replay")) opt.replay = v;
    else if (is(L"--boot")) opt.boot = v; else if (is(L"--phase")) opt.phase = _wtoi(v.c_str()); else if (is(L"--episode")) { opt.episode = _wtoi(v.c_str()); if (!opt.episode) opt.powerOn = false; } else if (is(L"--shot")) opt.shot = v; else if (is(L"--dump")) opt.dump = v; else if (is(L"--shot-at")) opt.shotAt = _wtof(v.c_str());
    else if (is(L"--seconds")) opt.seconds = _wtof(v.c_str()); else if (is(L"--watch")) opt.watch = wcstoul(v.c_str(), nullptr, 16); else if (is(L"--upscale")) _wputenv_s(L"N64_UPSCALE", v.c_str()); else fail(L"Unknown option " + a);
  }
  wchar_t exe[MAX_PATH * 4]; GetModuleFileNameW(nullptr, exe, MAX_PATH * 4); home = exe; home.resize(home.rfind(L'\\') + 1);
  if (plain.size() == 1 || plain.size() > 2) { puts(USAGE); return 2; }
  if (plain.size() == 2) opt.rom = plain[0], opt.input = plain[1]; else if (!_wgetenv(L"N64_UPSCALE")) _wputenv_s(L"N64_UPSCALE", L"2");
  audio.mute = opt.mute;
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); timeBeginPeriod(1); SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
  PROCESS_POWER_THROTTLING_STATE full{PROCESS_POWER_THROTTLING_CURRENT_VERSION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION, 0}; SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &full, sizeof full);
  WNDCLASSEXW c{sizeof c}; c.lpfnWndProc = proc; c.hInstance = GetModuleHandleW(nullptr); c.hCursor = LoadCursorW(nullptr, IDC_ARROW); c.hIcon = LoadIconW(c.hInstance, MAKEINTRESOURCEW(1)); if (!c.hIcon) c.hIcon = LoadIconW(nullptr, IDI_APPLICATION); c.lpszClassName = L"coin-operated"; RegisterClassExW(&c);
  int d = GetDpiForSystem(); RECT r{0, 0, 960 * d / 96, 720 * d / 96}; AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, d);
  window = CreateWindowExW(opt.background ? WS_EX_NOACTIVATE : 0, c.lpszClassName, TITLE, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, c.hInstance, nullptr);
  GetClientRect(window, &r); clientW = r.right, clientH = r.bottom;
  RAWINPUTDEVICE mouse{1, 2, 0, window}; RegisterRawInputDevices(&mouse, 1, sizeof mouse); SetTimer(window, 1, 2000, nullptr); SendMessageW(window, WM_TIMER, 1, 0);
  if (opt.background) SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW); else ShowWindow(window, SW_SHOWNORMAL);
  if (opt.full) fullscreen();
  if (!opt.fast) std::thread([] { audio.run(); }).detach();
  std::thread([] {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); static Picture picture; picture.open();
    if (opt.input.empty()) Setup{picture}.run();
    static Machine* m = new Machine{picture}; m->run();
  }).detach();
  for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;) DispatchMessageW(&m);
  return 0;
}
