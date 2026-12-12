#include "gpu/texturedumper.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef _WIN32
#include <wincodec.h>
#include <wrl/client.h>
#else
// breakdown-recomp patch (native Linux build): PNG through SDL, the pack folder watched with inotify
#include <SDL3/SDL.h>
#include <sys/inotify.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <cwchar>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "app/app.h"
#include "core/log.h"
#include "gpu/ai_upscale.h"  // breakdown-recomp patch
#include "gpu/shaders.h"

// breakdown-recomp patch: the AI textures' block compression (sdk/third_party/stb, public domain)
#define STB_DXT_IMPLEMENTATION
#define STB_DXT_STATIC
#include "../../third_party/stb/stb_dxt.h"

#ifdef _WIN32
using Microsoft::WRL::ComPtr;
#endif

namespace gpu::texturedumper {

namespace {

namespace fs = std::filesystem;

constexpr size_t kKeyDigits = 16;
constexpr uint32_t kMaxSide = 16384;  // D3D12's 2D texture limit
constexpr uint32_t kDumpDds = 1;      // texture_dump_format
constexpr size_t kPaletteBytes = 256 * 4;
constexpr auto kSettle = std::chrono::milliseconds(500);  // files still being copied in
constexpr uint32_t kWatchRetry = 120;  // presents between tries while the pack folder is missing
#ifdef _WIN32
constexpr DWORD kPackChanges = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                               FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE;
#endif

using Clock = std::chrono::steady_clock;

// the settings as Update latched them, the render thread's
struct Latched {
    bool replacing = false;
    bool dumping = false;
    uint32_t format = 0;
    uint32_t ai = 0;  // breakdown-recomp patch: AI textures, 0 off, 2 or 4 times each way
    std::string pack;  // breakdown-recomp patch: the texture pack's folder in textures\replacement, empty: all of it
    bool operator==(const Latched&) const = default;
};

struct Pack {
    Latched set;
    uint32_t generation = 1;
    fs::path pack_dir;
    fs::path dump_dir;
    std::unordered_map<uint64_t, fs::path> files;  // by the key in their names; written by Update alone
#ifdef _WIN32
    HANDLE watch = INVALID_HANDLE_VALUE;           // changes under pack_dir
#else
    int watch = -1;                                // breakdown-recomp patch: an inotify on pack_dir
#endif
    uint32_t watch_tries = 0;
    std::optional<Clock::time_point> changed;      // the last change seen, not listed yet
    std::once_flag worker;
    std::mutex lock;                               // everything below
    uint32_t revision = 0;                         // a load started before the pack was listed again is dropped
    std::condition_variable wake;
    std::deque<std::function<void()>> jobs;
    std::unordered_set<uint64_t> asked;
    std::unordered_map<uint64_t, std::optional<Image>> loaded;  // empty: the file did not load
    std::unordered_set<uint64_t> dumped;
    // breakdown-recomp patch: Provide's images; changed is taken by Update, count read without the lock
    std::unordered_map<uint64_t, Image> builtin;
    std::atomic<bool> builtin_changed{false};
    std::atomic<size_t> builtin_count{0};
    // breakdown-recomp patch: ProvidePatch's makers, by the bytes' key without the palette; their images go into
    // builtin under that key once a texture with those bytes is keyed
    std::unordered_map<uint64_t, std::function<bool(const Image&, Image&)>> patches;
    std::atomic<size_t> patch_count{0};
    // breakdown-recomp patch: AI textures (F1 > Graphics). A known texture's key (KnownForAi) becomes the AI key
    // (AiKey), drawn from textures\ai\<2x|4x|8x>\<key>.dds once that is made (on the AI thread) or loaded
    fs::path ai_dir;
    std::unordered_set<uint64_t> ai_files;  // the AI keys with a file in ai_dir; written by Update alone
    std::unordered_set<uint64_t> ai_keep;   // bytes keys left as the console's (kAiKeepOriginal, keep-original.txt)
    std::unordered_set<uint64_t> ai_keys;   // every AI key Key handed out since the setting was latched
    std::unordered_map<uint64_t, uint64_t> ai_from;  // an AI key's console texture key, which Dump names it by
    std::unordered_map<uint64_t, Image> ai_src;  // the console's image (RGBA8) of an AI key with no file yet
    std::deque<std::function<void()>> ai_jobs;
    std::condition_variable ai_wake;
    std::once_flag ai_worker;
    bool ai_failed = false;
};

Pack g;

// Worker

void Work() {
#ifdef _WIN32
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
#endif
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock l(g.lock);
            g.wake.wait(l, [] { return !g.jobs.empty(); });
            job = std::move(g.jobs.front());
            g.jobs.pop_front();
        }
        job();
    }
}

void Post(std::function<void()> job) {
    std::call_once(g.worker, [] { std::thread(Work).detach(); });
    {
        std::lock_guard l(g.lock);
        g.jobs.push_back(std::move(job));
    }
    g.wake.notify_one();
}

// breakdown-recomp patch: the AI thread, upscales one texture at a time beside the pack's loading
void AiWork() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock l(g.lock);
            g.ai_wake.wait(l, [] { return !g.ai_jobs.empty(); });
            job = std::move(g.ai_jobs.front());
            g.ai_jobs.pop_front();
        }
        job();
    }
}

void PostAi(std::function<void()> job) {
    std::call_once(g.ai_worker, [] { std::thread(AiWork).detach(); });
    {
        std::lock_guard l(g.lock);
        g.ai_jobs.push_back(std::move(job));
    }
    g.ai_wake.notify_one();
}

// Formats

DXGI_FORMAT UploadFormat(Host h) {
    switch (h) {
        case Host::BGRA8: return DXGI_FORMAT_B8G8R8A8_UNORM;
        case Host::BC1: return DXGI_FORMAT_BC1_UNORM;
        case Host::BC2: return DXGI_FORMAT_BC2_UNORM;
        case Host::BC3: return DXGI_FORMAT_BC3_UNORM;
        default: return DXGI_FORMAT_UNKNOWN;
    }
}

bool Uncompressed(DXGI_FORMAT f) { return f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_UNORM; }

struct LevelShape {
    uint32_t pitch;
    uint32_t rows;
};

// pitch 0: a format packs cannot use
LevelShape Shape(DXGI_FORMAT f, uint32_t w, uint32_t h) {
    uint32_t blocks_x = std::max(1u, (w + 3) / 4);
    uint32_t blocks_y = std::max(1u, (h + 3) / 4);
    switch (f) {
        case DXGI_FORMAT_BC1_UNORM: return {blocks_x * 8, blocks_y};
        case DXGI_FORMAT_BC2_UNORM:
        case DXGI_FORMAT_BC3_UNORM:
        case DXGI_FORMAT_BC7_UNORM: return {blocks_x * 16, blocks_y};
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM: return {w * 4, h};
        default: return {0, 0};
    }
}

uint32_t FullChain(uint32_t w, uint32_t h) {
    uint32_t n = 1;
    while ((std::max(w, h) >> n) > 0) n++;
    return n;
}

// Names

// the 16 hex digit part of a name such as 256x256_0123456789abcdef_DXT1, 0 without one
uint64_t KeyInName(const std::wstring& stem) {
    size_t start = 0;
    while (start < stem.size()) {
        size_t end = std::min(stem.find(L'_', start), stem.size());
        std::wstring part = stem.substr(start, end - start);
        if (part.size() == kKeyDigits && part.find_first_not_of(L"0123456789abcdefABCDEF") == std::wstring::npos) {
            return std::wcstoull(part.c_str(), nullptr, 16);
        }
        start = end + 1;
    }
    return 0;
}

