#include "Renderer.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

using Microsoft::WRL::ComPtr;

namespace {

std::filesystem::path ExecutableDirectory()
{
    std::vector<wchar_t> buffer(1024);
    for (;;) {
        const DWORD length = GetModuleFileNameW(
            nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return std::filesystem::current_path();
        }
        if (length < buffer.size() - 1) {
            return std::filesystem::path(buffer.data()).parent_path();
        }
        buffer.resize(buffer.size() * 2);
    }
}

HRESULT CompileShader(const std::filesystem::path& path,
                      const char* entryPoint,
                      const char* target,
                      ComPtr<ID3DBlob>& bytecode)
{
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
    flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompileFromFile(
        path.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
        entryPoint, target, flags, 0,
        bytecode.ReleaseAndGetAddressOf(), errors.ReleaseAndGetAddressOf());
    if (errors) {
        OutputDebugStringA(static_cast<const char*>(errors->GetBufferPointer()));
    }
    return hr;
}

D3D11_FILTER ToD3DFilter(FilterMode mode)
{
    switch (mode) {
    case FilterMode::Point:
        return D3D11_FILTER_MIN_MAG_MIP_POINT;
    case FilterMode::Bilinear:
        return D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    case FilterMode::Trilinear:
        return D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    case FilterMode::Anisotropic:
        return D3D11_FILTER_ANISOTROPIC;
    default:
        return D3D11_FILTER_MIN_MAG_MIP_POINT;
    }
}

D3D11_TEXTURE_ADDRESS_MODE ToD3DAddress(AddressMode mode)
{
    switch (mode) {
    case AddressMode::Wrap:
        return D3D11_TEXTURE_ADDRESS_WRAP;
    case AddressMode::Mirror:
        return D3D11_TEXTURE_ADDRESS_MIRROR;
    case AddressMode::Clamp:
        return D3D11_TEXTURE_ADDRESS_CLAMP;
    case AddressMode::Border:
        return D3D11_TEXTURE_ADDRESS_BORDER;
    case AddressMode::MirrorOnce:
        return D3D11_TEXTURE_ADDRESS_MIRROR_ONCE;
    default:
        return D3D11_TEXTURE_ADDRESS_CLAMP;
    }
}

std::array<float, 4> BorderColor(BorderMode mode)
{
    switch (mode) {
    case BorderMode::Black:
        return {0.0f, 0.0f, 0.0f, 1.0f};
    case BorderMode::White:
        return {1.0f, 1.0f, 1.0f, 1.0f};
    case BorderMode::Magenta:
        return {1.0f, 0.0f, 1.0f, 1.0f};
    case BorderMode::Cyan:
        return {0.0f, 1.0f, 1.0f, 1.0f};
    default:
        return {0.0f, 0.0f, 0.0f, 1.0f};
    }
}

std::uint32_t PackBgra(UINT r, UINT g, UINT b)
{
    return (0xFFu << 24) | ((r & 0xFFu) << 16) |
           ((g & 0xFFu) << 8) | (b & 0xFFu);
}

} // namespace

Renderer::~Renderer()
{
    ReleaseAll();
}

void Renderer::AttachWindow(HWND window)
{
    window_ = window;
    RECT clientRect = {};
    GetClientRect(window_, &clientRect);
    width_ = static_cast<UINT>(std::max<LONG>(1, clientRect.right - clientRect.left));
    height_ = static_cast<UINT>(std::max<LONG>(1, clientRect.bottom - clientRect.top));
    lastMessage_ = L"渲染窗口已就绪，尚未创建 D3D11 资源";
}

