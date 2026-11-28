#include "vitral_rhi.hpp"
#include "../../core/utf_conv.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace Vitral {

VitralTextureCache::VitralTextureCache(std::size_t maxGpuBytes)
    : maxBytes_(maxGpuBytes > 0 ? maxGpuBytes : (64ull * 1024ull * 1024ull)) {}

void VitralTextureCache::SetMaxBytes(std::size_t maxBytes) {
    std::lock_guard<std::mutex> lk(mtx_);
    maxBytes_ = (maxBytes > 0) ? maxBytes : (16ull * 1024ull * 1024ull);
    EvictIfNeededLocked();
}

void VitralTextureCache::Clear() {
    std::lock_guard<std::mutex> lk(mtx_);
    map_.clear();
    lru_.clear();
    bytesUsed_ = 0;
}

void VitralTextureCache::EvictIfNeededLocked() {
    while (bytesUsed_ > maxBytes_ && !lru_.empty()) {
        const auto& victim = lru_.back();
        if (bytesUsed_ >= victim.estimatedGpuBytes) bytesUsed_ -= victim.estimatedGpuBytes;
        else bytesUsed_ = 0;
        map_.erase(victim.key);
        lru_.pop_back();
        ++evictions_;
    }
}

#ifdef _WIN32
const GpuTextureEntry* VitralTextureCache::GetOrUploadBgraMipmapped(
    ID3D11Device* device,
    ID3D11DeviceContext* ctx,
    const std::string& key,
    int width,
    int height,
    const std::uint8_t* bgraPixels)
{
    if (!device || !ctx || key.empty() || width <= 0 || height <= 0 || !bgraPixels) return nullptr;

    std::lock_guard<std::mutex> lk(mtx_);
    auto it = map_.find(key);
    if (it != map_.end()) {
        lru_.splice(lru_.begin(), lru_, it->second);
        return &(*it->second);
    }

    const int maxDim = (std::max)(width, height);
    const int mipCount = 1 + static_cast<int>(std::floor(std::log2(static_cast<double>(maxDim))));

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.MipLevels = 0; // Full mipmap chain down to 1x1
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    HRESULT hr = device->CreateTexture2D(&desc, nullptr, &tex);
    if (FAILED(hr) || !tex) {
        // Fallback: single-level immutable texture if driver restricts mipmap generation for extreme size
        desc.MipLevels = 1;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = 0;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = bgraPixels;
        init.SysMemPitch = static_cast<UINT>(width * 4);
        hr = device->CreateTexture2D(&desc, &init, &tex);
        if (FAILED(hr) || !tex) return nullptr;
    } else {
        ctx->UpdateSubresource(tex.Get(), 0, nullptr, bgraPixels, static_cast<UINT>(width * 4), 0);
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = desc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MostDetailedMip = 0;
    srvDesc.Texture2D.MipLevels = static_cast<UINT>(-1);

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), &srvDesc, &srv);
    if (FAILED(hr) || !srv) return nullptr;

    if (desc.MiscFlags & D3D11_RESOURCE_MISC_GENERATE_MIPS) {
        ctx->GenerateMips(srv.Get());
    }

    D3D11_TEXTURE2D_DESC actualDesc{};
    tex->GetDesc(&actualDesc);

    const std::size_t baseBytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    const std::size_t mipBytes = (actualDesc.MipLevels > 1) ? (baseBytes * 4u / 3u) : baseBytes;

    GpuTextureEntry entry{};
    entry.key = key;
    entry.width = width;
    entry.height = height;
    entry.mipLevels = static_cast<int>(actualDesc.MipLevels > 0 ? actualDesc.MipLevels : mipCount);
    entry.estimatedGpuBytes = mipBytes;
    entry.texture = std::move(tex);
    entry.srv = std::move(srv);

    lru_.push_front(std::move(entry));
    map_[key] = lru_.begin();
    bytesUsed_ += mipBytes;
    EvictIfNeededLocked();

    auto found = map_.find(key);
    return (found != map_.end()) ? &(*found->second) : nullptr;
}
#endif

