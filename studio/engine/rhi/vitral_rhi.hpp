#pragma once

#include "../../core/doc_types.hpp"

#include <cstddef>
#include <cstdint>
#include <list>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>
#endif

namespace Vitral {

struct GpuTextureEntry {
    std::string key;
    int width = 0;
    int height = 0;
    int mipLevels = 1;
    std::size_t estimatedGpuBytes = 0;
#ifdef _WIN32
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
#endif
};

// Bounded GPU mipmap texture cache for high-resolution whiteboard photos & cached 3D snapshots.
// Generates full mipmap chains on GPU so zooming 12 MP whiteboard photos from 10% to 800%
// stays sharp without aliasing or reallocating bitmaps.
class VitralTextureCache {
public:
    explicit VitralTextureCache(std::size_t maxGpuBytes = 128ull * 1024ull * 1024ull);

    void SetMaxBytes(std::size_t maxBytes);
    std::size_t MaxBytes() const noexcept { return maxBytes_; }
    std::size_t BytesUsed() const noexcept { return bytesUsed_; }
    std::size_t EntryCount() const noexcept { return map_.size(); }
    std::uint64_t EvictionCount() const noexcept { return evictions_; }

    void Clear();

#ifdef _WIN32
    // Uploads BGRA8 image and generates hardware/WARP mipmap chain. Returns nullptr on failure.
    const GpuTextureEntry* GetOrUploadBgraMipmapped(
        ID3D11Device* device,
        ID3D11DeviceContext* ctx,
        const std::string& key,
        int width,
        int height,
        const std::uint8_t* bgraPixels);
#endif

private:
    std::size_t maxBytes_ = 128ull * 1024ull * 1024ull;
    std::size_t bytesUsed_ = 0;
    std::uint64_t evictions_ = 0;
    std::list<GpuTextureEntry> lru_;
    std::unordered_map<std::string, std::list<GpuTextureEntry>::iterator> map_;
    mutable std::mutex mtx_;

    void EvictIfNeededLocked();
};

// Shared D3D11 + DXGI 1.3 + Direct2D 1.1 + DirectWrite RHI base for Vitral (Windows backend).
// One shared device powers 2D ink/UI, DirectComposition layers, PDF tiles, video textures and 3D.
class VitralRhiDevice {
public:
    VitralRhiDevice() = default;
    ~VitralRhiDevice() { Shutdown(); }

    VitralRhiDevice(const VitralRhiDevice&) = delete;
    VitralRhiDevice& operator=(const VitralRhiDevice&) = delete;

    // Initializes D3D11 (hardware preferred, automatic WARP software fallback), DXGI 1.3 and D2D1.1.
    bool Initialize(bool preferHardware = true, std::string* outErr = nullptr);
    void Shutdown();

    bool IsInitialized() const noexcept { return initialized_; }
    bool IsHardwareAdapter() const noexcept { return isHardware_; }
    const std::string& AdapterNameUtf8() const noexcept { return adapterNameUtf8_; }

    bool IsDeviceLost() const;
    bool RecoverIfDeviceLost(std::string* outErr = nullptr);

    VitralTextureCache& TextureCache() noexcept { return textureCache_; }

#ifdef _WIN32
    ID3D11Device* D3DDevice() const noexcept { return d3dDevice_.Get(); }
    ID3D11DeviceContext* D3DContext() const noexcept { return d3dContext_.Get(); }
    IDXGIDevice2* DxgiDevice() const noexcept { return dxgiDevice_.Get(); }
    IDXGIFactory2* DxgiFactory() const noexcept { return dxgiFactory_.Get(); }
    ID2D1Factory1* D2DFactory() const noexcept { return d2dFactory_.Get(); }
    ID2D1Device* D2DDevice() const noexcept { return d2dDevice_.Get(); }
    IDWriteFactory* DWriteFactory() const noexcept { return dwriteFactory_.Get(); }

    // Creates a waitable DXGI_SWAP_EFFECT_FLIP_DISCARD composition swap chain (frame latency = 1).
    bool CreateCompositionSwapChain(
        int widthPx,
        int heightPx,
        Microsoft::WRL::ComPtr<IDXGISwapChain1>& outSwapChain,
        HANDLE* outWaitableObject = nullptr,
        std::string* outErr = nullptr) const;

    // Creates a fresh ID2D1DeviceContext bound to the shared D2D1Device.
    bool CreateD2DDeviceContext(Microsoft::WRL::ComPtr<ID2D1DeviceContext>& outCtx) const;

    // Binds a swap chain's backbuffer (buffer 0) as the target bitmap of a D2D1DeviceContext.
    bool BindSwapChainBackbuffer(
        IDXGISwapChain1* swapChain,
        ID2D1DeviceContext* d2dCtx,
        Microsoft::WRL::ComPtr<ID2D1Bitmap1>& outTargetBitmap) const;
#endif

private:
    bool initialized_ = false;
    bool isHardware_ = false;
    bool preferHardware_ = true;
    std::string adapterNameUtf8_;
    VitralTextureCache textureCache_;

#ifdef _WIN32
    Microsoft::WRL::ComPtr<ID3D11Device> d3dDevice_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> d3dContext_;
    Microsoft::WRL::ComPtr<IDXGIDevice2> dxgiDevice_;
    Microsoft::WRL::ComPtr<IDXGIFactory2> dxgiFactory_;
    Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory_;
    Microsoft::WRL::ComPtr<ID2D1Device> d2dDevice_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
#endif
};

} // namespace Vitral