bool Renderer::ExecuteInitStep(InitStep step, const LabSettings& settings,
                               const InitSettings& initSettings)
{
    initSettings_ = initSettings;
    switch (step) {
    case InitStep::DeviceAndSwapChain:
        if (device_ && context_ && swapChain_) return Success(L"Device / Context / SwapChain 已存在");
        return CreateDeviceAndSwapChain() && Success(L"已创建 Device、Immediate Context 和 SwapChain");
    case InitStep::RenderTarget:
        if (!device_ || !context_ || !swapChain_) return Reject(L"请先创建 Device / Context / SwapChain");
        if (renderTargetView_) return Success(L"BackBuffer / RTV / Viewport 已存在");
        return CreateRenderTarget() && Success(L"已取得 BackBuffer，创建 RTV 并设置 Viewport");
    case InitStep::Pipeline:
        if (!device_) return Reject(L"请先创建 Device");
        if (vertexBuffer_ && vertexShader_ && pixelShader_ && inputLayout_ && rasterizer_)
            return Success(L"Shader / InputLayout / VertexBuffer / Rasterizer 已存在");
        return CreatePipeline() && Success(L"已编译 Shader 并创建图形管线资源");
    case InitStep::ConstantBuffer:
        if (!device_) return Reject(L"请先创建 Device");
        if (constantBuffer_) return Success(L"ConstantBuffer 已存在");
        if (!CreateConstantBuffer()) return false;
        {
        const std::wstring message =
            L"已创建 " + std::to_wstring(initSettings_.constantBufferBytes) + L" 字节 ConstantBuffer（" +
            (initSettings_.constantUpdate == ConstantUpdateMode::DynamicMap
                 ? std::wstring(L"DYNAMIC + Map")
                 : std::wstring(L"DEFAULT + UpdateSubresource")) + L"）";
        return Success(message.c_str());
        }
    case InitStep::Textures:
        if (!device_) return Reject(L"请先创建 Device");
        if (normalTextureView_ && coloredMipTextureView_)
            return Success(L"Texture2D / SRV / Mip 链已存在");
        return CreatePatternTextures() && Success(L"已创建两套 Texture2D、SRV 和完整 Mip 链");
    case InitStep::Sampler:
        if (!device_) return Reject(L"请先创建 Device");
        return UpdateSampler(settings, true) && Success(L"已根据当前界面参数创建 SamplerState");
    case InitStep::Complete:
        return IsReady() ? Success(L"所有初始化资源已就绪") : Reject(L"初始化尚未完成");
    }
    return Reject(L"未知初始化步骤");
}

bool Renderer::ExecuteNextInitStep(const LabSettings& settings,
                                   const InitSettings& initSettings)
{
    return ExecuteInitStep(NextInitStep(), settings, initSettings);
}

bool Renderer::InitializeAll(const LabSettings& settings,
                             const InitSettings& initSettings)
{
    while (!IsReady()) {
        if (!ExecuteNextInitStep(settings, initSettings)) return false;
    }
    return Success(L"完整初始化流程执行完成");
}

InitStep Renderer::NextInitStep() const noexcept
{
    if (!device_ || !context_ || !swapChain_) return InitStep::DeviceAndSwapChain;
    if (!renderTargetView_) return InitStep::RenderTarget;
    if (!vertexBuffer_ || !vertexShader_ || !pixelShader_ || !inputLayout_ || !rasterizer_)
        return InitStep::Pipeline;
    if (!constantBuffer_) return InitStep::ConstantBuffer;
    if (!normalTextureView_ || !coloredMipTextureView_) return InitStep::Textures;
    if (!sampler_) return InitStep::Sampler;
    return InitStep::Complete;
}

RendererState Renderer::State() const noexcept
{
    RendererState state = progress_;
    state.deviceAndSwapChain = device_ && context_ && swapChain_;
    state.renderTarget = renderTargetView_ != nullptr;
    state.pipeline = vertexBuffer_ && vertexShader_ && pixelShader_ && inputLayout_ && rasterizer_;
    state.constantBuffer = constantBuffer_ != nullptr;
    state.textures = normalTextureView_ && coloredMipTextureView_;
    state.sampler = sampler_ != nullptr;
    return state;
}

void Renderer::ReleaseAll()
{
    if (context_) context_->ClearState();
    sampler_.Reset();
    externalTextureView_.Reset();
    externalTexture_.Reset();
    coloredMipTextureView_.Reset();
    coloredMipTexture_.Reset();
    normalTextureView_.Reset();
    normalTexture_.Reset();
    rasterizer_.Reset();
    pixelShader_.Reset();
    vertexShader_.Reset();
    inputLayout_.Reset();
    constantBuffer_.Reset();
    vertexBuffer_.Reset();
    renderTargetView_.Reset();
    swapChain_.Reset();
    context_.Reset();
    device_.Reset();
    appliedSamplerRevision_ = 0;
    featureLevel_ = D3D_FEATURE_LEVEL_9_1;
    mipCount_ = 0;
    externalWidth_ = externalHeight_ = 0;
    useExternalFrame_ = false;
    drawCount_ = presentCount_ = 0;
    hasPresentedSurface_ = false;
    fps_ = 0.0;
    fpsFrameCount_ = 0;
    ResetFrameProgress();
    lastMessage_ = L"已 ClearState 并释放全部 D3D11 COM 资源";
}