bool VitralRhiDevice::Initialize(bool preferHardware, std::string* outErr) {
    Shutdown();
    preferHardware_ = preferHardware;

#ifdef _WIN32
    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };
    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = E_FAIL;

    if (preferHardware) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
            levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
            &d3dDevice_, &obtained, &d3dContext_);
        if (SUCCEEDED(hr) && d3dDevice_) {
            isHardware_ = true;
        }
    }
    if (FAILED(hr) || !d3dDevice_) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
            levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
            &d3dDevice_, &obtained, &d3dContext_);
        isHardware_ = false;
        if (FAILED(hr) || !d3dDevice_) {
            if (outErr) *outErr = "D3D11CreateDevice fallo tanto en hardware como en WARP.";
            Shutdown();
            return false;
        }
    }

    hr = d3dDevice_.As(&dxgiDevice_);
    if (FAILED(hr) || !dxgiDevice_) {
        if (outErr) *outErr = "No se pudo obtener IDXGIDevice2.";
        Shutdown();
        return false;
    }

    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    if (SUCCEEDED(dxgiDevice_->GetAdapter(&adapter)) && adapter) {
        DXGI_ADAPTER_DESC adesc{};
        if (SUCCEEDED(adapter->GetDesc(&adesc))) {
            adapterNameUtf8_ = DocStudio::WideToUtf8(adesc.Description);
        }
        (void)adapter->GetParent(IID_PPV_ARGS(&dxgiFactory_));
    }
    if (!dxgiFactory_) {
        (void)CreateDXGIFactory1(IID_PPV_ARGS(&dxgiFactory_));
    }
    if (!dxgiFactory_) {
        if (outErr) *outErr = "No se pudo crear IDXGIFactory2.";
        Shutdown();
        return false;
    }

    D2D1_FACTORY_OPTIONS d2dOpts{};
    hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, __uuidof(ID2D1Factory1), &d2dOpts, reinterpret_cast<void**>(d2dFactory_.GetAddressOf()));
    if (FAILED(hr) || !d2dFactory_) {
        if (outErr) *outErr = "No se pudo crear ID2D1Factory1.";
        Shutdown();
        return false;
    }

    hr = d2dFactory_->CreateDevice(dxgiDevice_.Get(), &d2dDevice_);
    if (FAILED(hr) || !d2dDevice_) {
        if (outErr) *outErr = "No se pudo crear ID2D1Device compartido con D3D11.";
        Shutdown();
        return false;
    }

    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf()));
    if (FAILED(hr) || !dwriteFactory_) {
        if (outErr) *outErr = "No se pudo crear IDWriteFactory.";
        Shutdown();
        return false;
    }

    // Set maximum frame latency on DXGI device to 1 for lowest pen-to-pixel latency
    (void)dxgiDevice_->SetMaximumFrameLatency(1);

    initialized_ = true;
    return true;
#else
    if (outErr) *outErr = "VitralRhiDevice D3D11 solo aplica en Windows.";
    return false;
#endif
}

void VitralRhiDevice::Shutdown() {
    textureCache_.Clear();
#ifdef _WIN32
    dwriteFactory_.Reset();
    d2dDevice_.Reset();
    d2dFactory_.Reset();
    dxgiFactory_.Reset();
    dxgiDevice_.Reset();
    d3dContext_.Reset();
    d3dDevice_.Reset();
#endif
    initialized_ = false;
    isHardware_ = false;
    adapterNameUtf8_.clear();
}

bool VitralRhiDevice::IsDeviceLost() const {
#ifdef _WIN32
    if (!d3dDevice_) return true;
    return FAILED(d3dDevice_->GetDeviceRemovedReason());
#else
    return !initialized_;
#endif
}

bool VitralRhiDevice::RecoverIfDeviceLost(std::string* outErr) {
    if (!IsDeviceLost()) return true;
    return Initialize(preferHardware_, outErr);
}

#ifdef _WIN32
bool VitralRhiDevice::CreateCompositionSwapChain(
    int widthPx,
    int heightPx,
    Microsoft::WRL::ComPtr<IDXGISwapChain1>& outSwapChain,
    HANDLE* outWaitableObject,
    std::string* outErr) const
{
    outSwapChain.Reset();
    if (outWaitableObject) *outWaitableObject = nullptr;
    if (!initialized_ || !dxgiFactory_ || !d3dDevice_) {
        if (outErr) *outErr = "VitralRhiDevice no inicializado.";
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = static_cast<UINT>((std::max)(1, widthPx));
    desc.Height = static_cast<UINT>((std::max)(1, heightPx));
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.Stereo = FALSE;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    desc.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    HRESULT hr = dxgiFactory_->CreateSwapChainForComposition(d3dDevice_.Get(), &desc, nullptr, &outSwapChain);
    if (FAILED(hr) || !outSwapChain) {
        // Fallback without waitable flag if older display driver rejects it
        desc.Flags = 0;
        hr = dxgiFactory_->CreateSwapChainForComposition(d3dDevice_.Get(), &desc, nullptr, &outSwapChain);
        if (FAILED(hr) || !outSwapChain) {
            if (outErr) *outErr = "CreateSwapChainForComposition fallo.";
            return false;
        }
    } else if (outWaitableObject) {
        Microsoft::WRL::ComPtr<IDXGISwapChain2> sc2;
        if (SUCCEEDED(outSwapChain.As(&sc2)) && sc2) {
            (void)sc2->SetMaximumFrameLatency(1);
            *outWaitableObject = sc2->GetFrameLatencyWaitableObject();
        }
    }
    return true;
}

bool VitralRhiDevice::CreateD2DDeviceContext(Microsoft::WRL::ComPtr<ID2D1DeviceContext>& outCtx) const {
    outCtx.Reset();
    if (!initialized_ || !d2dDevice_) return false;
    return SUCCEEDED(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &outCtx)) && outCtx != nullptr;
}

bool VitralRhiDevice::BindSwapChainBackbuffer(
    IDXGISwapChain1* swapChain,
    ID2D1DeviceContext* d2dCtx,
    Microsoft::WRL::ComPtr<ID2D1Bitmap1>& outTargetBitmap) const
{
    outTargetBitmap.Reset();
    if (!swapChain || !d2dCtx) return false;
    Microsoft::WRL::ComPtr<IDXGISurface> surface;
    if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&surface))) || !surface) return false;

    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f);
    if (FAILED(d2dCtx->CreateBitmapFromDxgiSurface(surface.Get(), &props, &outTargetBitmap)) || !outTargetBitmap) {
        return false;
    }
    d2dCtx->SetTarget(outTargetBitmap.Get());
    return true;
}
#endif

} // namespace Vitral