std::string DumpName(uint64_t key, const TextureDesc& d, const char* extension) {
    char name[96];
    std::snprintf(name, sizeof(name), "%ux%u_%016llx_%s.%s", d.width, d.height, static_cast<unsigned long long>(key),
                  Format(d.format).name, extension);
    return name;
}

std::string Utf8(const fs::path& p) {
    std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

// breakdown-recomp patch: the file's extension is ext (".dds"), any case, on either system
bool ExtIs(const fs::path& p, const char* ext) {
    std::string e = Utf8(p.extension());
    for (char& c : e) c = char(std::tolower(static_cast<unsigned char>(c)));
    return e == ext;
}

void ListPack(const fs::path& dir) {
    g.files.clear();
    std::error_code ec;
    fs::recursive_directory_iterator it(dir, ec);
    for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const fs::path& p = it->path();
        bool image = ExtIs(p, ".dds") || ExtIs(p, ".png");
        uint64_t key = image ? KeyInName(p.stem().wstring()) : 0;
        if (key) g.files.emplace(key, p);
    }
    LOGR("texture pack: %zu images in %s", g.files.size(), Utf8(dir).c_str());
}

// DDS files

constexpr uint32_t FourCC(const char (&s)[5]) {
    return uint32_t(uint8_t(s[0])) | uint32_t(uint8_t(s[1])) << 8 | uint32_t(uint8_t(s[2])) << 16 |
           uint32_t(uint8_t(s[3])) << 24;
}

// "DDS " then DDS_HEADER, byte offsets from the file start; DDS_HEADER_DXT10 follows when the FourCC is DX10
constexpr uint32_t kDdsMagic = FourCC("DDS ");
constexpr size_t kDdsSize = 4;
constexpr size_t kDdsFlags = 8;
constexpr size_t kDdsHeight = 12;
constexpr size_t kDdsWidth = 16;
constexpr size_t kDdsPitch = 20;
constexpr size_t kDdsMipCount = 28;
constexpr size_t kDdsPixelSize = 76;
constexpr size_t kDdsPixelFlags = 80;
constexpr size_t kDdsFourCC = 84;
constexpr size_t kDdsBitCount = 88;
constexpr size_t kDdsRedMask = 92;
constexpr size_t kDdsGreenMask = 96;
constexpr size_t kDdsBlueMask = 100;
constexpr size_t kDdsAlphaMask = 104;
constexpr size_t kDdsCaps = 108;
constexpr size_t kDdsHeaderBytes = 128;
constexpr size_t kDx10Format = 128;
constexpr size_t kDx10HeaderBytes = 148;

// DDS_HEADER field values
constexpr uint32_t kDdsHeaderSize = 124;
constexpr uint32_t kDdsPixelFormatSize = 32;
constexpr uint32_t kDdsdRequired = 0x1007;  // caps, height, width, pixel format
constexpr uint32_t kDdsdPitch = 0x8;
constexpr uint32_t kDdsdMipCount = 0x20000;
constexpr uint32_t kDdsdLinearSize = 0x80000;
constexpr uint32_t kDdpfAlphaPixels = 0x1;
constexpr uint32_t kDdpfFourCC = 0x4;
constexpr uint32_t kDdpfRgb = 0x40;
constexpr uint32_t kCapsComplex = 0x8;
constexpr uint32_t kCapsTexture = 0x1000;
constexpr uint32_t kCapsMipmap = 0x400000;
constexpr uint32_t kRedOfBgra = 0x00FF0000;
constexpr uint32_t kGreenMask = 0x0000FF00;
constexpr uint32_t kBlueOfBgra = 0x000000FF;
constexpr uint32_t kRedOfRgba = 0x000000FF;
constexpr uint32_t kAlphaMask = 0xFF000000;

uint32_t Read32(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v;
    std::memcpy(&v, &b[at], 4);
    return v;
}

void Write32(std::vector<uint8_t>& b, size_t at, uint32_t v) { std::memcpy(&b[at], &v, 4); }

// data: where level 0 starts
DXGI_FORMAT DdsFormat(const std::vector<uint8_t>& f, size_t& data) {
    data = kDdsHeaderBytes;
    uint32_t flags = Read32(f, kDdsPixelFlags);
    uint32_t cc = Read32(f, kDdsFourCC);
    if (flags & kDdpfFourCC) {
        if (cc == FourCC("DXT1")) return DXGI_FORMAT_BC1_UNORM;
        if (cc == FourCC("DXT3")) return DXGI_FORMAT_BC2_UNORM;
        if (cc == FourCC("DXT5")) return DXGI_FORMAT_BC3_UNORM;
        if (cc != FourCC("DX10") || f.size() < kDx10HeaderBytes) return DXGI_FORMAT_UNKNOWN;
        data = kDx10HeaderBytes;
        auto dx10 = DXGI_FORMAT(Read32(f, kDx10Format));
        return Shape(dx10, 1, 1).pitch ? dx10 : DXGI_FORMAT_UNKNOWN;
    }
    if (!(flags & kDdpfRgb) || Read32(f, kDdsBitCount) != 32) return DXGI_FORMAT_UNKNOWN;
    uint32_t red = Read32(f, kDdsRedMask);
    if (red == kRedOfBgra) return DXGI_FORMAT_B8G8R8A8_UNORM;
    return red == kRedOfRgba ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_UNKNOWN;
}

// X8R8G8B8 and the like: alpha bytes left undefined
void MakeOpaque(Image& img) {
    for (Level& l : img.levels) {
        for (size_t i = 3; i < l.px.size(); i += 4) l.px[i] = 0xFF;
    }
}