bool Renderer::Resize(UINT width, UINT height)
{
    width_ = std::max<UINT>(1, width);
    height_ = std::max<UINT>(1, height);
    if (!swapChain_) return Reject(L"Resize 已记录窗口尺寸；SwapChain 尚未创建");
    if (!context_) return Reject(L"Resize 需要 Immediate Context");

    context_->OMSetRenderTargets(0, nullptr, nullptr);
    renderTargetView_.Reset();
    const HRESULT hr = swapChain_->ResizeBuffers(0, width_, height_, DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) return Fail(L"IDXGISwapChain::ResizeBuffers", hr);
    hasPresentedSurface_ = false;
    ResetFrameProgress();
    return CreateRenderTarget() && Success(L"已 ResizeBuffers 并重建 RTV / Viewport");
}

bool Renderer::UpdateFrameData(const LabSettings& settings)
{
    if (!constantBuffer_ || !context_) return Reject(L"更新常量前需要 ConstantBuffer 和 Context");
    if (!UpdateConstants(settings)) return false;
    progress_.constantsUpdated = true;
    progress_.targetCleared = false;
    progress_.drawIssued = false;
    progress_.presented = false;
    return Success(initSettings_.constantUpdate == ConstantUpdateMode::DynamicMap
        ? L"已 Map(WRITE_DISCARD) / memcpy / Unmap 更新常量缓冲"
        : L"已通过 UpdateSubresource 更新 DEFAULT 常量缓冲");
}

bool Renderer::ClearRenderTarget()
{
    if (!context_ || !renderTargetView_) return Reject(L"Clear 前需要 Context 和 RTV");
    const float clearColor[4] = {0.025f, 0.025f, 0.04f, 1.0f};
    context_->ClearRenderTargetView(renderTargetView_.Get(), clearColor);
    progress_.targetCleared = true;
    progress_.drawIssued = false;
    progress_.presented = false;
    return Success(L"已执行 ClearRenderTargetView");
}

bool Renderer::BindPipeline(const LabSettings& settings)
{
    if (!IsReady()) return Reject(L"绑定管线前必须完成全部初始化资源");
    if (!UpdateSampler(settings)) return false;

    const UINT stride = sizeof(Vertex);
    const UINT offset = 0;
    ID3D11RenderTargetView* rtv = renderTargetView_.Get();
    ID3D11Buffer* vertexBuffer = vertexBuffer_.Get();
    ID3D11Buffer* constantBuffer = constantBuffer_.Get();
    ID3D11ShaderResourceView* srv = useExternalFrame_ && externalTextureView_
        ? externalTextureView_.Get()
        : (settings.coloredMips ? coloredMipTextureView_.Get() : normalTextureView_.Get());
    ID3D11SamplerState* sampler = sampler_.Get();
    const float viewportScale = std::clamp(initSettings_.viewportPercent, 25u, 100u) / 100.0f;
    D3D11_VIEWPORT viewport = {};
    viewport.Width = static_cast<float>(width_) * viewportScale;
    viewport.Height = static_cast<float>(height_) * viewportScale;
    viewport.TopLeftX = (static_cast<float>(width_) - viewport.Width) * 0.5f;
    viewport.TopLeftY = (static_cast<float>(height_) - viewport.Height) * 0.5f;
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;

    context_->OMSetRenderTargets(1, &rtv, nullptr);
    context_->RSSetViewports(1, &viewport);
    context_->IASetInputLayout(inputLayout_.Get());
    context_->IASetVertexBuffers(0, 1, &vertexBuffer, &stride, &offset);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->VSSetShader(vertexShader_.Get(), nullptr, 0);
    context_->VSSetConstantBuffers(0, 1, &constantBuffer);
    context_->RSSetState(rasterizer_.Get());
    context_->PSSetShader(pixelShader_.Get(), nullptr, 0);
    context_->PSSetShaderResources(0, 1, &srv);
    context_->PSSetSamplers(0, 1, &sampler);
    progress_.pipelineBound = true;
    progress_.drawIssued = false;
    progress_.presented = false;
    return Success(L"已绑定 OM / RS / IA / VS / PS / CB / SRV / Sampler");
}

