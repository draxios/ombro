// Ombro — Direct3D 11 wireframe renderer
// AGPL-3.0 License

#include "renderer.h"
#include "shaders.h"
#include <d3dcompiler.h>
#include <cstring>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

namespace ombro {

static const int INITIAL_MAX_VERTICES = 16384;
static const int INITIAL_MAX_INDICES  = 65536;

template<typename T>
static void SafeRelease(T*& ptr) {
    if (ptr) { ptr->Release(); ptr = nullptr; }
}

// Check HRESULT and return false on failure
#define HR_CHECK(hr) do { if (FAILED(hr)) return false; } while(0)

// HRESULTs that mean the GPU device is gone and the pipeline must be rebuilt
static bool IsDeviceLostError(HRESULT hr) {
    return hr == DXGI_ERROR_DEVICE_REMOVED
        || hr == DXGI_ERROR_DEVICE_RESET
        || hr == DXGI_ERROR_DEVICE_HUNG
        || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

static ID3DBlob* CompileShader(const char* source, const char* entry, const char* target) {
    ID3DBlob* blob = nullptr;
    ID3DBlob* errors = nullptr;
    UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
    HRESULT hr = D3DCompile(source, strlen(source), nullptr, nullptr, nullptr,
                            entry, target, flags, 0, &blob, &errors);
    if (errors) errors->Release();
    if (FAILED(hr)) { if (blob) blob->Release(); return nullptr; }
    return blob;
}

Renderer::~Renderer() {
    Shutdown();
}

bool Renderer::Init(HWND hwnd, int width, int height) {
    hwnd_ = hwnd;
    width_ = width > 0 ? width : 1;
    height_ = height > 0 ? height : 1;
    deviceLost_ = false;

    if (!CreatePipeline()) {
        Shutdown();
        return false;
    }
    return true;
}

// Create every D3D object. Shared by Init() and HandleDeviceLost().
bool Renderer::CreatePipeline() {
    if (!CreateDeviceAndSwapChain(hwnd_, width_, height_)) return false;
    if (!CreateRenderTargets()) return false;
    if (!CreateShaders()) return false;
    if (!CreateBuffers()) return false;
    if (!CreateStates()) return false;
    currentFrame_ = 0;
    return true;
}

void Renderer::Shutdown() {
    if (context_) context_->ClearState();

    ReleaseRenderTargets();
    SafeRelease(backBufferRTV_);
    SafeRelease(wireVS_);
    SafeRelease(wirePS_);
    SafeRelease(wireLayout_);
    SafeRelease(fadeVS_);
    SafeRelease(fadePS_);
    SafeRelease(wireRaster_);
    SafeRelease(solidRaster_);
    SafeRelease(additiveBlendState_);
    SafeRelease(sampler_);
    SafeRelease(noDepthState_);
    SafeRelease(vertexBuffer_);
    SafeRelease(indexBuffer_);
    SafeRelease(constantBuffer_);
    SafeRelease(fadeConstBuffer_);
    SafeRelease(swapChain_);
    SafeRelease(context_);
    SafeRelease(device_);
    maxVertices_ = 0;
    maxIndices_ = 0;
}

bool Renderer::IsReady() const {
    return !deviceLost_ && context_ && swapChain_ && backBufferRTV_
        && frameRTV_[0] && frameRTV_[1] && frameSRV_[0] && frameSRV_[1]
        && vertexBuffer_ && indexBuffer_;
}

void Renderer::Resize(int width, int height) {
    if (width <= 0 || height <= 0) return;
    if (width == width_ && height == height_) return;

    width_ = width;
    height_ = height;

    // While the device is lost, HandleDeviceLost() will build at the new size
    if (deviceLost_ || !device_ || !context_ || !swapChain_) return;

    context_->OMSetRenderTargets(0, nullptr, nullptr);
    ReleaseRenderTargets();
    SafeRelease(backBufferRTV_);

    HRESULT hr = swapChain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
    // Any failure here leaves us without render targets; a full rebuild recovers
    if (FAILED(hr) || !CreateRenderTargets()) {
        deviceLost_ = true;
    }
}

void Renderer::BeginFrame(float fadeAmount) {
    if (!IsReady()) return;

    int prev = currentFrame_;
    int curr = 1 - currentFrame_;

    // Render faded previous frame onto current target
    context_->OMSetRenderTargets(1, &frameRTV_[curr], nullptr);
    float clearColor[4] = {0, 0, 0, 1};
    context_->ClearRenderTargetView(frameRTV_[curr], clearColor);

    D3D11_VIEWPORT vp = {0, 0, (float)width_, (float)height_, 0, 1};
    context_->RSSetViewports(1, &vp);

    if (fadeAmount < 1.0f) {
        // Draw faded copy of previous frame
        struct { float alpha; float pad[3]; } fc = {1.0f - fadeAmount, {}};
        context_->UpdateSubresource(fadeConstBuffer_, 0, nullptr, &fc, 0, 0);

        context_->RSSetState(solidRaster_);
        float blendFactor[4] = {0, 0, 0, 0};
        context_->OMSetBlendState(nullptr, blendFactor, 0xFFFFFFFF);
        context_->OMSetDepthStencilState(noDepthState_, 0);

        context_->VSSetShader(fadeVS_, nullptr, 0);
        context_->PSSetShader(fadePS_, nullptr, 0);
        context_->PSSetConstantBuffers(0, 1, &fadeConstBuffer_);
        context_->PSSetShaderResources(0, 1, &frameSRV_[prev]);
        context_->PSSetSamplers(0, 1, &sampler_);

        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_->IASetInputLayout(nullptr);
        context_->Draw(3, 0);

        // Unbind SRV so we can use the texture as render target later
        ID3D11ShaderResourceView* nullSRV = nullptr;
        context_->PSSetShaderResources(0, 1, &nullSRV);
    }

    // Set up for wireframe drawing with additive blending (phosphor glow)
    context_->RSSetState(wireRaster_);
    float blendFactor[4] = {0, 0, 0, 0};
    context_->OMSetBlendState(additiveBlendState_, blendFactor, 0xFFFFFFFF);
    context_->OMSetDepthStencilState(noDepthState_, 0);
}

bool Renderer::CreateDynamicBuffer(UINT byteWidth, UINT bindFlags, ID3D11Buffer** out) {
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = byteWidth;
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = bindFlags;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return SUCCEEDED(device_->CreateBuffer(&bd, nullptr, out));
}

void Renderer::DrawLines(const Vertex* vertices, int vertexCount,
                         const uint32_t* indices, int indexCount,
                         const float* viewProj) {
    if (!vertices || vertexCount <= 0 || !indices || indexCount <= 0) return;
    if (!IsReady()) return;

    // Grow vertex buffer if needed. On failure, reset capacity so we retry
    // next frame instead of mapping a null buffer.
    if (vertexCount > maxVertices_) {
        SafeRelease(vertexBuffer_);
        int newMax = vertexCount + 1024;
        if (!CreateDynamicBuffer(newMax * sizeof(Vertex), D3D11_BIND_VERTEX_BUFFER, &vertexBuffer_)) {
            maxVertices_ = 0;
            return;
        }
        maxVertices_ = newMax;
    }

    // Grow index buffer if needed
    if (indexCount > maxIndices_) {
        SafeRelease(indexBuffer_);
        int newMax = indexCount + 2048;
        if (!CreateDynamicBuffer(newMax * sizeof(uint32_t), D3D11_BIND_INDEX_BUFFER, &indexBuffer_)) {
            maxIndices_ = 0;
            return;
        }
        maxIndices_ = newMax;
    }

    // Upload vertex data
    D3D11_MAPPED_SUBRESOURCE mapped;
    HRESULT hr = context_->Map(vertexBuffer_, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) { if (IsDeviceLostError(hr)) deviceLost_ = true; return; }
    memcpy(mapped.pData, vertices, vertexCount * sizeof(Vertex));
    context_->Unmap(vertexBuffer_, 0);

    // Upload index data
    hr = context_->Map(indexBuffer_, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) { if (IsDeviceLostError(hr)) deviceLost_ = true; return; }
    memcpy(mapped.pData, indices, indexCount * sizeof(uint32_t));
    context_->Unmap(indexBuffer_, 0);

    // Upload constant buffer (view-projection matrix)
    context_->UpdateSubresource(constantBuffer_, 0, nullptr, viewProj, 0, 0);

    // Draw
    context_->VSSetShader(wireVS_, nullptr, 0);
    context_->PSSetShader(wirePS_, nullptr, 0);
    context_->VSSetConstantBuffers(0, 1, &constantBuffer_);

    UINT stride = sizeof(Vertex);
    UINT offset = 0;
    context_->IASetVertexBuffers(0, 1, &vertexBuffer_, &stride, &offset);
    context_->IASetIndexBuffer(indexBuffer_, DXGI_FORMAT_R32_UINT, 0);
    context_->IASetInputLayout(wireLayout_);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);

    context_->DrawIndexed(indexCount, 0, 0);
}

void Renderer::Composite() {
    if (!IsReady()) return;

    int curr = 1 - currentFrame_;

    // Copy current frame texture to back buffer. Flip-model swap chains unbind
    // the back buffer after Present, so it is rebound every frame.
    context_->OMSetRenderTargets(1, &backBufferRTV_, nullptr);
    float clearColor[4] = {0, 0, 0, 1};
    context_->ClearRenderTargetView(backBufferRTV_, clearColor);

    D3D11_VIEWPORT vp = {0, 0, (float)width_, (float)height_, 0, 1};
    context_->RSSetViewports(1, &vp);

    // Draw fullscreen quad with the current frame texture
    struct { float alpha; float pad[3]; } fc = {1.0f, {}};
    context_->UpdateSubresource(fadeConstBuffer_, 0, nullptr, &fc, 0, 0);

    context_->RSSetState(solidRaster_);
    float blendFactor[4] = {0, 0, 0, 0};
    context_->OMSetBlendState(nullptr, blendFactor, 0xFFFFFFFF);
    context_->OMSetDepthStencilState(noDepthState_, 0);

    context_->VSSetShader(fadeVS_, nullptr, 0);
    context_->PSSetShader(fadePS_, nullptr, 0);
    context_->PSSetConstantBuffers(0, 1, &fadeConstBuffer_);
    context_->PSSetShaderResources(0, 1, &frameSRV_[curr]);
    context_->PSSetSamplers(0, 1, &sampler_);

    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->IASetInputLayout(nullptr);
    context_->Draw(3, 0);

    ID3D11ShaderResourceView* nullSRV = nullptr;
    context_->PSSetShaderResources(0, 1, &nullSRV);

    // Leave line-drawing state bound so overlay DrawLines() calls land on the
    // back buffer, on top of the afterglow, without entering the trails.
    context_->RSSetState(wireRaster_);
    context_->OMSetBlendState(additiveBlendState_, blendFactor, 0xFFFFFFFF);
}

void Renderer::Present() {
    if (!IsReady()) return;

    int curr = 1 - currentFrame_;
    HRESULT hr = swapChain_->Present(1, 0);
    if (IsDeviceLostError(hr)) {
        deviceLost_ = true;
        return;
    }
    currentFrame_ = curr;
}

bool Renderer::HandleDeviceLost() {
    if (!deviceLost_) return true;

    Shutdown();
    if (!CreatePipeline()) {
        // Stay "lost" and leave nothing half-built; the caller may retry later
        Shutdown();
        return false;
    }
    deviceLost_ = false;
    return true;
}

// --- Private implementation ---

bool Renderer::CreateDeviceAndSwapChain(HWND hwnd, int w, int h) {
    DXGI_SWAP_CHAIN_DESC scd = {};
    scd.BufferCount = 2;
    scd.BufferDesc.Width = w;
    scd.BufferDesc.Height = h;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferDesc.RefreshRate.Numerator = 0;   // let DXGI pick (windowed)
    scd.BufferDesc.RefreshRate.Denominator = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = hwnd;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;

    D3D_FEATURE_LEVEL featureLevel;
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1};