bool ReadDds(const fs::path& path, Image& img) {
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> f{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (f.size() < kDdsHeaderBytes || Read32(f, 0) != kDdsMagic) return false;
    size_t at = 0;
    img.format = DdsFormat(f, at);
    img.width = Read32(f, kDdsWidth);
    img.height = Read32(f, kDdsHeight);
    if (img.format == DXGI_FORMAT_UNKNOWN || !img.width || !img.height) return false;
    if (img.width > kMaxSide || img.height > kMaxSide) return false;
    uint32_t mips = Read32(f, kDdsFlags) & kDdsdMipCount ? Read32(f, kDdsMipCount) : 1;
    uint32_t levels = std::clamp(mips, 1u, FullChain(img.width, img.height));
    for (uint32_t l = 0; l < levels; l++) {
        LevelShape s = Shape(img.format, std::max(img.width >> l, 1u), std::max(img.height >> l, 1u));
        size_t bytes = size_t(s.pitch) * s.rows;
        if (at + bytes > f.size()) break;  // short file: the levels it holds
        img.levels.push_back({std::vector<uint8_t>(f.begin() + at, f.begin() + at + bytes), s.pitch});
        at += bytes;
    }
    uint32_t flags = Read32(f, kDdsPixelFlags);
    if (!(flags & kDdpfFourCC) && !(flags & kDdpfAlphaPixels)) MakeOpaque(img);
    return !img.levels.empty();
}

std::vector<uint8_t> DdsHeader(const Image& img) {
    std::vector<uint8_t> h(kDdsHeaderBytes);
    bool bc = !Uncompressed(img.format);
    uint32_t levels = uint32_t(img.levels.size());
    const Level& top = img.levels[0];
    Write32(h, 0, kDdsMagic);
    Write32(h, kDdsSize, kDdsHeaderSize);
    Write32(h, kDdsFlags, kDdsdRequired | kDdsdMipCount | (bc ? kDdsdLinearSize : kDdsdPitch));
    Write32(h, kDdsHeight, img.height);
    Write32(h, kDdsWidth, img.width);
    Write32(h, kDdsPitch, bc ? uint32_t(top.px.size()) : top.pitch);
    Write32(h, kDdsMipCount, levels);
    Write32(h, kDdsPixelSize, kDdsPixelFormatSize);
    Write32(h, kDdsCaps, kCapsTexture | (levels > 1 ? kCapsComplex | kCapsMipmap : 0));
    if (bc) {
        uint32_t cc = FourCC("DXT1");
        if (img.format == DXGI_FORMAT_BC2_UNORM) cc = FourCC("DXT3");
        if (img.format == DXGI_FORMAT_BC3_UNORM) cc = FourCC("DXT5");
        Write32(h, kDdsPixelFlags, kDdpfFourCC);
        Write32(h, kDdsFourCC, cc);
        return h;
    }
    Write32(h, kDdsPixelFlags, kDdpfRgb | kDdpfAlphaPixels);
    Write32(h, kDdsBitCount, 32);
    Write32(h, kDdsRedMask, kRedOfBgra);
    Write32(h, kDdsGreenMask, kGreenMask);
    Write32(h, kDdsBlueMask, kBlueOfBgra);
    Write32(h, kDdsAlphaMask, kAlphaMask);
    return h;
}

void WriteDds(const fs::path& path, const Image& img) {
    std::error_code ec;
    if (fs::exists(path, ec)) return;
    std::ofstream out(path, std::ios::binary);
    std::vector<uint8_t> header = DdsHeader(img);
    out.write(reinterpret_cast<const char*>(header.data()), std::streamsize(header.size()));
    for (const Level& l : img.levels) {
        out.write(reinterpret_cast<const char*>(l.px.data()), std::streamsize(l.px.size()));
    }
    if (!out) LOGE("texture dump: %s not written", Utf8(path).c_str());
}

#ifndef _WIN32
// breakdown-recomp patch (native Linux build): PNG files through SDL (level 0 as BGRA; a block compressed texture is
// dumped as DDS only)
void WritePng(const fs::path& path, const Image& img) {
    std::error_code ec;
    if (fs::exists(path, ec)) return;
    if (!Uncompressed(img.format)) {
        static bool told = false;
        if (!told) LOGI("texture dump: block compressed textures are dumped as DDS only on Linux");
        told = true;
        return;
    }
    const Level& top = img.levels[0];
    SDL_PixelFormat f = img.format == DXGI_FORMAT_B8G8R8A8_UNORM ? SDL_PIXELFORMAT_ARGB8888 : SDL_PIXELFORMAT_ABGR8888;
    SDL_Surface* surface = SDL_CreateSurfaceFrom(int(img.width), int(img.height), f, const_cast<uint8_t*>(top.px.data()),
                                                 int(top.pitch));
    if (!surface || !SDL_SavePNG(surface, Utf8(path).c_str()))
        LOGE("texture dump: %s not written (%s)", Utf8(path).c_str(), SDL_GetError());
    if (surface) SDL_DestroySurface(surface);
}

bool ReadPng(const fs::path& path, Image& img) {
    SDL_Surface* loaded = SDL_LoadPNG(Utf8(path).c_str());
    if (!loaded) return false;
    SDL_Surface* bgra = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_ARGB8888);
    SDL_DestroySurface(loaded);
    if (!bgra) return false;
    uint32_t w = uint32_t(bgra->w), h = uint32_t(bgra->h);
    bool ok = w && h && w <= kMaxSide && h <= kMaxSide;
    if (ok) {
        Level top{std::vector<uint8_t>(size_t(w) * h * 4), w * 4};
        for (uint32_t y = 0; y < h; y++)
            std::memcpy(top.px.data() + size_t(y) * top.pitch, static_cast<const uint8_t*>(bgra->pixels) + size_t(y) * bgra->pitch,
                        top.pitch);
        img.format = DXGI_FORMAT_B8G8R8A8_UNORM;
        img.width = w;
        img.height = h;
        img.levels.push_back(std::move(top));
    }
    SDL_DestroySurface(bgra);
    return ok;
}
#else
// PNG and other WIC files

IWICImagingFactory* Wic() {
    static ComPtr<IWICImagingFactory> wic;  // the worker's
    if (!wic) CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
    return wic.Get();
}

// level 0 as BGRA: WIC's DDS decoder unpacks the BC formats
HRESULT LevelZeroBitmap(IWICImagingFactory* wic, const Image& img, std::vector<uint8_t>& dds,
                        ComPtr<IWICBitmapSource>& out) {
    const Level& top = img.levels[0];
    if (Uncompressed(img.format)) {
        ComPtr<IWICBitmap> bitmap;
        HRESULT hr = wic->CreateBitmapFromMemory(img.width, img.height, GUID_WICPixelFormat32bppBGRA, top.pitch,
                                                 UINT(top.px.size()), const_cast<BYTE*>(top.px.data()), &bitmap);
        out = bitmap;
        return hr;
    }
    Image first{img.format, img.width, img.height, {top}};
    dds = DdsHeader(first);
    dds.insert(dds.end(), top.px.begin(), top.px.end());
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    HRESULT hr = wic->CreateStream(&stream);
    if (SUCCEEDED(hr)) hr = stream->InitializeFromMemory(dds.data(), DWORD(dds.size()));
    if (SUCCEEDED(hr)) {
        hr = wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    }
    if (SUCCEEDED(hr)) hr = decoder->GetFrame(0, &frame);
    if (SUCCEEDED(hr)) hr = WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA, frame.Get(), &out);
    return hr;
}

void WritePng(const fs::path& path, const Image& img) {
    std::error_code ec;
    if (fs::exists(path, ec)) return;
    IWICImagingFactory* wic = Wic();
    std::vector<uint8_t> dds;  // the source reads it until the frame is written
    ComPtr<IWICBitmapSource> bgra;
    ComPtr<IWICStream> file;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    HRESULT hr = wic ? LevelZeroBitmap(wic, img, dds, bgra) : E_FAIL;
    if (SUCCEEDED(hr)) hr = wic->CreateStream(&file);
    if (SUCCEEDED(hr)) hr = file->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
    if (SUCCEEDED(hr)) hr = wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
    if (SUCCEEDED(hr)) hr = encoder->Initialize(file.Get(), WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) hr = encoder->CreateNewFrame(&frame, nullptr);
    if (SUCCEEDED(hr)) hr = frame->Initialize(nullptr);
    if (SUCCEEDED(hr)) hr = frame->SetSize(img.width, img.height);
    if (SUCCEEDED(hr)) hr = frame->SetPixelFormat(&format);
    if (SUCCEEDED(hr)) hr = frame->WriteSource(bgra.Get(), nullptr);
    if (SUCCEEDED(hr)) hr = frame->Commit();
    if (SUCCEEDED(hr)) hr = encoder->Commit();
    if (FAILED(hr)) LOGE("texture dump: %s not written (0x%08lx)", Utf8(path).c_str(), static_cast<unsigned long>(hr));
}

bool ReadPng(const fs::path& path, Image& img) {
    IWICImagingFactory* wic = Wic();
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapSource> bgra;
    HRESULT hr = wic ? S_OK : E_FAIL;
    if (SUCCEEDED(hr)) {
        hr = wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                            &decoder);
    }
    if (SUCCEEDED(hr)) hr = decoder->GetFrame(0, &frame);
    if (SUCCEEDED(hr)) hr = WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA, frame.Get(), &bgra);
    UINT w = 0;
    UINT h = 0;
    if (SUCCEEDED(hr)) hr = bgra->GetSize(&w, &h);
    if (FAILED(hr) || !w || !h || w > kMaxSide || h > kMaxSide) return false;
    Level top{std::vector<uint8_t>(size_t(w) * h * 4), w * 4};
    if (FAILED(bgra->CopyPixels(nullptr, top.pitch, UINT(top.px.size()), top.px.data()))) return false;
    img.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    img.width = w;
    img.height = h;
    img.levels.push_back(std::move(top));
    return true;
}
#endif