bool Renderer::IssueDraw()
{
    if (!progress_.constantsUpdated) return Reject(L"Draw 前请先更新 ConstantBuffer");
    if (!progress_.targetCleared) return Reject(L"Draw 前请先 Clear RTV");
    if (!progress_.pipelineBound) return Reject(L"Draw 前请先绑定 Pipeline");
    context_->Draw(6, 0);
    ++drawCount_;
    progress_.drawIssued = true;
    progress_.presented = false;
    return Success(L"已提交 Draw(6, 0)");
}

bool Renderer::Present(bool vsync)
{
    if (!swapChain_) return Reject(L"Present 前需要 SwapChain");
    if (!progress_.drawIssued) return Reject(L"Present 前请先提交 Draw");
    const HRESULT hr = swapChain_->Present(vsync ? 1u : 0u, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
        return Fail(L"IDXGISwapChain::Present (device removed)", device_->GetDeviceRemovedReason());
    if (FAILED(hr)) return Fail(L"IDXGISwapChain::Present", hr);
    ++presentCount_;
    hasPresentedSurface_ = true;
    progress_.presented = true;
    UpdateFps();
    return Success(vsync ? L"已执行 Present(1, 0)" : L"已执行 Present(0, 0)");
}

bool Renderer::RenderFrame(const LabSettings& settings)
{
    return UpdateFrameData(settings) && ClearRenderTarget() &&
           BindPipeline(settings) && IssueDraw() && Present(settings.vsync);
}

bool Renderer::EnsureExternalTexture(UINT width, UINT height)
{
    if (externalTexture_ && externalWidth_ == width && externalHeight_ == height)
        return true;
    if (!device_) return Reject(L"上传媒体帧前需要 D3D11 Device");

    externalTextureView_.Reset();
    externalTexture_.Reset();
    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    HRESULT hr = device_->CreateTexture2D(&desc, nullptr,
        externalTexture_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return Fail(L"CreateTexture2D(media frame)", hr);
    hr = device_->CreateShaderResourceView(externalTexture_.Get(), nullptr,
        externalTextureView_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return Fail(L"CreateShaderResourceView(media frame)", hr);
    externalWidth_ = width;
    externalHeight_ = height;
    return true;
}

bool Renderer::UploadExternalFrame(const std::uint8_t* bgra, UINT width,
                                   UINT height, UINT sourceStride)
{
    if (!bgra || width == 0 || height == 0) return Reject(L"媒体帧数据无效");
    if (!EnsureExternalTexture(width, height)) return false;
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    HRESULT hr = context_->Map(externalTexture_.Get(), 0,
                               D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) return Fail(L"Map(media texture)", hr);
    const UINT copyBytes = width * 4;
    for (UINT y = 0; y < height; ++y) {
        std::memcpy(static_cast<std::uint8_t*>(mapped.pData) +
                        static_cast<size_t>(y) * mapped.RowPitch,
                    bgra + static_cast<size_t>(y) * sourceStride, copyBytes);
    }
    context_->Unmap(externalTexture_.Get(), 0);
    useExternalFrame_ = true;
    return Success(L"已上传媒体帧到 D3D11 Texture2D / SRV");
}

void Renderer::ResetFrameProgress()
{
    progress_ = {};
}

bool Renderer::Success(const wchar_t* message)
{
    lastMessage_ = message;
    return true;
}

bool Renderer::Reject(const wchar_t* reason)
{
    lastMessage_ = std::wstring(L"操作被拒绝：") + reason;
    return false;
}

bool Renderer::Fail(const wchar_t* operation, HRESULT hr)
{
    wchar_t message[512] = {};
    swprintf_s(message, L"%s 失败，HRESULT=0x%08X", operation,
               static_cast<unsigned int>(hr));
    lastMessage_ = message;
    OutputDebugStringW(message);
    OutputDebugStringW(L"\n");
    return false;
}

bool Renderer::CreateDeviceAndSwapChain()
{
    DXGI_SWAP_CHAIN_DESC desc = {};
    desc.BufferDesc.Width = width_;
    desc.BufferDesc.Height = height_;
    desc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = std::clamp<UINT>(initSettings_.bufferCount, 1, 3);
    desc.OutputWindow = window_;
    desc.Windowed = TRUE;
    desc.SwapEffect = initSettings_.swapMode == SwapMode::FlipSequential
        ? DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL
        : DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL requestedLevels[] = {D3D_FEATURE_LEVEL_11_0};
    UINT flags = initSettings_.bgraSupport ? D3D11_CREATE_DEVICE_BGRA_SUPPORT : 0;
#if defined(_DEBUG)
    if (initSettings_.debugLayer) flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    const D3D_DRIVER_TYPE driverType = initSettings_.driver == DriverMode::Warp
        ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, driverType, nullptr, flags,
        requestedLevels, ARRAYSIZE(requestedLevels), D3D11_SDK_VERSION,
        &desc, swapChain_.ReleaseAndGetAddressOf(),
        device_.ReleaseAndGetAddressOf(), &featureLevel_,
        context_.ReleaseAndGetAddressOf());

#if defined(_DEBUG)
    if (hr == DXGI_ERROR_SDK_COMPONENT_MISSING) {
        flags &= ~D3D11_CREATE_DEVICE_DEBUG;
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, driverType, nullptr, flags,
            requestedLevels, ARRAYSIZE(requestedLevels), D3D11_SDK_VERSION,
            &desc, swapChain_.ReleaseAndGetAddressOf(),
            device_.ReleaseAndGetAddressOf(), &featureLevel_,
            context_.ReleaseAndGetAddressOf());
    }
#endif

    if (FAILED(hr)) {
        return Fail(L"D3D11CreateDeviceAndSwapChain", hr);
    }
    fpsWindowStartMs_ = GetTickCount64();
    return true;
}

bool Renderer::CreateRenderTarget()
{
    ComPtr<ID3D11Texture2D> backBuffer;
    HRESULT hr = swapChain_->GetBuffer(
        0, IID_PPV_ARGS(backBuffer.ReleaseAndGetAddressOf()));
    if (FAILED(hr)) {
        return Fail(L"IDXGISwapChain::GetBuffer", hr);
    }

    hr = device_->CreateRenderTargetView(
        backBuffer.Get(), nullptr, renderTargetView_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"ID3D11Device::CreateRenderTargetView", hr);
    }

    ID3D11RenderTargetView* rtv = renderTargetView_.Get();
    context_->OMSetRenderTargets(1, &rtv, nullptr);

    D3D11_VIEWPORT viewport = {};
    const float viewportScale = std::clamp(initSettings_.viewportPercent, 25u, 100u) / 100.0f;
    viewport.Width = static_cast<float>(width_) * viewportScale;
    viewport.Height = static_cast<float>(height_) * viewportScale;
    viewport.TopLeftX = (static_cast<float>(width_) - viewport.Width) * 0.5f;
    viewport.TopLeftY = (static_cast<float>(height_) - viewport.Height) * 0.5f;
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;
    context_->RSSetViewports(1, &viewport);
    return true;
}