    UINT flagOptions[2] = {0, 0};
    int numFlagOptions = 1;
#ifdef _DEBUG
    // Debug layer is only present with Graphics Tools installed; retry without it
    flagOptions[0] = D3D11_CREATE_DEVICE_DEBUG;
    numFlagOptions = 2;
#endif

    // Hardware first, WARP software renderer as last resort
    const D3D_DRIVER_TYPE drivers[] = {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP};

    // Flip model (Win10 / Win8) is lower-latency and composes better with DWM;
    // legacy blt model keeps Windows 7 working.
    const DXGI_SWAP_EFFECT effects[] = {
        DXGI_SWAP_EFFECT_FLIP_DISCARD,
        DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL,
        DXGI_SWAP_EFFECT_DISCARD,
    };

    HRESULT hr = E_FAIL;
    for (D3D_DRIVER_TYPE driver : drivers) {
        for (DXGI_SWAP_EFFECT effect : effects) {
            for (int f = 0; f < numFlagOptions; f++) {
                scd.SwapEffect = effect;
                hr = D3D11CreateDeviceAndSwapChain(
                    nullptr, driver, nullptr, flagOptions[f],
                    levels, 2, D3D11_SDK_VERSION, &scd,
                    &swapChain_, &device_, &featureLevel, &context_);
                if (SUCCEEDED(hr)) goto created;
                SafeRelease(swapChain_);
                SafeRelease(context_);
                SafeRelease(device_);
            }
        }
    }
    return false;

created:
    // We do our own borderless fullscreen (F11). Stop DXGI from hijacking
    // Alt+Enter into exclusive mode, which would fight our window styles.
    {
        IDXGIFactory* factory = nullptr;
        if (SUCCEEDED(swapChain_->GetParent(__uuidof(IDXGIFactory), (void**)&factory))) {
            factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
            factory->Release();
        }
    }
    return true;
}