// Mipmaps

// one 2x2 box of src, its far row and column clamped to the level's edge
void AverageBox(const Level& src, uint32_t w, uint32_t h, uint32_t x, uint32_t y, uint8_t* out) {
    const uint8_t* row0 = &src.px[size_t(y * 2) * src.pitch];
    const uint8_t* row1 = &src.px[size_t(std::min(y * 2 + 1, h - 1)) * src.pitch];
    uint32_t x0 = x * 2 * 4;
    uint32_t x1 = std::min(x * 2 + 1, w - 1) * 4;
    for (uint32_t c = 0; c < 4; c++) {
        uint32_t sum = row0[x0 + c] + row0[x1 + c] + row1[x0 + c] + row1[x1 + c];
        out[c] = uint8_t((sum + 2) / 4);
    }
}

// a level with only level 0 gets a box filtered chain, so a bigger image does not shimmer at a distance
void AddMipmaps(Image& img) {
    if (img.levels.size() > 1 || !Uncompressed(img.format)) return;
    uint32_t w = img.width;
    uint32_t h = img.height;
    while (w > 1 || h > 1) {
        uint32_t half_w = std::max(w / 2, 1u);
        uint32_t half_h = std::max(h / 2, 1u);
        Level next{std::vector<uint8_t>(size_t(half_w) * half_h * 4), half_w * 4};
        for (uint32_t y = 0; y < half_h; y++) {
            uint8_t* row = &next.px[size_t(y) * next.pitch];
            for (uint32_t x = 0; x < half_w; x++) AverageBox(img.levels.back(), w, h, x, y, row + x * 4);
        }
        img.levels.push_back(std::move(next));
        w = half_w;
        h = half_h;
    }
}

// Loading

void Load(uint64_t key, const fs::path& path, uint32_t revision) {
    Image img;
    bool dds = ExtIs(path, ".dds");
    bool ok = dds ? ReadDds(path, img) : ReadPng(path, img);
    // a BC texture's top level is whole blocks
    if (ok && !Uncompressed(img.format) && ((img.width | img.height) & 3)) ok = false;
    if (ok) {
        AddMipmaps(img);
    } else {
        LOGE("texture pack: %s did not load", Utf8(path).c_str());
    }
    std::lock_guard l(g.lock);
    if (revision != g.revision) return;
    if (ok) {
        g.loaded[key] = std::move(img);
    } else {
        g.loaded[key] = std::nullopt;
    }
}

Image Decode(const TextureDesc& d, const uint8_t* guest, const uint32_t* palette) {
    Image img;
    img.format = UploadFormat(Format(d.format).host);
    img.width = d.width;
    img.height = d.height;
    img.levels.resize(d.levels);
    for (uint32_t l = 0; l < d.levels; l++) {
        Level& level = img.levels[l];
        DecodeLevel(d, l, 0, guest, palette, level.px, level.pitch);
    }
    return img;
}

// breakdown-recomp patch (j, 2026-12-08): AI textures

// the game's own textures, by their level 0 bytes (BytesKey), sorted: only these are upscaled
constexpr uint64_t kAiKnown[] = {
#include "gpu/ai_textures.inc"
};
// j's review of every texture upscaled (2026-12-09): signs, labels and packets whose wording the upscaler smudged
// stay as the console's. Players can add more to textures\ai\keep-original.txt, one key in hex a line. A key is the
// texture's bytes key or, for a P8 texture, the key with its palette (its dump's name).
constexpr uint64_t kAiKeepOriginal[] = {
    0x83200fc80ac0dc3aull, 0xbf5242ab823f80aeull, 0x7a943e68c570d18eull, 0x13faf0c2f354127dull, 0xd35641ac1306b5e8ull,
    0xe83aa7ce61109ce0ull, 0x6348e53e2ee42686ull, 0x0d72fb1cc9261fe0ull, 0x720bea8eda6e225full, 0x970046b8a50658d8ull,
    0xb89a8694447c1373ull, 0x19a05e5f1648a614ull, 0x9ce77c264a8ebaa9ull, 0xea9cd3ee599cd4f8ull, 0x74f6fa4faba8b540ull,
    // j's v0.8.2 play test ("a vertical line in the green" glow behind a key cap; "my health bar looks weird ... like it
    // has some overlap"): the HUD's glows, a 64x128 P8 of two half glows (a long one and a round one, the button
    // prompts'), each drawn twice, mirrored about the half's cut edge. The upscaler darkens a picture's edges, so the
    // two halves met at a dark seam: the line through the prompt's glow (from 2x render scale up, AI 4x). Named by its
    // palette key, as its dump is.
    0xb13831ad15650c4eull,
    // the health bar itself: the HUD's 256x128 P8 sheet its fill is cut from, whose upscale greys the fill's left part
    // (found by keeping groups of textures original until the bar came back, 2026-12-12), and the 256x64 P8 grid
    // behind it, softened and dimmed by the upscaler
    0x7b9d6d0bff9ceb89ull, 0x3fd078c4a8ec89c1ull,
};
constexpr uint32_t kAiMinSide = 32;

// key: with a P8 texture's palette (the name its dump has), which the list may give instead of the bytes key
bool KnownForAi(const TextureDesc& d, uint64_t bytes, uint64_t key) {
    if (d.width < kAiMinSide || d.height < kAiMinSide) return false;
    if (!std::binary_search(std::begin(kAiKnown), std::end(kAiKnown), bytes)) return false;
    std::lock_guard l(g.lock);
    return !g.ai_keep.count(bytes) && !g.ai_keep.count(key);
}

// the key a known texture's AI image goes by: its own key (palette and all) and the scale
uint64_t AiKey(uint64_t key) {
    uint32_t tag[] = {0x41495432u, g.set.ai};  // "AIT2": grain added (older caches are not reused)
    uint64_t k = Hash(tag, sizeof(tag), key);
    return k ? k : 2;
}

fs::path AiPath(uint64_t key) {
    char name[32];
    std::snprintf(name, sizeof(name), "%016llx.dds", static_cast<unsigned long long>(key));
    return g.ai_dir / name;
}

uint32_t Rgb565(uint16_t c, int shift, int bits) {
    uint32_t v = (c >> shift) & ((1u << bits) - 1);
    return bits == 5 ? (v << 3 | v >> 2) : (v << 2 | v >> 4);
}

// one BC1 colour block into a 4x4 RGBA8 tile; three colour mode only for BC1 itself
void ColourBlock(const uint8_t* b, bool bc1, uint8_t out[16][4]) {
    uint16_t c0 = uint16_t(b[0] | b[1] << 8), c1 = uint16_t(b[2] | b[3] << 8);
    uint32_t pal[4][4];
    for (int i = 0; i < 2; i++) {
        uint16_t c = i ? c1 : c0;
        pal[i][0] = Rgb565(c, 11, 5), pal[i][1] = Rgb565(c, 5, 6), pal[i][2] = Rgb565(c, 0, 5), pal[i][3] = 255;
    }
    for (int k = 0; k < 3; k++) {
        if (!bc1 || c0 > c1) {
            pal[2][k] = (2 * pal[0][k] + pal[1][k]) / 3;
            pal[3][k] = (pal[0][k] + 2 * pal[1][k]) / 3;
        } else {
            pal[2][k] = (pal[0][k] + pal[1][k]) / 2;
            pal[3][k] = 0;
        }
    }
    pal[2][3] = 255;
    pal[3][3] = bc1 && c0 <= c1 ? 0 : 255;
    uint32_t bits = uint32_t(b[4] | b[5] << 8 | b[6] << 16 | uint32_t(b[7]) << 24);
    for (int i = 0; i < 16; i++)
        for (int k = 0; k < 4; k++) out[i][k] = uint8_t(pal[(bits >> (2 * i)) & 3][k]);
}