bool Renderer::CreatePipeline()
{
    static constexpr Vertex vertices[] = {
        {{-1.0f, -1.0f, 0.0f}, {0.0f, 1.0f}},
        {{-1.0f,  1.0f, 0.0f}, {0.0f, 0.0f}},
        {{ 1.0f, -1.0f, 0.0f}, {1.0f, 1.0f}},
        {{ 1.0f, -1.0f, 0.0f}, {1.0f, 1.0f}},
        {{-1.0f,  1.0f, 0.0f}, {0.0f, 0.0f}},
        {{ 1.0f,  1.0f, 0.0f}, {1.0f, 0.0f}},
    };

    D3D11_BUFFER_DESC vertexDesc = {};
    vertexDesc.ByteWidth = sizeof(vertices);
    vertexDesc.Usage = D3D11_USAGE_IMMUTABLE;
    vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertexData = {};
    vertexData.pSysMem = vertices;

    HRESULT hr = device_->CreateBuffer(
        &vertexDesc, &vertexData, vertexBuffer_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"ID3D11Device::CreateBuffer (vertices)", hr);
    }

    const auto shaderPath = ExecutableDirectory() / L"quad.hlsl";
    ComPtr<ID3DBlob> vsBytecode;
    ComPtr<ID3DBlob> psBytecode;
    hr = CompileShader(shaderPath, "VSMain", "vs_5_0", vsBytecode);
    if (FAILED(hr)) {
        return Fail(L"Compile vertex shader", hr);
    }
    hr = CompileShader(shaderPath, "PSMain", "ps_5_0", psBytecode);
    if (FAILED(hr)) {
        return Fail(L"Compile pixel shader", hr);
    }

    hr = device_->CreateVertexShader(
        vsBytecode->GetBufferPointer(), vsBytecode->GetBufferSize(), nullptr,
        vertexShader_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"ID3D11Device::CreateVertexShader", hr);
    }
    hr = device_->CreatePixelShader(
        psBytecode->GetBufferPointer(), psBytecode->GetBufferSize(), nullptr,
        pixelShader_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"ID3D11Device::CreatePixelShader", hr);
    }

    const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,
         D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12,
         D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    hr = device_->CreateInputLayout(
        elements, ARRAYSIZE(elements), vsBytecode->GetBufferPointer(),
        vsBytecode->GetBufferSize(), inputLayout_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"ID3D11Device::CreateInputLayout", hr);
    }

    D3D11_RASTERIZER_DESC rasterizerDesc = {};
    rasterizerDesc.FillMode = initSettings_.fillMode == FillMode::Wireframe
        ? D3D11_FILL_WIREFRAME : D3D11_FILL_SOLID;
    switch (initSettings_.cullMode) {
    case CullMode::Back: rasterizerDesc.CullMode = D3D11_CULL_BACK; break;
    case CullMode::Front: rasterizerDesc.CullMode = D3D11_CULL_FRONT; break;
    default: rasterizerDesc.CullMode = D3D11_CULL_NONE; break;
    }
    rasterizerDesc.FrontCounterClockwise = initSettings_.frontCounterClockwise;
    rasterizerDesc.DepthClipEnable = TRUE;
    hr = device_->CreateRasterizerState(
        &rasterizerDesc, rasterizer_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"ID3D11Device::CreateRasterizerState", hr);
    }
    return true;
}

