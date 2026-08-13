#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

enum class FilterMode : int { Point, Bilinear, Trilinear, Anisotropic };
enum class AddressMode : int { Wrap, Mirror, Clamp, Border, MirrorOnce };
enum class BorderMode : int { Black, White, Magenta, Cyan };
enum class DriverMode : int { Hardware, Warp };
enum class SwapMode : int { Discard, FlipSequential };
enum class FillMode : int { Solid, Wireframe };
enum class CullMode : int { None, Back, Front };
enum class ConstantUpdateMode : int { DynamicMap, DefaultUpdateSubresource };

struct InitSettings
{
    DriverMode driver = DriverMode::Hardware;
    bool debugLayer = true;
    bool bgraSupport = true;
    UINT bufferCount = 2;
    SwapMode swapMode = SwapMode::Discard;
    UINT viewportPercent = 100;
    FillMode fillMode = FillMode::Solid;
    CullMode cullMode = CullMode::None;
    bool frontCounterClockwise = false;
    UINT constantBufferBytes = 16;
    ConstantUpdateMode constantUpdate = ConstantUpdateMode::DynamicMap;
    UINT textureSize = 512;
    bool fullMipChain = true;
};

struct LabSettings
{
    FilterMode filter = FilterMode::Trilinear;
    AddressMode addressU = AddressMode::Wrap;
    AddressMode addressV = AddressMode::Wrap;
    AddressMode addressW = AddressMode::Clamp;
    BorderMode border = BorderMode::Magenta;
    float mipLodBias = 0.0f;
    UINT maxAnisotropy = 8;
    float minLod = 0.0f;
    float maxLod = 9.0f;
    float uvScaleX = 3.0f;
    float uvScaleY = 3.0f;
    float uvOffsetX = 0.0f;
    float uvOffsetY = 0.0f;
    bool coloredMips = true;
    bool vsync = true;
    std::uint64_t samplerRevision = 1;
};

enum class InitStep : int
{
    DeviceAndSwapChain,
    RenderTarget,
    Pipeline,
    ConstantBuffer,
    Textures,
    Sampler,
    Complete,
};

struct RendererState
{
    bool deviceAndSwapChain = false;
    bool renderTarget = false;
    bool pipeline = false;
    bool constantBuffer = false;
    bool textures = false;
    bool sampler = false;
    bool constantsUpdated = false;
    bool targetCleared = false;
    bool pipelineBound = false;
    bool drawIssued = false;
    bool presented = false;
};

class Renderer
{
public:
    Renderer() = default;
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void AttachWindow(HWND window);
    bool ExecuteInitStep(InitStep step, const LabSettings& settings,
                         const InitSettings& initSettings);
    bool ExecuteNextInitStep(const LabSettings& settings,
                             const InitSettings& initSettings);
    bool InitializeAll(const LabSettings& settings,
                       const InitSettings& initSettings);
    void ReleaseAll();

    bool UpdateFrameData(const LabSettings& settings);
    bool ClearRenderTarget();
    bool BindPipeline(const LabSettings& settings);
    bool IssueDraw();
    bool Present(bool vsync);
    bool RenderFrame(const LabSettings& settings);
    bool Resize(UINT width, UINT height);
    bool UploadExternalFrame(const std::uint8_t* bgra, UINT width, UINT height,
                             UINT sourceStride);
    void UseExternalFrame(bool enabled) noexcept { useExternalFrame_ = enabled; }

    InitStep NextInitStep() const noexcept;
    RendererState State() const noexcept;
    bool IsReady() const noexcept { return NextInitStep() == InitStep::Complete; }
    const std::wstring& LastMessage() const noexcept { return lastMessage_; }
    double Fps() const noexcept { return fps_; }
    D3D_FEATURE_LEVEL FeatureLevel() const noexcept { return featureLevel_; }
    std::uint64_t DrawCount() const noexcept { return drawCount_; }
    std::uint64_t PresentCount() const noexcept { return presentCount_; }
    bool HasPresentedSurface() const noexcept { return hasPresentedSurface_; }

private:
    struct Vertex { float position[3]; float texcoord[2]; };
    struct alignas(16) SceneConstants
    {
        float uvScale[2];
        float uvOffset[2];
    };
    static_assert(sizeof(SceneConstants) == 16,
                  "The constant buffer must occupy one 16-byte register.");

    bool CreateDeviceAndSwapChain();
    bool CreateRenderTarget();
    bool CreatePipeline();
    bool CreateConstantBuffer();
    bool CreatePatternTextures();
    bool EnsureExternalTexture(UINT width, UINT height);
    bool CreatePatternTexture(bool coloredMips,
                              Microsoft::WRL::ComPtr<ID3D11Texture2D>& texture,
                              Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& view);
    bool UpdateSampler(const LabSettings& settings, bool force = false);
    bool UpdateConstants(const LabSettings& settings);
    bool Fail(const wchar_t* operation, HRESULT hr);
    bool Reject(const wchar_t* reason);
    bool Success(const wchar_t* message);
    void ResetFrameProgress();
    void UpdateFps();

    HWND window_ = nullptr;
    UINT width_ = 1;
    UINT height_ = 1;
    UINT mipCount_ = 0;
    D3D_FEATURE_LEVEL featureLevel_ = D3D_FEATURE_LEVEL_9_1;
    std::uint64_t appliedSamplerRevision_ = 0;
    std::uint64_t fpsWindowStartMs_ = 0;
    UINT fpsFrameCount_ = 0;
    double fps_ = 0.0;
    std::uint64_t drawCount_ = 0;
    std::uint64_t presentCount_ = 0;
    bool hasPresentedSurface_ = false;
    bool useExternalFrame_ = false;
    UINT externalWidth_ = 0;
    UINT externalHeight_ = 0;
    std::wstring lastMessage_ = L"等待初始化";
    RendererState progress_;
    InitSettings initSettings_;

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain> swapChain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> renderTargetView_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> vertexBuffer_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constantBuffer_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> inputLayout_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> normalTexture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> normalTextureView_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> coloredMipTexture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> coloredMipTextureView_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> externalTexture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> externalTextureView_;
};