// BC3's alpha block over a tile's alpha
void AlphaBlock(const uint8_t* b, uint8_t out[16][4]) {
    uint32_t a[8] = {b[0], b[1]};
    for (int i = 2; i < 8; i++) {
        if (a[0] > a[1]) a[i] = ((8 - i) * a[0] + (i - 1) * a[1]) / 7;
        else if (i < 6) a[i] = ((6 - i) * a[0] + (i - 1) * a[1]) / 5;
        else a[i] = i == 6 ? 0 : 255;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 6; i++) bits |= uint64_t(b[2 + i]) << (8 * i);
    for (int i = 0; i < 16; i++) out[i][3] = uint8_t(a[(bits >> (3 * i)) & 7]);
}

// level 0 of a texture as RGBA8, tightly packed (format R8G8B8A8); width 0 when its format is not one handled
Image DecodeRgba(const TextureDesc& d, const uint8_t* guest, const uint32_t* palette) {
    TextureDesc top = d;
    top.levels = 1;
    Image src = Decode(top, guest, palette), out;
    if (src.levels.empty()) return out;
    const Level& l = src.levels[0];
    uint32_t w = d.width, h = d.height;
    std::vector<uint8_t> px(size_t(w) * h * 4);
    if (src.format == DXGI_FORMAT_B8G8R8A8_UNORM) {
        for (uint32_t y = 0; y < h; y++)
            for (uint32_t x = 0; x < w; x++) {
                const uint8_t* p = &l.px[size_t(y) * l.pitch + x * 4];
                uint8_t* o = &px[(size_t(y) * w + x) * 4];
                o[0] = p[2], o[1] = p[1], o[2] = p[0], o[3] = p[3];
            }
    } else if (src.format == DXGI_FORMAT_BC1_UNORM || src.format == DXGI_FORMAT_BC2_UNORM ||
               src.format == DXGI_FORMAT_BC3_UNORM) {
        uint32_t step = src.format == DXGI_FORMAT_BC1_UNORM ? 8 : 16;
        for (uint32_t by = 0; by < (h + 3) / 4; by++)
            for (uint32_t bx = 0; bx < (w + 3) / 4; bx++) {
                const uint8_t* b = &l.px[size_t(by) * l.pitch + bx * step];
                uint8_t tile[16][4];
                if (src.format == DXGI_FORMAT_BC1_UNORM) {
                    ColourBlock(b, true, tile);
                } else {
                    ColourBlock(b + 8, false, tile);
                    if (src.format == DXGI_FORMAT_BC3_UNORM) AlphaBlock(b, tile);
                    else
                        for (int i = 0; i < 16; i++) tile[i][3] = uint8_t(((b[i / 2] >> (4 * (i & 1))) & 15) * 17);
                }
                for (uint32_t i = 0; i < 16; i++) {
                    uint32_t x = bx * 4 + i % 4, y = by * 4 + i / 4;
                    if (x < w && y < h) std::memcpy(&px[(size_t(y) * w + x) * 4], tile[i], 4);
                }
            }
    } else {
        return out;
    }
    out.format = DXGI_FORMAT_R8G8B8A8_UNORM;
    out.width = w;
    out.height = h;
    out.levels.push_back({std::move(px), w * 4});
    return out;
}

// half each way, a box of four
std::vector<uint8_t> HalveRgba(const std::vector<uint8_t>& px, uint32_t w, uint32_t h) {
    uint32_t hw = std::max(w / 2, 1u), hh = std::max(h / 2, 1u);
    std::vector<uint8_t> out(size_t(hw) * hh * 4);
    for (uint32_t y = 0; y < hh; y++)
        for (uint32_t x = 0; x < hw; x++)
            for (uint32_t c = 0; c < 4; c++) {
                uint32_t x0 = std::min(2 * x, w - 1), x1 = std::min(2 * x + 1, w - 1);
                uint32_t y0 = std::min(2 * y, h - 1), y1 = std::min(2 * y + 1, h - 1);
                uint32_t sum = px[(size_t(y0) * w + x0) * 4 + c] + px[(size_t(y0) * w + x1) * 4 + c] +
                               px[(size_t(y1) * w + x0) * 4 + c] + px[(size_t(y1) * w + x1) * 4 + c];
                out[(size_t(y) * hw + x) * 4 + c] = uint8_t((sum + 2) / 4);
            }
    return out;
}

// RGBA8 into BC1 (opaque) or BC3 blocks, edge blocks filled with their last row and column
Level CompressRgba(const std::vector<uint8_t>& px, uint32_t w, uint32_t h, bool alpha) {
    uint32_t bw = std::max(1u, (w + 3) / 4), bh = std::max(1u, (h + 3) / 4), step = alpha ? 16 : 8;
    Level l{std::vector<uint8_t>(size_t(bw) * bh * step), bw * step};
    for (uint32_t by = 0; by < bh; by++)
        for (uint32_t bx = 0; bx < bw; bx++) {
            uint8_t tile[64];
            for (uint32_t i = 0; i < 16; i++) {
                uint32_t x = std::min(bx * 4 + i % 4, w - 1), y = std::min(by * 4 + i / 4, h - 1);
                std::memcpy(&tile[i * 4], &px[(size_t(y) * w + x) * 4], 4);
            }
            stb_compress_dxt_block(&l.px[size_t(by) * l.pitch + bx * step], tile, alpha ? 1 : 0, STB_DXT_HIGHQUAL);
        }
    return l;
}

// RGB of the console's image (sw x sh) at w x h, Catmull-Rom, edges clamped
std::vector<float> ResizeRgbCubic(const uint8_t* src, uint32_t sw, uint32_t sh, uint32_t w, uint32_t h) {
    auto taps = [](uint32_t n, uint32_t sn, std::vector<int>& idx, std::vector<float>& wt) {
        idx.resize(size_t(n) * 4), wt.resize(size_t(n) * 4);
        for (uint32_t i = 0; i < n; i++) {
            float f = (i + 0.5f) * sn / n - 0.5f, b = std::floor(f), t = f - b;
            float k[4] = {((-0.5f * t + 1.0f) * t - 0.5f) * t, (1.5f * t - 2.5f) * t * t + 1.0f,
                          ((-1.5f * t + 2.0f) * t + 0.5f) * t, (0.5f * t - 0.5f) * t * t};
            for (int j = 0; j < 4; j++) {
                idx[i * 4 + j] = std::clamp(int(b) - 1 + j, 0, int(sn) - 1);
                wt[i * 4 + j] = k[j];
            }
        }
    };
    std::vector<int> xi, yi;
    std::vector<float> xw, yw;
    taps(w, sw, xi, xw);
    taps(h, sh, yi, yw);
    std::vector<float> row(size_t(w) * sh * 3), out(size_t(w) * h * 3);
    for (uint32_t y = 0; y < sh; y++)
        for (uint32_t x = 0; x < w; x++)
            for (uint32_t c = 0; c < 3; c++) {
                float v = 0;
                for (int j = 0; j < 4; j++) v += xw[x * 4 + j] * src[(size_t(y) * sw + xi[x * 4 + j]) * 4 + c];
                row[(size_t(y) * w + x) * 3 + c] = v;
            }
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++)
            for (uint32_t c = 0; c < 3; c++) {
                float v = 0;
                for (int j = 0; j < 4; j++) v += yw[y * 4 + j] * row[(size_t(yi[y * 4 + j]) * w + x) * 3 + c];
                out[(size_t(y) * w + x) * 3 + c] = v;
            }
    return out;
}