bool Renderer::CreateConstantBuffer()
{
    D3D11_BUFFER_DESC desc = {};
    desc.ByteWidth = std::max<UINT>(16, initSettings_.constantBufferBytes);
    desc.Usage = initSettings_.constantUpdate == ConstantUpdateMode::DynamicMap
        ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    desc.CPUAccessFlags = initSettings_.constantUpdate == ConstantUpdateMode::DynamicMap
        ? D3D11_CPU_ACCESS_WRITE : 0;
    const HRESULT hr = device_->CreateBuffer(
        &desc, nullptr, constantBuffer_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"ID3D11Device::CreateBuffer (constant buffer)", hr);
    }
    return true;
}

bool Renderer::CreatePatternTextures()
{
    return CreatePatternTexture(false, normalTexture_, normalTextureView_) &&
           CreatePatternTexture(true, coloredMipTexture_, coloredMipTextureView_);
}

bool Renderer::CreatePatternTexture(
    bool coloredMips,
    ComPtr<ID3D11Texture2D>& texture,
    ComPtr<ID3D11ShaderResourceView>& view)
{
    const UINT textureSize = std::clamp<UINT>(initSettings_.textureSize, 128, 1024);
    UINT value = textureSize;
    mipCount_ = 1;
    while (initSettings_.fullMipChain && value > 1) {
        value >>= 1;
        ++mipCount_;
    }

    static constexpr std::array<std::array<UINT, 3>, 10> mipTints = {{
        {{255, 255, 255}}, {{255, 70, 70}}, {{70, 255, 70}},
        {{70, 110, 255}}, {{255, 230, 70}}, {{255, 70, 255}},
        {{70, 255, 255}}, {{255, 150, 50}}, {{155, 90, 255}},
        {{170, 170, 170}},
    }};

    std::vector<std::vector<std::uint32_t>> storage(mipCount_);
    std::vector<D3D11_SUBRESOURCE_DATA> initialData(mipCount_);

    UINT width = textureSize;
    UINT height = textureSize;
    for (UINT level = 0; level < mipCount_; ++level) {
        auto& pixels = storage[level];
        pixels.resize(static_cast<size_t>(width) * height);

        const auto tint = mipTints[std::min<size_t>(level, mipTints.size() - 1)];
        for (UINT y = 0; y < height; ++y) {
            for (UINT x = 0; x < width; ++x) {
                const UINT checkerSize = std::max<UINT>(1, 16u >> std::min(level, 4u));
                const bool light = (((x / checkerSize) + (y / checkerSize)) & 1u) == 0;
                const UINT intensity = light ? 235u : 45u;

                UINT r = intensity;
                UINT g = light ? 205u : 55u;
                UINT b = light ? 90u : 215u;
                if (coloredMips) {
                    r = intensity * tint[0] / 255u;
                    g = intensity * tint[1] / 255u;
                    b = intensity * tint[2] / 255u;
                }

                // White coordinate guides make WRAP/MIRROR/CLAMP easier to see.
                if (x < 2 || y < 2 || x + 2 >= width || y + 2 >= height) {
                    r = g = b = 255u;
                }
                pixels[static_cast<size_t>(y) * width + x] = PackBgra(r, g, b);
            }
        }

        initialData[level].pSysMem = pixels.data();
        initialData[level].SysMemPitch = width * sizeof(std::uint32_t);
        width = std::max<UINT>(1, width / 2);
        height = std::max<UINT>(1, height / 2);
    }

    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = textureSize;
    desc.Height = textureSize;
    desc.MipLevels = mipCount_;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    HRESULT hr = device_->CreateTexture2D(
        &desc, initialData.data(), texture.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"ID3D11Device::CreateTexture2D (mip chain)", hr);
    }
    hr = device_->CreateShaderResourceView(
        texture.Get(), nullptr, view.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"ID3D11Device::CreateShaderResourceView", hr);
    }
    return true;
}