bool Renderer::CreateRenderTargets() {
    // Back buffer RTV
    ID3D11Texture2D* backBuffer = nullptr;
    HR_CHECK(swapChain_->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&backBuffer));
    HRESULT hr = device_->CreateRenderTargetView(backBuffer, nullptr, &backBufferRTV_);
    backBuffer->Release();
    HR_CHECK(hr);

    // Ping-pong frame textures for afterglow
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = width_;
    td.Height = height_;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    for (int i = 0; i < 2; i++) {
        HR_CHECK(device_->CreateTexture2D(&td, nullptr, &frameTex_[i]));
        HR_CHECK(device_->CreateRenderTargetView(frameTex_[i], nullptr, &frameRTV_[i]));
        HR_CHECK(device_->CreateShaderResourceView(frameTex_[i], nullptr, &frameSRV_[i]));

        // Clear to black
        float black[4] = {0, 0, 0, 1};
        context_->ClearRenderTargetView(frameRTV_[i], black);
    }

    return true;
}

bool Renderer::CreateShaders() {
    // Wireframe shaders
    ID3DBlob* vsBlob = CompileShader(g_wireframeVS, "main", "vs_4_0");
    if (!vsBlob) return false;
    HRESULT hr = device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &wireVS_);
    if (FAILED(hr)) { vsBlob->Release(); return false; }

    D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT,  0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    hr = device_->CreateInputLayout(layout, 2, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &wireLayout_);
    vsBlob->Release();
    HR_CHECK(hr);

    ID3DBlob* psBlob = CompileShader(g_wireframePS, "main", "ps_4_0");
    if (!psBlob) return false;
    hr = device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &wirePS_);
    psBlob->Release();
    HR_CHECK(hr);

    // Fullscreen fade shaders
    vsBlob = CompileShader(g_fullscreenVS, "main", "vs_4_0");
    if (!vsBlob) return false;
    hr = device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &fadeVS_);
    vsBlob->Release();
    HR_CHECK(hr);

    psBlob = CompileShader(g_fadePS, "main", "ps_4_0");
    if (!psBlob) return false;
    hr = device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &fadePS_);
    psBlob->Release();
    HR_CHECK(hr);

    return true;
}