// the AI smooths away the console's fine grain: the original's fine detail (its cubic upscale less a blur of it)
// is added back, softened where it is strong so hard edges and bold patterns do not get harsh
void AddGrain(std::vector<uint8_t>& px, uint32_t w, uint32_t h, const uint8_t* src, uint32_t sw, uint32_t sh) {
    std::vector<float> up = ResizeRgbCubic(src, sw, sh, w, h), tmp(up.size()), blur(up.size());
    float sigma = float(w) / sw;  // 2 pixels at 2x, 4 at 4x, 8 at 8x
    int r = int(std::ceil(sigma * 3));
    std::vector<float> k(size_t(r) * 2 + 1);
    float sum = 0;
    for (int i = -r; i <= r; i++) sum += k[i + r] = std::exp(-0.5f * i * i / (sigma * sigma));
    for (float& v : k) v /= sum;
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++)
            for (uint32_t c = 0; c < 3; c++) {
                float v = 0;
                for (int i = -r; i <= r; i++)
                    v += k[i + r] * up[(size_t(y) * w + std::clamp(int(x) + i, 0, int(w) - 1)) * 3 + c];
                tmp[(size_t(y) * w + x) * 3 + c] = v;
            }
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++)
            for (uint32_t c = 0; c < 3; c++) {
                float v = 0;
                for (int i = -r; i <= r; i++)
                    v += k[i + r] * tmp[(size_t(std::clamp(int(y) + i, 0, int(h) - 1)) * w + x) * 3 + c];
                blur[(size_t(y) * w + x) * 3 + c] = v;
            }
    constexpr float kStrength = 0.7f, kSoft = 24.0f;
    for (size_t i = 0, n = size_t(w) * h; i < n; i++)
        for (uint32_t c = 0; c < 3; c++) {
            float g = up[i * 3 + c] - blur[i * 3 + c];
            g *= kStrength * kSoft / (kSoft + std::fabs(g));
            px[i * 4 + c] = uint8_t(std::clamp(px[i * 4 + c] + g + 0.5f, 0.0f, 255.0f));
        }
}

// breakdown-recomp patch (j, 2026-12-12: AI 8x): the model's 4x of a big image a tile at a time, each read with a
// margin of its neighbours so the seams match, so the GPU never holds the whole picture's working set at once
bool Upscale4xTiled(const std::vector<uint8_t>& px, uint32_t w, uint32_t h, std::vector<uint8_t>& out) {
    constexpr uint32_t kTile = 256, kPad = 8;
    if (w <= kTile && h <= kTile) return ai::Upscale4x(px.data(), w, h, out);
    const uint32_t W = w * 4;
    out.assign(size_t(W) * h * 4 * 4, 255);
    std::vector<uint8_t> tile, up;
    for (uint32_t ty = 0; ty < h; ty += kTile)
        for (uint32_t tx = 0; tx < w; tx += kTile) {
            uint32_t x0 = tx > kPad ? tx - kPad : 0, y0 = ty > kPad ? ty - kPad : 0;
            uint32_t x1 = std::min(w, tx + kTile + kPad), y1 = std::min(h, ty + kTile + kPad);
            uint32_t tw = x1 - x0, th = y1 - y0;
            tile.resize(size_t(tw) * th * 4);
            for (uint32_t y = 0; y < th; y++)
                std::memcpy(&tile[size_t(y) * tw * 4], &px[(size_t(y0 + y) * w + x0) * 4], size_t(tw) * 4);
            if (!ai::Upscale4x(tile.data(), tw, th, up)) return false;
            uint32_t cw = std::min(kTile, w - tx) * 4, ch = std::min(kTile, h - ty) * 4;
            for (uint32_t y = 0; y < ch; y++)
                std::memcpy(&out[(size_t(ty * 4 + y) * W + tx * 4) * 4],
                            &up[(size_t((ty - y0) * 4 + y) * tw * 4 + (tx - x0) * 4) * 4], size_t(cw) * 4);
        }
    return true;
}
constexpr uint32_t kAiMaxSide = 4096;  // no AI image larger (the originals are 512 at most)