bool Renderer::UpdateSampler(const LabSettings& settings, bool force)
{
    if (!device_) return Reject(L"创建 SamplerState 前需要 Device");
    if (!force && sampler_ && appliedSamplerRevision_ == settings.samplerRevision) {
        return true;
    }

    D3D11_SAMPLER_DESC desc = {};
    desc.Filter = ToD3DFilter(settings.filter);
    desc.AddressU = ToD3DAddress(settings.addressU);
    desc.AddressV = ToD3DAddress(settings.addressV);
    desc.AddressW = ToD3DAddress(settings.addressW);
    desc.MipLODBias = settings.mipLodBias;
    desc.MaxAnisotropy = std::clamp<UINT>(settings.maxAnisotropy, 1, 16);
    desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    const auto color = BorderColor(settings.border);
    std::copy(color.begin(), color.end(), desc.BorderColor);
    desc.MinLOD = settings.minLod;
    desc.MaxLOD = std::max(settings.minLod, settings.maxLod);

    ComPtr<ID3D11SamplerState> newSampler;
    const HRESULT hr = device_->CreateSamplerState(
        &desc, newSampler.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        return Fail(L"ID3D11Device::CreateSamplerState", hr);
    }

    sampler_ = std::move(newSampler);
    appliedSamplerRevision_ = settings.samplerRevision;
    return true;
}

bool Renderer::UpdateConstants(const LabSettings& settings)
{
    const SceneConstants constants = {
        {settings.uvScaleX, settings.uvScaleY},
        {settings.uvOffsetX, settings.uvOffsetY},
    };
    if (initSettings_.constantUpdate == ConstantUpdateMode::DefaultUpdateSubresource) {
        std::array<std::uint8_t, 64> storage = {};
        std::memcpy(storage.data(), &constants, sizeof(constants));
        context_->UpdateSubresource(constantBuffer_.Get(), 0, nullptr,
                                    storage.data(), 0, 0);
        return true;
    }

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    const HRESULT hr = context_->Map(
        constantBuffer_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) {
        return Fail(L"ID3D11DeviceContext::Map (constant buffer)", hr);
    }

    std::memcpy(mapped.pData, &constants, sizeof(constants));
    context_->Unmap(constantBuffer_.Get(), 0);
    return true;
}

void Renderer::UpdateFps()
{
    ++fpsFrameCount_;
    const std::uint64_t now = GetTickCount64();
    const std::uint64_t elapsed = now - fpsWindowStartMs_;
    if (elapsed >= 500) {
        fps_ = static_cast<double>(fpsFrameCount_) * 1000.0 /
               static_cast<double>(elapsed);
        fpsFrameCount_ = 0;
        fpsWindowStartMs_ = now;
    }
}