bool Renderer::CreateBuffers() {
    if (!CreateDynamicBuffer(INITIAL_MAX_VERTICES * sizeof(Vertex), D3D11_BIND_VERTEX_BUFFER, &vertexBuffer_))
        return false;
    maxVertices_ = INITIAL_MAX_VERTICES;

    if (!CreateDynamicBuffer(INITIAL_MAX_INDICES * sizeof(uint32_t), D3D11_BIND_INDEX_BUFFER, &indexBuffer_))
        return false;
    maxIndices_ = INITIAL_MAX_INDICES;

    // Constant buffer for wireframe view-projection (64 bytes = 4x4 float matrix)
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = 64;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    HR_CHECK(device_->CreateBuffer(&bd, nullptr, &constantBuffer_));

    // Constant buffer for fade alpha (16 bytes)
    bd.ByteWidth = 16;
    HR_CHECK(device_->CreateBuffer(&bd, nullptr, &fadeConstBuffer_));

    return true;
}

bool Renderer::CreateStates() {
    // Wireframe rasterizer
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_WIREFRAME;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.AntialiasedLineEnable = TRUE;
    HR_CHECK(device_->CreateRasterizerState(&rd, &wireRaster_));

    // Solid rasterizer (for fullscreen triangle)
    rd.FillMode = D3D11_FILL_SOLID;
    HR_CHECK(device_->CreateRasterizerState(&rd, &solidRaster_));

    // Additive blending (for wireframe — phosphor glow at intersections)
    D3D11_BLEND_DESC abd = {};
    abd.RenderTarget[0].BlendEnable = TRUE;
    abd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    abd.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    abd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    abd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    abd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    abd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    abd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    HR_CHECK(device_->CreateBlendState(&abd, &additiveBlendState_));

    // Sampler
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    HR_CHECK(device_->CreateSamplerState(&sd, &sampler_));

    // No depth testing
    D3D11_DEPTH_STENCIL_DESC dsd = {};
    dsd.DepthEnable = FALSE;
    HR_CHECK(device_->CreateDepthStencilState(&dsd, &noDepthState_));

    return true;
}

void Renderer::ReleaseRenderTargets() {
    for (int i = 0; i < 2; i++) {
        SafeRelease(frameSRV_[i]);
        SafeRelease(frameRTV_[i]);
        SafeRelease(frameTex_[i]);
    }
}

} // namespace ombro