// on the AI thread: the console's image upscaled (scale 2, 4 or 8), block compressed with its whole mip chain, saved
// to path, then handed to Take
void MakeAiImage(uint64_t key, Image src, uint32_t scale, fs::path path, uint32_t revision) {
    auto started = std::chrono::steady_clock::now();
    const Level& top = src.levels[0];
    std::vector<uint8_t> px;
    bool ok = ai::Upscale4x(top.px.data(), src.width, src.height, px);
    std::optional<Image> made;
    uint32_t w = src.width * 4, h = src.height * 4;
    // breakdown-recomp patch (j, 2026-12-12: "did we not add AI textures x8?"): the model only makes 4x. 8x is its
    // 4x brought down to 2x and given to the model again: the second pass sharpens what the first drew rather than
    // stretching it (the model on its own 4x would make 16x, four times the work, only to be halved)
    if (ok && scale == 8) {
        std::vector<uint8_t> half = HalveRgba(px, w, h);
        uint32_t hw = std::max(w / 2, 1u), hh = std::max(h / 2, 1u);
        ok = Upscale4xTiled(half, hw, hh, px);
        w = hw * 4, h = hh * 4;
        while (ok && (w > kAiMaxSide || h > kAiMaxSide)) px = HalveRgba(px, w, h), w = std::max(w / 2, 1u), h = std::max(h / 2, 1u);
    }
    if (ok) {
        if (scale == 2) px = HalveRgba(px, w, h), w /= 2, h /= 2;
        AddGrain(px, w, h, top.px.data(), src.width, src.height);
        bool alpha = false;
        for (size_t i = 3; i < px.size() && !alpha; i += 4) alpha = px[i] != 255;
        Image img;
        img.format = alpha ? DXGI_FORMAT_BC3_UNORM : DXGI_FORMAT_BC1_UNORM;
        img.width = w;
        img.height = h;
        for (;;) {
            img.levels.push_back(CompressRgba(px, w, h, alpha));
            if (w == 1 && h == 1) break;
            px = HalveRgba(px, w, h);
            w = std::max(w / 2, 1u), h = std::max(h / 2, 1u);
        }
        // a file part written (the game closed) would load as a broken image: written aside, then named
        fs::path part = path;
        part += ".part";
        std::error_code ec;
        fs::remove(part, ec);
        WriteDds(part, img);
        fs::rename(part, path, ec);
        LOGR("ai textures: made %ux%u from %ux%u in %lld ms", img.width, img.height, src.width, src.height,
             (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
        made = std::move(img);
    }
    std::lock_guard l(g.lock);
    if (!ok && !g.ai_failed) {
        g.ai_failed = true;
        LOGE("ai textures: the upscaler did not run; textures stay the console's");
    }
    if (revision != g.revision) return;
    g.loaded[key] = std::move(made);  // the renderer asks each draw while it loads
}

// textures\ai\<scale>x: the files made before, and the keys players asked to keep
void ListAi(const fs::path& root) {
    g.ai_files.clear();
    std::error_code ec;
    if (!g.set.ai) return;
    g.ai_dir = root / "ai" / (g.set.ai == 8 ? "8x" : g.set.ai == 4 ? "4x" : "2x");
    fs::create_directories(g.ai_dir, ec);
    for (fs::directory_iterator it(g.ai_dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const fs::path& p = it->path();
        if (!ExtIs(p, ".dds")) continue;
        if (uint64_t key = KeyInName(p.stem().wstring())) g.ai_files.insert(key);
    }
    std::unordered_set<uint64_t> keep(std::begin(kAiKeepOriginal), std::end(kAiKeepOriginal));
    std::ifstream list(root / "ai" / "keep-original.txt");
    for (std::string line; std::getline(list, line);) {
        uint64_t k = std::strtoull(line.c_str(), nullptr, 16);
        if (k) keep.insert(k);
    }
    LOGR("ai textures: %ux, %zu made before in %s, %zu kept original", g.set.ai, g.ai_files.size(),
         Utf8(g.ai_dir).c_str(), keep.size());
    std::lock_guard l(g.lock);
    g.ai_keep = std::move(keep);
}

// the settings into g.set; false when none changed
bool LatchSettings() {
    const app::Settings& s = app::Get();
    Latched now{s.custom_textures, s.dump_textures, s.texture_dump_format,
                s.ai_textures == 2 || s.ai_textures == 4 || s.ai_textures == 8 ? s.ai_textures : 0u, s.custom_textures ? s.texture_pack : ""};
    if (now == g.set) return false;
    bool ai_changed = now.ai != g.set.ai;
    // breakdown-recomp patch: pack images already on the GPU go when packs are turned on or off or another is picked
    // (the same texture has the same name in every pack)
    if (now.replacing != g.set.replacing || now.pack != g.set.pack) g.builtin_changed = true;
    g.set = now;
    fs::path root = app::Paths().textures;  // breakdown-recomp patch: Paths()
    // breakdown-recomp patch (j, 2026-12-10): one pack's folder, or all of textures\replacement
    fs::path pack_dir = root / "replacement";
    if (!now.pack.empty()) pack_dir /= fs::path(std::u8string(now.pack.begin(), now.pack.end()));
    if (pack_dir != g.pack_dir) {
        g.pack_dir = pack_dir;
        // the old folder's watch goes; the new one is watched (and listed) at the next Update, at once
#ifdef _WIN32
        if (g.watch != INVALID_HANDLE_VALUE) FindCloseChangeNotification(g.watch);
        g.watch = INVALID_HANDLE_VALUE;
#else
        if (g.watch >= 0) close(g.watch);
        g.watch = -1;
#endif
        g.watch_tries = 0;
        g.changed.reset();
        g.files.clear();  // nothing from the old pack, also while the new folder is missing
        LOGR("texture pack: %s", now.pack.empty() ? "all of textures\\replacement" : now.pack.c_str());
        std::lock_guard l(g.lock);
        g.revision++;
        g.asked.clear();
        g.loaded.clear();
    }
    if (ai_changed) {  // breakdown-recomp patch: AI textures
        ListAi(root);
        std::lock_guard l(g.lock);
        g.ai_keys.clear();
        g.ai_from.clear();
        g.ai_src.clear();
        g.revision++;  // an image made for the old scale is dropped
        g.asked.clear();
        g.loaded.clear();
        g.builtin_changed = true;  // the GPU copies of the old scale go
    }
    if (now.dumping) {
        g.dump_dir = root / "dumps";
        std::error_code ec;
        fs::create_directories(g.dump_dir, ec);
        fs::create_directories(root / "replacement", ec);  // ready for the edited images
        LOGR("texture dump: %s into %s", now.format == kDumpDds ? "DDS" : "PNG", Utf8(g.dump_dir).c_str());
    }
    // a texture dumped in the other format is dumped again
    std::lock_guard l(g.lock);
    g.dumped.clear();
    return true;
}

// the pack folder's change handle, tried again now and then while the folder is missing; once made the pack is
// listed at once
#ifndef _WIN32
// breakdown-recomp patch (native Linux build): an inotify on the pack folder's top level
void EnsureWatch() {
    if (g.watch >= 0 || g.watch_tries++ % kWatchRetry) return;
    int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd < 0) return;
    uint32_t mask = IN_CREATE | IN_DELETE | IN_CLOSE_WRITE | IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE_SELF | IN_MOVE_SELF;
    if (inotify_add_watch(fd, g.pack_dir.c_str(), mask) < 0) {
        close(fd);
        return;
    }
    g.watch = fd;
    g.changed = Clock::time_point{};
}

void NoteFolderChange(Clock::time_point now) {
    if (g.watch < 0) return;
    alignas(inotify_event) char buf[4096];
    bool any = false, gone = false;
    for (ssize_t n; (n = read(g.watch, buf, sizeof buf)) > 0;) {
        any = true;
        for (char* p = buf; p < buf + n;) {
            auto* e = reinterpret_cast<inotify_event*>(p);
            if (e->mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_IGNORED)) gone = true;
            p += sizeof(inotify_event) + e->len;
        }
    }
    if (any) g.changed = now;
    if (gone) {  // the folder went away
        close(g.watch);
        g.watch = -1;
    }
}
#else
void EnsureWatch() {
    if (g.watch != INVALID_HANDLE_VALUE || g.watch_tries++ % kWatchRetry) return;
    g.watch = FindFirstChangeNotificationW(g.pack_dir.c_str(), TRUE, kPackChanges);
    if (g.watch != INVALID_HANDLE_VALUE) g.changed = Clock::time_point{};
}

void NoteFolderChange(Clock::time_point now) {
    if (g.watch == INVALID_HANDLE_VALUE || WaitForSingleObject(g.watch, 0) != WAIT_OBJECT_0) return;
    g.changed = now;
    if (FindNextChangeNotification(g.watch)) return;
    FindCloseChangeNotification(g.watch);  // the folder went away
    g.watch = INVALID_HANDLE_VALUE;
}
#endif

// lists the pack once its folder is watched, then again once its files changed and settled; true when listed
bool UpdatePackFiles() {
    Clock::time_point now = Clock::now();
    EnsureWatch();
    NoteFolderChange(now);
    if (!g.changed || now - *g.changed < kSettle) return false;
    g.changed.reset();
    ListPack(g.pack_dir);
    std::lock_guard l(g.lock);
    g.revision++;
    g.asked.clear();
    g.loaded.clear();
    return true;
}

}  // namespace

bool Update() {
    bool changed = LatchSettings();
    bool reloaded = g.set.replacing && UpdatePackFiles();
    bool built = g.builtin_changed.exchange(false);  // breakdown-recomp patch
    if (changed || reloaded || built) g.generation++;
    return reloaded || built;
}

uint32_t Generation() { return g.generation; }

bool Replacing() {  // breakdown-recomp patch: the title's own images and patches too, and AI textures
    return (g.set.replacing && !g.files.empty()) || g.builtin_count > 0 || g.patch_count > 0 || g.set.ai != 0;
}

uint64_t BytesKey(const TextureDesc& d, const uint8_t* guest) {
    uint32_t shape[] = {d.format, d.width, d.height};
    return Hash(guest, LevelSize(d, 0), Hash(shape, sizeof(shape)));
}

uint64_t Key(const TextureDesc& d, const FormatInfo& fi, const uint8_t* guest, const uint32_t* palette) {
    if (!Replacing() && !g.set.dumping) return 0;
    // cube maps, volumes and depth stay the console's; linear ones are movie frames and the game's own copies
    if (d.cube || d.depth > 1 || d.linear || UploadFormat(fi.host) == DXGI_FORMAT_UNKNOWN) return 0;
    uint32_t shape[] = {d.format, d.width, d.height};
    uint64_t key = Hash(guest, LevelSize(d, 0), Hash(shape, sizeof(shape)));
    // breakdown-recomp patch: a patch is named by the bytes alone (a P8 texture's palette is the one it is drawn
    // with, which a memory dump can only guess); its image is made here from the console's own, once
    if (g.patch_count > 0) {
        std::function<bool(const Image&, Image&)> make;
        {
            std::lock_guard l(g.lock);
            auto it = g.patches.find(key ? key : 1);
            if (it != g.patches.end() && !g.builtin.count(it->first)) make = it->second;
            else if (it != g.patches.end()) return it->first;
        }
        if (make) {
            Image made, base = Decode(d, guest, palette);
            // breakdown-recomp patch (j's v0.8.2 play test, the gallery's and the music player's A and B): a block
            // compressed texture is patched from its decoded texels, BGRA8 like the rest
            if (base.format != DXGI_FORMAT_B8G8R8A8_UNORM) {
                base = DecodeRgba(d, guest, palette);
                for (Level& l : base.levels)
                    for (size_t i = 0; i + 3 < l.px.size(); i += 4) std::swap(l.px[i], l.px[i + 2]);
                if (!base.levels.empty()) base.format = DXGI_FORMAT_B8G8R8A8_UNORM;
            }
            uint64_t k = key ? key : 1;
            if (base.format == DXGI_FORMAT_B8G8R8A8_UNORM && make(base, made)) {
                if (g.set.dumping) {  // to look at: the patched image beside the dumps
                    char name[48];
                    snprintf(name, sizeof(name), "patched_%016llx.png", (unsigned long long)k);
                    Post([path = g.dump_dir / name, img = made] { WritePng(path, img); });
                }
                std::lock_guard l(g.lock);
                if (g.patches.count(k)) {
                    g.builtin[k] = std::move(made);
                    g.builtin_count = g.builtin.size();
                    LOGR("texture: patched %016llx (%ux%u)", (unsigned long long)k, d.width, d.height);
                    return k;
                }
            }
        }
    }
    uint64_t bytes = key;
    if (palette) key = Hash(palette, kPaletteBytes, key);
    key = key ? key : 1;
    // breakdown-recomp patch (j, 2026-12-12: the Extras bar's A SELECT / B BACK with the keyboard and mouse in use):
    // an image the build draws itself (the key caps on the menus' prompt bar) wins over AI as it does over packs; it
    // is found by the console's name, which AI would have swapped for its own
    if (g.builtin_count > 0) {
        std::lock_guard l(g.lock);
        if (g.builtin.count(key)) return key;
    }
    // breakdown-recomp patch: AI textures, for the game's own textures a pack image does not replace
    if (g.set.ai && !(g.set.replacing && g.files.count(key)) && KnownForAi(d, bytes, key)) {
        uint64_t ai_key = AiKey(key);
        {
            std::lock_guard l(g.lock);
            if (g.ai_keys.count(ai_key)) return ai_key;
        }
        Image src = g.ai_files.count(ai_key) ? Image{} : DecodeRgba(d, guest, palette);
        if (g.ai_files.count(ai_key) || !src.levels.empty()) {
            std::lock_guard l(g.lock);
            g.ai_keys.insert(ai_key);
            g.ai_from[ai_key] = key;
            if (!src.levels.empty()) g.ai_src[ai_key] = std::move(src);
            return ai_key;
        }
    }
    return key;
}

// breakdown-recomp patch: the texture whose bytes (palette left out) have this key drawn as make returns it from the
// console's own image (level 0, BGRA8); Withdraw(key) goes back to the console's
void ProvidePatch(uint64_t key, std::function<bool(const Image&, Image&)> make) {
    std::lock_guard l(g.lock);
    g.patches[key] = std::move(make);
    g.builtin.erase(key);
    g.patch_count = g.patches.size();
    g.builtin_count = g.builtin.size();
    g.builtin_changed = true;
}

void Dump(uint64_t key, const TextureDesc& d, const uint8_t* guest, const uint32_t* palette) {
    if (!key || !g.set.dumping) return;
    {
        std::lock_guard l(g.lock);
        // breakdown-recomp patch: a texture drawn AI upscaled is dumped as the console's, by its own name
        if (auto it = g.ai_from.find(key); it != g.ai_from.end()) key = it->second;
        else if (g.ai_keys.count(key)) return;
        if (g.files.count(key)) return;
        if (!g.dumped.insert(key).second) return;
    }
    bool dds = g.set.format == kDumpDds;
    fs::path path = g.dump_dir / DumpName(key, d, dds ? "dds" : "png");
    Post([path, dds, img = Decode(d, guest, palette)] {
        if (dds) {
            WriteDds(path, img);
        } else {
            WritePng(path, img);
        }
    });
}

Lookup Take(uint64_t key, Image& out) {
    if (g.builtin_count > 0) {  // breakdown-recomp patch: the title's own image first, kept for the next ask
        std::lock_guard l(g.lock);
        auto it = g.builtin.find(key);
        if (it != g.builtin.end()) {
            out = it->second;
            return Lookup::Ready;
        }
    }
    if (g.set.ai) {  // breakdown-recomp patch: an AI key: its file, or made on the AI thread, the console's till then
        std::unique_lock l(g.lock);
        if (g.ai_keys.count(key)) {
            auto it = g.loaded.find(key);
            if (it != g.loaded.end()) {
                if (!it->second) return Lookup::None;
                out = std::move(*it->second);
                g.loaded.erase(it);
                return Lookup::Ready;
            }
            if (!g.asked.insert(key).second) return Lookup::Loading;
            uint32_t revision = g.revision;
            auto src = g.ai_src.find(key);
            if (src == g.ai_src.end()) {  // made before
                l.unlock();
                Post([key, path = AiPath(key), revision] { Load(key, path, revision); });
            } else {
                Image img = std::move(src->second);
                g.ai_src.erase(src);
                l.unlock();
                PostAi([key, img = std::move(img), scale = g.set.ai, path = AiPath(key), revision]() mutable {
                    MakeAiImage(key, std::move(img), scale, std::move(path), revision);
                });
            }
            return Lookup::Loading;
        }
    }
    auto file = g.files.find(key);
    if (!g.set.replacing || file == g.files.end()) return Lookup::None;
    uint32_t revision = 0;
    {
        std::lock_guard l(g.lock);
        auto it = g.loaded.find(key);
        if (it != g.loaded.end()) {
            if (!it->second) return Lookup::None;
            out = std::move(*it->second);
            g.loaded.erase(it);
            return Lookup::Ready;
        }
        if (!g.asked.insert(key).second) return Lookup::Loading;
        revision = g.revision;
    }
    Post([key, path = file->second, revision] { Load(key, path, revision); });
    return Lookup::Loading;
}

// breakdown-recomp patch
void Provide(uint64_t key, Image img) {
    std::lock_guard l(g.lock);
    g.builtin[key] = std::move(img);
    g.builtin_count = g.builtin.size();
    g.builtin_changed = true;
}

void Withdraw(uint64_t key) {
    std::lock_guard l(g.lock);
    bool patch = g.patches.erase(key) != 0;  // breakdown-recomp patch
    g.patch_count = g.patches.size();
    if (!g.builtin.erase(key) && !patch) return;
    g.builtin_count = g.builtin.size();
    g.builtin_changed = true;
}

}  // namespace gpu::texturedumper
