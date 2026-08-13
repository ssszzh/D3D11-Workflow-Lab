#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <windowsx.h>

#include "Renderer.h"
#include "MediaSource.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")

namespace {

constexpr wchar_t kMainClassName[] = L"D3D11WorkflowLabMainWindow";
constexpr wchar_t kRenderClassName[] = L"D3D11WorkflowLabRenderWindow";
constexpr wchar_t kWindowTitle[] = L"D3D11 Initialization & Rendering Workflow Lab";
constexpr int kPanelWidth = 620;

enum ControlId : int
{
    IdPageFlow = 100,
    IdPageSampler,
    IdPageMedia,
    IdPageInitParams,
    IdStageDevice,
    IdStageRtv,
    IdStagePipeline,
    IdStageConstant,
    IdStageTextures,
    IdStageSampler,
    IdInitNext,
    IdInitAll,
    IdReleaseAll,
    IdUpdateConstants,
    IdClearRtv,
    IdBindPipeline,
    IdDraw,
    IdPresent,
    IdSingleFrame,
    IdResizeBuffers,
    IdContinuous,
    IdClearLog,
    IdFilter,
    IdAddressU,
    IdAddressV,
    IdAddressW,
    IdBorderColor,
    IdMipBias,
    IdAnisotropy,
    IdMinLod,
    IdMaxLod,
    IdUvScaleX,
    IdUvScaleY,
    IdUvOffsetX,
    IdUvOffsetY,
    IdColoredMips,
    IdVsync,
    IdResetParameters,
    IdChooseMp4,
    IdPauseMedia,
    IdStopMedia,
    IdLoopMedia,
    IdRefreshCameras,
    IdCameraList,
    IdStartCamera,
    IdStopCamera,
    IdDriverMode,
    IdDebugLayer,
    IdBgraSupport,
    IdBufferCount,
    IdSwapMode,
    IdViewportPercent,
    IdFillMode,
    IdCullMode,
    IdFrontCcw,
    IdConstantBytes,
    IdConstantUpdate,
    IdTextureSize,
    IdFullMipChain,
    IdResetInitParams,
};

struct Placement
{
    HWND window = nullptr;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    int page = -1;
};

class Application
{
public:
    ~Application()
    {
        if (font_) DeleteObject(font_);
    }

    bool Create(HWND mainWindow)
    {
        mainWindow_ = mainWindow;
        dpi_ = GetDpiForWindow(mainWindow_);
        font_ = CreateFontW(-MulDiv(9, static_cast<int>(dpi_), 72), 0, 0, 0,
                            FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        renderWindow_ = CreateWindowExW(
            0, kRenderClassName, nullptr, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
            0, 0, 1, 1, mainWindow_, nullptr, GetModuleHandleW(nullptr), this);
        if (!renderWindow_) return false;

        CreateControls();
        Layout();
        renderer_.AttachWindow(renderWindow_);
        ApplySettingsToControls();
        UpdateSettingsFromControls(false);
        AppendLog(L"渲染窗口已创建。D3D11 资源尚未初始化，请从步骤 1 开始。", true);
        UpdateAllUi();
        return true;
    }

    void Layout()
    {
        if (!mainWindow_ || !renderWindow_) return;
        RECT rect = {};
        GetClientRect(mainWindow_, &rect);
        const int clientWidth = rect.right - rect.left;
        const int clientHeight = rect.bottom - rect.top;
        const int desiredPanel = Scale(kPanelWidth);
        // Keep the control panel at its authored width. When the window becomes
        // narrow, shrink the preview first so fixed rows never overlap or clip.
        const int panelWidth = std::min(desiredPanel,
            std::max(1, clientWidth - Scale(160)));
        const int renderWidth = std::max(1, clientWidth - panelWidth);
        HDWP batch = BeginDeferWindowPos(static_cast<int>(placements_.size()) + 1);
        if (batch) {
            batch = DeferWindowPos(batch, renderWindow_, nullptr, 0, 0, renderWidth,
                                   std::max(1, clientHeight),
                                   SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
        for (const auto& p : placements_) {
            if (batch) {
                batch = DeferWindowPos(batch, p.window, nullptr,
                                       renderWidth + Scale(p.x), Scale(p.y),
                                       Scale(p.width), Scale(p.height),
                                       SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            }
        }
        if (batch) EndDeferWindowPos(batch);
        for (const auto& p : placements_)
            if (p.page >= 0 && p.page != activePage_) ShowWindow(p.window, SW_HIDE);
        for (const auto& p : placements_)
            if (p.page < 0 || p.page == activePage_) ShowWindow(p.window, SW_SHOWNA);
        RedrawWindow(mainWindow_, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        if (renderer_.State().deviceAndSwapChain) {
            renderer_.Resize(static_cast<UINT>(renderWidth),
                             static_cast<UINT>(std::max(1, clientHeight)));
        }
    }

    void OnCommand(WPARAM wParam)
    {
        const int id = LOWORD(wParam);
        const int notification = HIWORD(wParam);
        if (notification == BN_CLICKED) {
            if (id == IdPageFlow || id == IdPageSampler || id == IdPageMedia ||
                id == IdPageInitParams) {
                SetPage(id == IdPageFlow ? 0 : (id == IdPageSampler ? 1 :
                        (id == IdPageMedia ? 2 : 3)));
                return;
            }
            if (id >= IdStageDevice && id <= IdStageSampler) {
                const InitStep step = static_cast<InitStep>(id - IdStageDevice);
                selectedExplainStep_ = step;
                Report(renderer_.ExecuteInitStep(step, settings_, initSettings_));
                return;
            }
            switch (id) {
            case IdInitNext:
                selectedExplainStep_ = renderer_.NextInitStep();
                Report(renderer_.ExecuteNextInitStep(settings_, initSettings_));
                return;
            case IdInitAll: InitializeAllWithLog(); return;
            case IdReleaseAll:
                continuous_ = false;
                Button_SetCheck(continuousCheck_, BST_UNCHECKED);
                renderer_.ReleaseAll();
                selectedExplainStep_ = InitStep::DeviceAndSwapChain;
                Report(true);
                InvalidateRect(renderWindow_, nullptr, TRUE);
                return;
            case IdUpdateConstants: Report(renderer_.UpdateFrameData(settings_)); return;
            case IdClearRtv: Report(renderer_.ClearRenderTarget()); return;
            case IdBindPipeline: Report(renderer_.BindPipeline(settings_)); return;
            case IdDraw: Report(renderer_.IssueDraw()); return;
            case IdPresent: Report(renderer_.Present(settings_.vsync)); return;
            case IdSingleFrame: Report(renderer_.RenderFrame(settings_)); return;
            case IdResizeBuffers: ResizeFromWindow(); return;
            case IdContinuous:
                continuous_ = Button_GetCheck(continuousCheck_) == BST_CHECKED;
                if (continuous_ && !renderer_.IsReady()) {
                    continuous_ = false;
                    Button_SetCheck(continuousCheck_, BST_UNCHECKED);
                    AppendLog(L"连续渲染启动失败：请先完成全部初始化步骤。", false);
                } else {
                    AppendLog(continuous_ ? L"已启动连续单帧工作流。" : L"已暂停连续渲染。", true);
                }
                UpdateAllUi();
                return;
            case IdClearLog: SetWindowTextW(log_, L""); return;
            case IdResetParameters:
                settings_ = LabSettings{};
                ++settings_.samplerRevision;
                ApplySettingsToControls();
                UpdateSettingsFromControls(false);
                AppendLog(L"采样与 UV 参数已恢复默认值。", true);
                return;
            case IdChooseMp4: ChooseAndOpenMp4(); return;
            case IdPauseMedia:
                media_.TogglePause();
                AppendLog(media_.LastMessage(), media_.IsOpen());
                UpdateMediaUi();
                return;
            case IdStopMedia:
            case IdStopCamera:
                media_.Stop();
                renderer_.UseExternalFrame(false);
                AppendLog(media_.LastMessage(), true);
                UpdateMediaUi();
                return;
            case IdRefreshCameras: RefreshCameras(); return;
            case IdStartCamera: StartSelectedCamera(); return;
            case IdResetInitParams:
                initSettings_ = InitSettings{};
                selectedInitParameterId_ = IdDriverMode;
                ApplyInitSettingsToControls();
                ReadInitSettingsFromControls();
                InvalidateRect(renderWindow_, nullptr, TRUE);
                return;
            default: break;
            }
        }

        if (notification == CBN_SELCHANGE ||
            (notification == BN_CLICKED && id >= IdColoredMips)) {
            if (id >= IdDriverMode && id <= IdFullMipChain) {
                selectedInitParameterId_ = id;
                ReadInitSettingsFromControls();
                InvalidateRect(renderWindow_, nullptr, TRUE);
            } else {
                UpdateSettingsFromControls(false);
            }
        }

        if ((notification == CBN_SETFOCUS || notification == BN_SETFOCUS) &&
            id >= IdDriverMode && id <= IdFullMipChain) {
            selectedInitParameterId_ = id;
            UpdateInitParameterLocks();
            InvalidateRect(renderWindow_, nullptr, TRUE);
        }
    }

    void OnScroll() { UpdateSettingsFromControls(false); }

    void OnDpiChanged(UINT dpi, const RECT* suggested)
    {
        dpi_ = dpi;
        if (suggested) {
            SetWindowPos(mainWindow_, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        Layout();
    }

    void Idle()
    {
        if (media_.IsPlaying()) {
            VideoFrame frame;
            if (media_.Tick(frame)) {
                if (!renderer_.IsReady()) InitializeAllWithLog();
                if (renderer_.IsReady() && renderer_.UploadExternalFrame(
                        frame.bgra.data(), frame.width, frame.height, frame.stride)) {
                    renderer_.RenderFrame(settings_);
                }
            }
        }
        if (continuous_ && !IsIconic(mainWindow_)) {
            if (!renderer_.RenderFrame(settings_)) {
                continuous_ = false;
                Button_SetCheck(continuousCheck_, BST_UNCHECKED);
                AppendLog(renderer_.LastMessage(), false);
            }
            if (!settings_.vsync) Sleep(1);
        } else {
            Sleep(10);
        }
        const ULONGLONG now = GetTickCount64();
        if (now - lastUiUpdateMs_ >= 500) {
            UpdateAllUi();
            UpdateMediaUi();
            lastUiUpdateMs_ = now;
        }
    }

    bool RunSmokeTest()
    {
        if (!renderer_.InitializeAll(settings_, initSettings_)) return false;
        settings_.vsync = false;
        settings_.coloredMips = true;
        settings_.maxAnisotropy = 16;
        settings_.uvScaleX = 16.0f;
        settings_.uvScaleY = 1.0f;
        for (int filter = 0; filter < 4; ++filter) {
            settings_.filter = static_cast<FilterMode>(filter);
            for (int address = 0; address < 5; ++address) {
                settings_.addressU = static_cast<AddressMode>(address);
                settings_.addressV = static_cast<AddressMode>(address);
                ++settings_.samplerRevision;
                if (!renderer_.RenderFrame(settings_)) return false;
            }
        }
        renderer_.ReleaseAll();

        // Verify that the initialization controls drive real descriptor paths,
        // not only labels in the UI.
        InitSettings alternate = {};
        alternate.driver = DriverMode::Warp;
        alternate.debugLayer = false;
        alternate.bufferCount = 2;
        alternate.swapMode = SwapMode::FlipSequential;
        alternate.viewportPercent = 50;
        alternate.fillMode = FillMode::Wireframe;
        alternate.cullMode = CullMode::Back;
        alternate.frontCounterClockwise = true;
        alternate.constantBufferBytes = 64;
        alternate.constantUpdate = ConstantUpdateMode::DefaultUpdateSubresource;
        alternate.textureSize = 128;
        alternate.fullMipChain = false;
        if (!renderer_.InitializeAll(settings_, alternate)) return false;
        if (!renderer_.RenderFrame(settings_)) return false;
        renderer_.ReleaseAll();
        return true;
    }

    bool HasPresentedFrame() const noexcept
    {
        return renderer_.HasPresentedSurface();
    }

    void PaintRenderPlaceholder(HWND window, HDC dc) const
    {
        RECT rect = {};
        GetClientRect(window, &rect);
        HBRUSH background = CreateSolidBrush(RGB(16, 19, 30));
        FillRect(dc, &rect, background);
        DeleteObject(background);

        const RendererState state = renderer_.State();
        static constexpr std::array<const wchar_t*, 7> titles = {
            L"步骤 1　Device + Context + SwapChain",
            L"步骤 2　BackBuffer + RTV + Viewport",
            L"步骤 3　Shader + InputLayout + VertexBuffer + Rasterizer",
            L"步骤 4　ConstantBuffer",
            L"步骤 5　Texture2D + SRV + Mip chain",
            L"步骤 6　SamplerState",
            L"初始化资源已全部就绪"};
        const bool parameterMode = activePage_ == 3;
        const int stepIndex = std::clamp(static_cast<int>(selectedExplainStep_), 0, 6);
        const std::wstring title = parameterMode
            ? InitParameterTitle(selectedInitParameterId_)
            : std::wstring(titles[stepIndex]);
        const std::wstring detail = parameterMode
            ? BuildInitParameterExplanation(selectedInitParameterId_)
            : BuildStepExplanation(selectedExplainStep_, state);

        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(220, 225, 235));
        HFONT oldFont = static_cast<HFONT>(SelectObject(dc, font_));
        const bool compact = (rect.right - rect.left) < Scale(800);
        const int sideMargin = Scale(compact ? 28 : 72);
        RECT titleRect = rect;
        titleRect.left += sideMargin;
        titleRect.right -= sideMargin;
        titleRect.top = rect.top + Scale(compact ? 34 : 70);
        titleRect.bottom = titleRect.top + Scale(compact ? 64 : 42);
        DrawTextW(dc, title.c_str(), -1, &titleRect,
                  DT_CENTER | DT_VCENTER | (compact ? DT_WORDBREAK : DT_SINGLELINE));
        SetTextColor(dc, RGB(145, 155, 175));
        RECT detailRect = rect;
        detailRect.left += sideMargin;
        detailRect.right -= sideMargin;
        detailRect.top = titleRect.bottom + Scale(18);
        detailRect.bottom -= Scale(42);
        DrawTextW(dc, detail.c_str(), -1, &detailRect,
                  DT_LEFT | DT_TOP | DT_WORDBREAK | DT_EDITCONTROL);
        SelectObject(dc, oldFont);
    }

    static const wchar_t* InitParameterTitle(int id)
    {
        switch (id) {
        case IdDriverMode: return L"Driver：命令由 GPU 还是 CPU 执行";
        case IdDebugLayer: return L"Debug Layer：验证 API 使用是否正确";
        case IdBgraSupport: return L"BGRA Support：打开 BGRA 互操作能力";
        case IdBufferCount: return L"BufferCount：交换链缓冲数量";
        case IdSwapMode: return L"SwapEffect：后台缓冲如何提交到屏幕";
        case IdViewportPercent: return L"Viewport：NDC 映射到 RenderTarget 的区域";
        case IdFillMode: return L"FillMode：三角形内部如何栅格化";
        case IdCullMode: return L"CullMode：哪些朝向的三角形被丢弃";
        case IdFrontCcw: return L"FrontCCW：怎样判定三角形正面";
        case IdConstantBytes: return L"ConstantBuffer ByteWidth：GPU 常量分配大小";
        case IdConstantUpdate: return L"ConstantBuffer 更新方式：CPU 如何交数据";
        case IdTextureSize: return L"Texture Size：源纹理分辨率与显存占用";
        case IdFullMipChain: return L"Mip Chain：缩小时使用哪一级纹理";
        default: return L"初始化参数：从控件追踪到实际画面";
        }
    }

    std::wstring BuildInitParameterExplanation(int id) const
    {
        wchar_t text[4096] = {};
        switch (id) {
        case IdDriverMode:
            swprintf_s(text,
                L"当前值：%s\n\n"
                L"控件 → API：D3D11CreateDeviceAndSwapChain 的 DriverType=%s\n"
                L"作用位置：Device 创建阶段；之后所有资源与命令都由该实现处理。\n\n"
                L"实际作用：HARDWARE 使用显卡驱动和 GPU；WARP 使用微软的 CPU 软件光栅器。"
                L"二者遵守同一 D3D11 语义，所以静态画面通常相同，性能和可用 Feature Level 才是主要差异。\n\n"
                L"这样验证：释放资源 → 选 HARDWARE → 连续渲染并记下 FPS；再用 WARP 重复。"
                L"不要用“颜色是否变化”判断它是否生效。",
                initSettings_.driver == DriverMode::Hardware ? L"HARDWARE（GPU）" : L"WARP（CPU）",
                initSettings_.driver == DriverMode::Hardware ? L"D3D_DRIVER_TYPE_HARDWARE" : L"D3D_DRIVER_TYPE_WARP");
            break;
        case IdDebugLayer:
            swprintf_s(text,
                L"当前值：%s\n\n"
                L"控件 → API：CreateDeviceFlags %s D3D11_CREATE_DEVICE_DEBUG\n"
                L"作用位置：D3D11 Runtime 验证层，不进入 Shader，也不改变像素颜色。\n\n"
                L"实际作用：检查无效绑定、资源仍被占用、参数越界等 API 误用，并把消息写到"
                L"Visual Studio Output/调试器。开启后有少量验证开销；系统缺少 Debug Layer 时本项目会回退创建。\n\n"
                L"这样验证：从 Visual Studio 启动 Debug 版本，比较 ON/OFF 时的调试输出。"
                L"画面相同是正常现象。",
                initSettings_.debugLayer ? L"ON" : L"OFF",
                initSettings_.debugLayer ? L"包含" : L"不包含");
            break;
        case IdBgraSupport:
            swprintf_s(text,
                L"当前值：%s\n\n"
                L"控件 → API：CreateDeviceFlags %s D3D11_CREATE_DEVICE_BGRA_SUPPORT\n"
                L"作用位置：Device 能力标志；允许 BGRA 资源用于 Direct2D/DirectWrite 等互操作。\n\n"
                L"实际作用：本项目的 SwapChain 和媒体纹理使用 B8G8R8A8_UNORM，但单纯 D3D11 采样"
                L"并不会因为关闭该标志立刻交换红蓝通道。它解决的是跨 API 兼容能力，不是色彩开关。\n\n"
                L"这样验证：当前纯 D3D11 画面应基本相同；未来加入 Direct2D Overlay 时再对比互操作创建结果。",
                initSettings_.bgraSupport ? L"ON" : L"OFF",
                initSettings_.bgraSupport ? L"包含" : L"不包含");
            break;
        case IdBufferCount:
            swprintf_s(text,
                L"当前值：%u\n\n"
                L"控件 → 描述符：DXGI_SWAP_CHAIN_DESC.BufferCount=%u\n"
                L"作用位置：SwapChain 的后台缓冲队列；每个 BGRA8 缓冲约占 Width×Height×4 字节。\n\n"
                L"实际作用：更多缓冲可让 CPU/GPU/显示器更好地流水并行，但会增加显存，也可能增加"
                L"排队延迟。它不改变 Shader 计算和纹理清晰度，静止截图通常完全相同。"
                L"FLIP_SEQUENTIAL 至少需要 2 个缓冲，本界面会自动修正。\n\n"
                L"这样验证：分别选择 1/2/3，连续渲染并观察 Present/FPS；更专业的延迟差异需用 PIX 测量。",
                initSettings_.bufferCount, initSettings_.bufferCount);
            break;
        case IdSwapMode:
            swprintf_s(text,
                L"当前值：%s\n\n"
                L"控件 → 描述符：DXGI_SWAP_CHAIN_DESC.SwapEffect=%s\n"
                L"作用位置：Present 阶段，决定桌面合成器如何接收后台缓冲。\n\n"
                L"实际作用：DISCARD 是传统 bitblt 模型，Present 后不保证后台内容；FLIP_SEQUENTIAL"
                L"按顺序翻转缓冲，更接近现代合成路径且要求 BufferCount≥2。二者不会改变 Pixel Shader 输出。\n\n"
                L"这样验证：释放资源后切换模式，重新初始化并连续 Present；观察日志和流畅度，"
                L"不要期待棋盘颜色变化。",
                initSettings_.swapMode == SwapMode::Discard ? L"DISCARD" : L"FLIP_SEQUENTIAL",
                initSettings_.swapMode == SwapMode::Discard ? L"DXGI_SWAP_EFFECT_DISCARD" : L"DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL");
            break;
        case IdViewportPercent:
            swprintf_s(text,
                L"当前值：%u%%\n\n"
                L"控件 → 描述符：D3D11_VIEWPORT.Width/Height=%u%%，TopLeftX/Y 负责居中\n"
                L"作用位置：Rasterizer；把顶点着色器输出的 NDC(-1..1) 映射到 RenderTarget 像素区域。\n\n"
                L"实际画面：100%% 填满窗口；75/50/25%% 时，纹理四边形只画在中央区域。"
                L"RTV 仍是全窗口大小，Clear 仍清除整张后台缓冲，所以四周保留清屏色。\n\n"
                L"这样验证：初始化后执行一帧；依次用 100%% 与 25%% 重建 RTV/Viewport，对比有效绘制区域。",
                initSettings_.viewportPercent, initSettings_.viewportPercent);
            break;
        case IdFillMode:
            swprintf_s(text,
                L"当前值：%s\n\n"
                L"控件 → 描述符：D3D11_RASTERIZER_DESC.FillMode=%s\n"
                L"作用位置：Rasterizer，在顶点组装成两个三角形之后、Pixel Shader 之前。\n\n"
                L"实际画面：SOLID 为三角形覆盖的每个像素执行 Pixel Shader；WIREFRAME 只栅格化边，"
                L"全屏四边形会显出外框和内部对角线，内部纹理大面积消失。\n\n"
                L"这样验证：选 WIREFRAME → 创建 Pipeline → 自动执行一帧。这个参数会直接改变画面。",
                initSettings_.fillMode == FillMode::Solid ? L"SOLID" : L"WIREFRAME",
                initSettings_.fillMode == FillMode::Solid ? L"D3D11_FILL_SOLID" : L"D3D11_FILL_WIREFRAME");
            break;
        case IdCullMode:
            swprintf_s(text,
                L"当前值：%s\n\n"
                L"控件 → 描述符：D3D11_RASTERIZER_DESC.CullMode=%s\n"
                L"作用位置：Rasterizer；在填充前丢弃正面或背面三角形。\n\n"
                L"实际画面：NONE 两面都画；BACK/FRONT 会与 FrontCounterClockwise 联合作用。"
                L"当前全屏四边形只有一个朝向，剔除到该朝向时整张纹理会消失，只剩清屏色。\n\n"
                L"这样验证：固定 Cull=BACK，分别切换 FrontCCW=FALSE/TRUE 并重建 Pipeline，"
                L"观察四边形在“显示/消失”之间切换。",
                initSettings_.cullMode == CullMode::None ? L"NONE" :
                    (initSettings_.cullMode == CullMode::Back ? L"BACK" : L"FRONT"),
                initSettings_.cullMode == CullMode::None ? L"D3D11_CULL_NONE" :
                    (initSettings_.cullMode == CullMode::Back ? L"D3D11_CULL_BACK" : L"D3D11_CULL_FRONT"));
            break;
        case IdFrontCcw:
            swprintf_s(text,
                L"当前值：%s\n\n"
                L"控件 → 描述符：D3D11_RASTERIZER_DESC.FrontCounterClockwise=%s\n"
                L"作用位置：Rasterizer 的正反面判定；它本身不剔除任何三角形。\n\n"
                L"实际画面：Cull=NONE 时切换它通常没有可见变化；Cull=BACK 或 FRONT 时，"
                L"它会翻转“哪一面被认为是正面”，因此可能让整个四边形出现或消失。\n\n"
                L"这样验证：先用 Cull=NONE 对比（画面不变），再用 Cull=BACK 对比（画面翻转）。"
                L"这能直观看出参数之间存在组合关系。",
                initSettings_.frontCounterClockwise ? L"TRUE（逆时针为正面）" : L"FALSE（顺时针为正面）",
                initSettings_.frontCounterClockwise ? L"TRUE" : L"FALSE");
            break;
        case IdConstantBytes:
            swprintf_s(text,
                L"当前值：%u bytes\n\n"
                L"控件 → 描述符：D3D11_BUFFER_DESC.ByteWidth=%u，BindFlags=CONSTANT_BUFFER\n"
                L"作用位置：GPU 常量缓冲分配；ByteWidth 必须是 16 的倍数。\n\n"
                L"实际画面：当前 HLSL 只读取前 16 字节（float2 uvScale + float2 uvOffset），"
                L"所以选择 16/32/64 不会改变画面；多出的字节只是未被 Shader 使用的容量。\n\n"
                L"这样验证：三种大小分别创建并改变 UV；结果相同。这个实验说明“分配大小”"
                L"与“Shader 实际读取布局”不是一回事。",
                initSettings_.constantBufferBytes, initSettings_.constantBufferBytes);
            break;
        case IdConstantUpdate:
            swprintf_s(text,
                L"当前值：%s\n\n"
                L"控件 → 创建/更新：%s\n"
                L"作用位置：每帧 Update CB，决定 CPU 如何把 16 字节 UV 常量交给 GPU。\n\n"
                L"实际作用：DYNAMIC+Map(WRITE_DISCARD) 获取一块可写的新区域，适合频繁更新；"
                L"DEFAULT+UpdateSubresource 由 Runtime 安排复制。数据相同时 Shader 输出应完全一致，"
                L"差异在 CPU/GPU 同步和性能路径。\n\n"
                L"这样验证：在工作流页单步执行 Update CB，查看操作日志中的 Map/Unmap 或"
                L"UpdateSubresource，再执行一帧确认画面相同。",
                initSettings_.constantUpdate == ConstantUpdateMode::DynamicMap ?
                    L"DYNAMIC + Map(WRITE_DISCARD)" : L"DEFAULT + UpdateSubresource",
                initSettings_.constantUpdate == ConstantUpdateMode::DynamicMap ?
                    L"Usage=DYNAMIC, CPUAccess=WRITE；Map→memcpy→Unmap" :
                    L"Usage=DEFAULT, CPUAccess=0；UpdateSubresource");
            break;
        case IdTextureSize:
            swprintf_s(text,
                L"当前值：%u×%u\n\n"
                L"控件 → 描述符：D3D11_TEXTURE2D_DESC.Width/Height=%u，Format=B8G8R8A8_UNORM\n"
                L"作用位置：Texture2D 创建与 SRV 采样；本项目同时创建普通和“彩色 Mip”两套纹理。\n\n"
                L"实际画面：Mip0 棋盘格每格固定约 16 texels，所以尺寸越大，完整 UV 0..1 内"
                L"包含的格子越多；基础显存约为 Width×Height×4×2，完整 Mip 链再增加约 1/3。\n\n"
                L"这样验证：用 128 与 1024 分别初始化，保持 UV Scale=1，对比棋盘密度；"
                L"再放大 UV Scale 观察缩小采样。",
                initSettings_.textureSize, initSettings_.textureSize,
                initSettings_.textureSize);
            break;
        case IdFullMipChain:
            swprintf_s(text,
                L"当前值：%s\n\n"
                L"控件 → 描述符：Texture2D.MipLevels=%s；SRV 暴露相同级数\n"
                L"作用位置：Texture 创建和 Pixel Shader 采样时的 LOD 选择。\n\n"
                L"实际画面：完整链允许纹理缩小时采样更低分辨率级别，减少闪烁和锯齿；仅 Mip0"
                L"始终从最高分辨率取样，更容易产生远处混叠。是否看得出差异还取决于 Filter 和 UV 缩放。\n\n"
                L"这样验证：进入采样器页勾选“彩色 Mip”，设置 UV Scale=16、TRILINEAR；"
                L"完整链会出现低级 Mip 颜色，仅 Mip0 不会。",
                initSettings_.fullMipChain ? L"完整 Mip 链" : L"仅 Mip0",
                initSettings_.fullMipChain ? L"floor(log2(size))+1" : L"1");
            break;
        default:
            swprintf_s(text,
                L"在右侧选择任一初始化参数。\n\n界面会显示：\n"
                L"1. 它写入哪个 D3D11/DXGI 字段\n2. 影响 GPU 管线的哪个阶段\n"
                L"3. 当前值会产生什么实际现象\n4. 如何在本项目中做 A/B 实验\n\n"
                L"注意：部分参数改变画面，部分参数只改变兼容性、同步或性能路径。两者都是真实作用。" );
            break;
        }
        return text;
    }

    std::wstring BuildInitParameterSummary(int id) const
    {
        wchar_t text[1024] = {};
        switch (id) {
        case IdDriverMode:
            swprintf_s(text,
                L"当前：%s → D3D11CreateDeviceAndSwapChain.DriverType\n"
                L"作用：HARDWARE 由 GPU 执行；WARP 由 CPU 软件光栅器执行。\n"
                L"画面：通常相同；主要差异是 FPS、CPU 占用和 FeatureLevel。\n"
                L"验证：两种模式分别连续渲染，对比 FPS；需先释放资源。",
                initSettings_.driver == DriverMode::Hardware ? L"HARDWARE" : L"WARP");
            break;
        case IdDebugLayer:
            swprintf_s(text,
                L"当前：Debug Layer=%s → CreateDeviceFlags\n"
                L"作用：验证无效绑定、资源占用和参数错误，消息写入 VS Output。\n"
                L"画面：不改变像素；ON 有少量验证开销。\n"
                L"验证：从 Visual Studio 启动，对比 ON/OFF 调试输出。",
                initSettings_.debugLayer ? L"ON" : L"OFF");
            break;
        case IdBgraSupport:
            swprintf_s(text,
                L"当前：BGRA=%s → D3D11_CREATE_DEVICE_BGRA_SUPPORT\n"
                L"作用：允许 BGRA 资源参与 Direct2D/DirectWrite 等跨 API 互操作。\n"
                L"画面：当前纯 D3D11 路径通常相同，不是红蓝通道开关。\n"
                L"验证：未来加入 Direct2D Overlay 时对比互操作创建结果。",
                initSettings_.bgraSupport ? L"ON" : L"OFF");
            break;
        case IdBufferCount:
            swprintf_s(text,
                L"当前：%u → SwapChainDesc.BufferCount\n"
                L"作用：改变后台缓冲队列；更多缓冲增加流水空间和显存占用。\n"
                L"画面：静止截图相同；可能影响流畅度与排队延迟。\n"
                L"验证：1/2/3 分别连续 Present；Flip 模式至少为 2。",
                initSettings_.bufferCount);
            break;
        case IdSwapMode:
            swprintf_s(text,
                L"当前：%s → SwapChainDesc.SwapEffect\n"
                L"作用：决定 Present 使用传统 DISCARD 还是顺序 Flip 提交。\n"
                L"画面：Shader 输出相同；差异在桌面合成与缓冲调度路径。\n"
                L"验证：切换后重建 SwapChain，对比日志、流畅度和 Present。",
                initSettings_.swapMode == SwapMode::Discard ? L"DISCARD" : L"FLIP_SEQUENTIAL");
            break;
        case IdViewportPercent:
            swprintf_s(text,
                L"当前：%u%% → D3D11_VIEWPORT Width/Height/TopLeft\n"
                L"作用：把 NDC(-1..1) 映射到居中的 RenderTarget 子区域。\n"
                L"画面：%u%% 时纹理只占中央对应比例，四周保持清屏色。\n"
                L"验证：用 100%% 与 %u%% 各执行一帧直接对比。",
                initSettings_.viewportPercent, initSettings_.viewportPercent,
                initSettings_.viewportPercent);
            break;
        case IdFillMode:
            swprintf_s(text,
                L"当前：%s → RasterizerDesc.FillMode\n"
                L"作用：SOLID 填满三角形；WIREFRAME 只栅格化边。\n"
                L"画面：线框模式显示四边形外框和内部对角线，内部纹理消失。\n"
                L"验证：选 WIREFRAME，重建 Pipeline 后执行一帧。",
                initSettings_.fillMode == FillMode::Solid ? L"SOLID" : L"WIREFRAME");
            break;
        case IdCullMode:
            swprintf_s(text,
                L"当前：%s → RasterizerDesc.CullMode\n"
                L"作用：在 Pixel Shader 前丢弃正面或背面三角形。\n"
                L"画面：与 FrontCCW 联动，当前四边形可能整张显示或消失。\n"
                L"验证：固定 BACK，切换 FrontCCW 并重建 Pipeline。",
                initSettings_.cullMode == CullMode::None ? L"NONE" :
                    (initSettings_.cullMode == CullMode::Back ? L"BACK" : L"FRONT"));
            break;
        case IdFrontCcw:
            swprintf_s(text,
                L"当前：FrontCCW=%s → RasterizerDesc.FrontCounterClockwise\n"
                L"作用：只定义哪个绕序算正面，本身不删除三角形。\n"
                L"画面：Cull=NONE 时不变；Cull=BACK/FRONT 时可能显示或消失。\n"
                L"验证：先用 NONE 对比，再用 BACK 对比组合效果。",
                initSettings_.frontCounterClockwise ? L"TRUE" : L"FALSE");
            break;
        case IdConstantBytes:
            swprintf_s(text,
                L"当前：%u bytes → BufferDesc.ByteWidth\n"
                L"作用：分配常量缓冲容量，必须是 16 字节的倍数。\n"
                L"画面：本 Shader 只读前 16B，选 16/32/64 结果相同。\n"
                L"验证：三种大小分别改变 UV；理解“分配”不等于“读取”。",
                initSettings_.constantBufferBytes);
            break;
        case IdConstantUpdate:
            swprintf_s(text,
                L"当前：%s\n"
                L"作用：选择 Map(WRITE_DISCARD) 或 UpdateSubresource 的 CPU→GPU 路径。\n"
                L"画面：数据相同时完全一致；差异在同步、Usage 和性能。\n"
                L"验证：工作流单步 Update CB，直接查看操作日志。",
                initSettings_.constantUpdate == ConstantUpdateMode::DynamicMap ?
                    L"DYNAMIC + Map" : L"DEFAULT + UpdateSubresource");
            break;
        case IdTextureSize:
            swprintf_s(text,
                L"当前：%u×%u → Texture2DDesc.Width/Height\n"
                L"作用：改变源纹理分辨率、棋盘密度、Mip 数量和显存。\n"
                L"画面：尺寸越大，UV 0..1 内棋盘格越密。\n"
                L"验证：128 与 1024 分别初始化，保持 UV Scale=1 对比。",
                initSettings_.textureSize, initSettings_.textureSize);
            break;
        case IdFullMipChain:
            swprintf_s(text,
                L"当前：%s → Texture2DDesc.MipLevels\n"
                L"作用：允许缩小时选择低分辨率级别，减少混叠和闪烁。\n"
                L"画面：需配合缩小采样才明显，不是所有视角都会变化。\n"
                L"验证：彩色 Mip + UV Scale=16 + TRILINEAR，对比仅 Mip0。",
                initSettings_.fullMipChain ? L"完整链" : L"仅 Mip0");
            break;
        default:
            return L"请选择一个参数查看：控件值 → API 字段 → GPU 阶段 → 画面/性能作用 → 验证实验。";
        }
        return text;
    }

    std::wstring BuildStepExplanation(InitStep step, const RendererState& state) const
    {
        wchar_t text[4096] = {};
        const wchar_t* result = StepCompleted(step, state) ? L"● 已创建" : L"○ 等待执行";
        switch (step) {
        case InitStep::DeviceAndSwapChain:
            swprintf_s(text,
                L"%s\n\n依赖：Win32 HWND\n\n代码做了什么：\n"
                L"1. 填写 DXGI_SWAP_CHAIN_DESC：BufferCount=%u，Format=B8G8R8A8_UNORM\n"
                L"2. SwapEffect=%s，Windowed=TRUE，OutputWindow=渲染子窗口\n"
                L"3. 组合 CreateDeviceFlags：Debug=%s，BGRA=%s\n"
                L"4. 调用 D3D11CreateDeviceAndSwapChain（Driver=%s）\n"
                L"5. 返回 ID3D11Device、ID3D11DeviceContext、IDXGISwapChain\n\n"
                L"面试要点：Device 创建资源；Context 设置状态/提交命令；SwapChain 管理前后缓冲和 Present。",
                result, initSettings_.bufferCount,
                initSettings_.swapMode == SwapMode::Discard ? L"DISCARD" : L"FLIP_SEQUENTIAL",
                initSettings_.debugLayer ? L"ON" : L"OFF",
                initSettings_.bgraSupport ? L"ON" : L"OFF",
                initSettings_.driver == DriverMode::Hardware ? L"HARDWARE" : L"WARP");
            break;
        case InitStep::RenderTarget:
            swprintf_s(text,
                L"%s\n\n依赖：Device + Context + SwapChain\n\n代码做了什么：\n"
                L"1. swapChain->GetBuffer(0) 取得 BackBuffer Texture2D\n"
                L"2. device->CreateRenderTargetView 创建 RTV\n"
                L"3. context->OMSetRenderTargets 绑定到 Output-Merger\n"
                L"4. RSSetViewports 设置居中 Viewport，覆盖比例=%u%%\n\n"
                L"可观察：覆盖比例小于 100%% 时，渲染结果只出现在中间区域。",
                result, initSettings_.viewportPercent);
            break;
        case InitStep::Pipeline:
            swprintf_s(text,
                L"%s\n\n依赖：Device\n\n代码做了什么：\n"
                L"1. 创建 6 个顶点的 immutable VertexBuffer\n"
                L"2. D3DCompileFromFile 编译 VSMain(vs_5_0) 和 PSMain(ps_5_0)\n"
                L"3. 创建 VertexShader、PixelShader 和 InputLayout\n"
                L"4. 创建 RasterizerState：Fill=%s，Cull=%s，FrontCCW=%s\n\n"
                L"面试要点：InputLayout 必须与 VS 输入签名匹配；线框模式可直观验证栅格化结果。",
                result, initSettings_.fillMode == FillMode::Solid ? L"SOLID" : L"WIREFRAME",
                initSettings_.cullMode == CullMode::None ? L"NONE" :
                    (initSettings_.cullMode == CullMode::Back ? L"BACK" : L"FRONT"),
                initSettings_.frontCounterClockwise ? L"TRUE" : L"FALSE");
            break;
        case InitStep::ConstantBuffer:
            swprintf_s(text,
                L"%s\n\n依赖：Device\n\n代码做了什么：\n"
                L"1. ByteWidth=%u（必须是 16 的倍数）\n"
                L"2. BindFlags=D3D11_BIND_CONSTANT_BUFFER\n"
                L"3. 更新策略=%s\n"
                L"4. 前 16 字节对应 float2 uvScale + float2 uvOffset\n\n"
                L"面试要点：cbuffer 以 16 字节寄存器打包；动态频繁更新通常用 WRITE_DISCARD。",
                result, initSettings_.constantBufferBytes,
                initSettings_.constantUpdate == ConstantUpdateMode::DynamicMap ?
                    L"DYNAMIC + Map(WRITE_DISCARD)" : L"DEFAULT + UpdateSubresource");
            break;
        case InitStep::Textures:
            swprintf_s(text,
                L"%s\n\n依赖：Device\n\n代码做了什么：\n"
                L"1. CPU 生成 %u×%u BGRA 棋盘图\n"
                L"2. MipLevels=%s，为每级准备 D3D11_SUBRESOURCE_DATA\n"
                L"3. CreateTexture2D：Usage=IMMUTABLE，Bind=SHADER_RESOURCE\n"
                L"4. CreateShaderResourceView，之后绑定到 PS t0\n\n"
                L"可观察：完整 Mip 链与仅 Mip0 对纹理缩小采样质量的影响。",
                result, initSettings_.textureSize, initSettings_.textureSize,
                initSettings_.fullMipChain ? L"完整链" : L"1（仅 Mip0）");
            break;
        case InitStep::Sampler:
            swprintf_s(text,
                L"%s\n\n依赖：Device；参数来自“③ 采样器与 UV”\n\n代码做了什么：\n"
                L"1. 填写 D3D11_SAMPLER_DESC\n2. 设置 Filter、AddressU/V/W、BorderColor\n"
                L"3. 设置 MipLODBias、MinLOD、MaxLOD、MaxAnisotropy\n"
                L"4. device->CreateSamplerState，Bind 阶段通过 PSSetSamplers(s0) 绑定\n\n"
                L"面试要点：Sampler 是独立状态对象，同一 SRV 可配合不同 Sampler 产生不同效果。",
                result);
            break;
        default:
            swprintf_s(text,
                L"● 初始化完成\n\n当前已具备：Device / Context / SwapChain / RTV / Viewport /\n"
                L"Shader / InputLayout / VertexBuffer / Rasterizer / ConstantBuffer /\n"
                L"Texture2D / SRV / Mip chain / SamplerState\n\n"
                L"下一步：Update CB → Clear RTV → Bind Pipeline → Draw → Present。");
            break;
        }
        return text;
    }

    static bool StepCompleted(InitStep step, const RendererState& state)
    {
        switch (step) {
        case InitStep::DeviceAndSwapChain: return state.deviceAndSwapChain;
        case InitStep::RenderTarget: return state.renderTarget;
        case InitStep::Pipeline: return state.pipeline;
        case InitStep::ConstantBuffer: return state.constantBuffer;
        case InitStep::Textures: return state.textures;
        case InitStep::Sampler: return state.sampler;
        default: return state.deviceAndSwapChain && state.renderTarget && state.pipeline &&
                        state.constantBuffer && state.textures && state.sampler;
        }
    }

private:
    int Scale(int value) const noexcept
    {
        return MulDiv(value, static_cast<int>(dpi_), 96);
    }

    static void SetTextIfChanged(HWND window, const wchar_t* text)
    {
        if (!window) return;
        const int length = GetWindowTextLengthW(window);
        std::wstring current(static_cast<size_t>(length) + 1, L'\0');
        if (length > 0) GetWindowTextW(window, current.data(), length + 1);
        current.resize(static_cast<size_t>(length));
        if (current != text) SetWindowTextW(window, text);
    }

    static void SetEnabledIfChanged(HWND window, bool enabled)
    {
        if (window && (IsWindowEnabled(window) != FALSE) != enabled)
            EnableWindow(window, enabled ? TRUE : FALSE);
    }

    void RefreshInitParameterExplanation()
    {
        if (!initParamStatus_) return;
        const std::wstring summary = BuildInitParameterSummary(selectedInitParameterId_);
        SetTextIfChanged(initParamStatus_, summary.c_str());
    }

    HWND AddControl(const wchar_t* className, const wchar_t* text, DWORD style,
                    int id, int x, int y, int width, int height, int page = -1,
                    DWORD extendedStyle = 0)
    {
        HWND control = CreateWindowExW(
            extendedStyle, className, text, WS_CHILD | WS_VISIBLE | style,
            0, 0, width, height, mainWindow_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        if (control) {
            SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
            placements_.push_back({control, x, y, width, height, page});
        }
        return control;
    }

    HWND AddLabel(const wchar_t* text, int x, int y, int width, int height,
                  int page)
    {
        return AddControl(L"STATIC", text, SS_LEFT, 0, x, y, width, height, page);
    }

    HWND AddCombo(int id, int x, int y, int width, int page,
                  std::initializer_list<const wchar_t*> values)
    {
        HWND combo = AddControl(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL,
                                id, x, y, width, 300, page, WS_EX_CLIENTEDGE);
        for (const wchar_t* value : values)
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(value));
        return combo;
    }

    HWND AddSlider(int id, int y, int minimum, int maximum)
    {
        HWND slider = AddControl(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP,
                                 id, 164, y - 4, 198, 28, 1);
        SendMessageW(slider, TBM_SETRANGE, TRUE, MAKELONG(minimum, maximum));
        return slider;
    }

    void AddParameterRow(const wchar_t* label, int y, HWND& slider, HWND& value,
                         int id, int minimum, int maximum, const wchar_t* initial)
    {
        AddLabel(label, 16, y, 148, 22, 1);
        slider = AddSlider(id, y, minimum, maximum);
        value = AddLabel(initial, 370, y, 70, 22, 1);
    }

    void CreateControls()
    {
        pageFlow_ = AddControl(L"BUTTON", L"① 工作流",
                               BS_PUSHBUTTON | WS_TABSTOP, IdPageFlow, 8, 8, 144, 32);
        pageInitParams_ = AddControl(L"BUTTON", L"② 初始化参数",
                                     BS_PUSHBUTTON | WS_TABSTOP, IdPageInitParams, 158, 8, 144, 32);
        pageSampler_ = AddControl(L"BUTTON", L"③ 采样器与 UV",
                                  BS_PUSHBUTTON | WS_TABSTOP, IdPageSampler, 308, 8, 144, 32);
        pageMedia_ = AddControl(L"BUTTON", L"④ MP4 与摄像头",
                                BS_PUSHBUTTON | WS_TABSTOP, IdPageMedia, 458, 8, 154, 32);

        AddLabel(L"D3D11 初始化资源——按依赖顺序单步执行", 16, 50, 468, 24, 0);
        static constexpr std::array<const wchar_t*, 6> stageNames = {
            L"1. Device + Context + SwapChain",
            L"2. BackBuffer + RTV + Viewport",
            L"3. Shader + InputLayout + VertexBuffer + RS",
            L"4. ConstantBuffer (16/32/64 B)",
            L"5. Texture2D + SRV + Mips",
            L"6. Create / Rebuild SamplerState",
        };
        for (int i = 0; i < 6; ++i) {
            const int y = 78 + i * 34;
            stageButtons_[i] = AddControl(L"BUTTON", stageNames[i], BS_PUSHBUTTON | WS_TABSTOP,
                                           IdStageDevice + i, 16, y, 326, 28, 0);
            stageStates_[i] = AddLabel(L"○ 未创建", 350, y + 4, 134, 22, 0);
        }

        initNext_ = AddControl(L"BUTTON", L"执行下一步", BS_PUSHBUTTON | WS_TABSTOP,
                               IdInitNext, 16, 292, 148, 30, 0);
        initAll_ = AddControl(L"BUTTON", L"自动完成初始化", BS_PUSHBUTTON | WS_TABSTOP,
                              IdInitAll, 172, 292, 156, 30, 0);
        releaseAll_ = AddControl(L"BUTTON", L"释放全部资源", BS_PUSHBUTTON | WS_TABSTOP,
                                 IdReleaseAll, 336, 292, 148, 30, 0);

        AddLabel(L"单帧渲染工作流——可逐步观察画面提交时机", 16, 334, 468, 24, 0);
        updateConstants_ = AddControl(L"BUTTON", L"1. Update CB", BS_PUSHBUTTON | WS_TABSTOP,
                                      IdUpdateConstants, 16, 362, 148, 30, 0);
        clearRtv_ = AddControl(L"BUTTON", L"2. Clear RTV", BS_PUSHBUTTON | WS_TABSTOP,
                               IdClearRtv, 172, 362, 148, 30, 0);
        bindPipeline_ = AddControl(L"BUTTON", L"3. Bind Pipeline", BS_PUSHBUTTON | WS_TABSTOP,
                                   IdBindPipeline, 328, 362, 156, 30, 0);
        draw_ = AddControl(L"BUTTON", L"4. Draw(6,0)", BS_PUSHBUTTON | WS_TABSTOP,
                           IdDraw, 16, 400, 148, 30, 0);
        present_ = AddControl(L"BUTTON", L"5. Present", BS_PUSHBUTTON | WS_TABSTOP,
                              IdPresent, 172, 400, 148, 30, 0);
        singleFrame_ = AddControl(L"BUTTON", L"自动执行一帧", BS_PUSHBUTTON | WS_TABSTOP,
                                  IdSingleFrame, 328, 400, 156, 30, 0);
        resizeBuffers_ = AddControl(L"BUTTON", L"ResizeBuffers + RTV", BS_PUSHBUTTON | WS_TABSTOP,
                                    IdResizeBuffers, 16, 438, 226, 30, 0);
        continuousCheck_ = AddControl(L"BUTTON", L"连续执行单帧工作流", BS_AUTOCHECKBOX | WS_TABSTOP,
                                      IdContinuous, 252, 441, 232, 26, 0);
        flowStatus_ = AddLabel(L"", 16, 478, 468, 82, 0);
        AddLabel(L"操作日志（成功/失败、API 阶段与依赖原因）", 16, 570, 360, 22, 0);
        AddControl(L"BUTTON", L"清空日志", BS_PUSHBUTTON | WS_TABSTOP,
                   IdClearLog, 390, 566, 94, 28, 0);
        log_ = AddControl(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY |
                          WS_VSCROLL | WS_BORDER, 0, 16, 598, 468, 268, 0, WS_EX_CLIENTEDGE);

        AddLabel(L"采样器与 Shader 常量参数", 16, 52, 468, 24, 1);
        AddLabel(L"Filter", 16, 92, 140, 22, 1);
        filter_ = AddCombo(IdFilter, 164, 88, 320, 1,
                           {L"POINT（最近邻）", L"BILINEAR（层内线性）",
                            L"TRILINEAR（Mip 间线性）", L"ANISOTROPIC（各向异性）"});
        AddLabel(L"Address U", 16, 128, 140, 22, 1);
        addressU_ = AddCombo(IdAddressU, 164, 124, 320, 1,
                             {L"WRAP", L"MIRROR", L"CLAMP", L"BORDER", L"MIRROR_ONCE"});
        AddLabel(L"Address V", 16, 164, 140, 22, 1);
        addressV_ = AddCombo(IdAddressV, 164, 160, 320, 1,
                             {L"WRAP", L"MIRROR", L"CLAMP", L"BORDER", L"MIRROR_ONCE"});
        AddLabel(L"Address W", 16, 200, 140, 22, 1);
        addressW_ = AddCombo(IdAddressW, 164, 196, 320, 1,
                             {L"WRAP", L"MIRROR", L"CLAMP", L"BORDER", L"MIRROR_ONCE"});
        AddLabel(L"BorderColor", 16, 236, 140, 22, 1);
        borderColor_ = AddCombo(IdBorderColor, 164, 232, 320, 1,
                                {L"黑色", L"白色", L"洋红", L"青色"});

        AddParameterRow(L"MipLODBias", 276, mipBias_, mipBiasValue_, IdMipBias, -16, 16, L"0.00");
        AddParameterRow(L"MaxAnisotropy", 312, anisotropy_, anisotropyValue_, IdAnisotropy, 1, 16, L"8");
        AddParameterRow(L"MinLOD", 348, minLod_, minLodValue_, IdMinLod, 0, 9, L"0");
        AddParameterRow(L"MaxLOD", 384, maxLod_, maxLodValue_, IdMaxLod, 0, 9, L"9");
        AddParameterRow(L"UV Scale X", 420, uvScaleX_, uvScaleXValue_, IdUvScaleX, 1, 64, L"3.00");
        AddParameterRow(L"UV Scale Y", 456, uvScaleY_, uvScaleYValue_, IdUvScaleY, 1, 64, L"3.00");
        AddParameterRow(L"UV Offset X", 492, uvOffsetX_, uvOffsetXValue_, IdUvOffsetX, -100, 100, L"0.00");
        AddParameterRow(L"UV Offset Y", 528, uvOffsetY_, uvOffsetYValue_, IdUvOffsetY, -100, 100, L"0.00");
        coloredMips_ = AddControl(L"BUTTON", L"彩色 Mip 可视化", BS_AUTOCHECKBOX | WS_TABSTOP,
                                  IdColoredMips, 16, 566, 210, 24, 1);
        vsync_ = AddControl(L"BUTTON", L"VSync（Present(1,0)）", BS_AUTOCHECKBOX | WS_TABSTOP,
                            IdVsync, 244, 566, 240, 24, 1);
        AddControl(L"BUTTON", L"恢复默认参数", BS_PUSHBUTTON | WS_TABSTOP,
                   IdResetParameters, 16, 600, 468, 30, 1);
        AddLabel(L"规则：AddressW 对 Texture2D 无影响；Anisotropy 仅在\n"
                 L"ANISOTROPIC 下生效；BorderColor 仅在 BORDER 越界区生效。",
                 16, 646, 468, 52, 1);
        samplerStatus_ = AddLabel(L"", 16, 716, 468, 106, 1);

        AddLabel(L"媒体输入（Media Foundation → BGRA → D3D11 Texture2D/SRV）",
                 16, 54, 588, 26, 2);
        AddLabel(L"本地 MP4", 16, 94, 100, 22, 2);
        mp4Path_ = AddControl(L"EDIT", L"尚未选择文件",
                              ES_AUTOHSCROLL | ES_READONLY, 0,
                              116, 90, 488, 28, 2, WS_EX_CLIENTEDGE);
        chooseMp4_ = AddControl(L"BUTTON", L"选择 MP4 并播放",
                                BS_PUSHBUTTON | WS_TABSTOP, IdChooseMp4,
                                16, 128, 190, 32, 2);
        pauseMedia_ = AddControl(L"BUTTON", L"暂停 / 继续", BS_PUSHBUTTON | WS_TABSTOP,
                                 IdPauseMedia, 216, 128, 150, 32, 2);
        stopMedia_ = AddControl(L"BUTTON", L"停止 MP4", BS_PUSHBUTTON | WS_TABSTOP,
                                IdStopMedia, 376, 128, 128, 32, 2);
        loopMedia_ = AddControl(L"BUTTON", L"循环", BS_AUTOCHECKBOX | WS_TABSTOP,
                                IdLoopMedia, 516, 132, 88, 26, 2);

        AddLabel(L"本地摄像头", 16, 190, 110, 22, 2);
        cameraList_ = AddCombo(IdCameraList, 126, 186, 478, 2,
                               {L"请先刷新设备列表"});
        refreshCameras_ = AddControl(L"BUTTON", L"刷新摄像头列表",
                                     BS_PUSHBUTTON | WS_TABSTOP, IdRefreshCameras,
                                     16, 226, 190, 32, 2);
        startCamera_ = AddControl(L"BUTTON", L"启动所选摄像头",
                                  BS_PUSHBUTTON | WS_TABSTOP, IdStartCamera,
                                  216, 226, 190, 32, 2);
        stopCamera_ = AddControl(L"BUTTON", L"停止摄像头",
                                 BS_PUSHBUTTON | WS_TABSTOP, IdStopCamera,
                                 416, 226, 188, 32, 2);
        AddLabel(L"工作流：\n"
                 L"1. Media Foundation SourceReader 输出 RGB32/BGRA\n"
                 L"2. CPU 帧通过 Map(WRITE_DISCARD) 上传到动态 Texture2D\n"
                 L"3. 创建 SRV，绑定到 PS t0，继续使用采样器页参数\n"
                 L"4. Update CB → Clear → Bind → Draw → Present",
                 16, 280, 588, 112, 2);
        mediaStatus_ = AddLabel(L"状态：无媒体输入", 16, 414, 588, 118, 2);
        AddLabel(L"提示：\n"
                 L"• 选择 MP4 或启动摄像头时，会自动完成必要的 D3D11 初始化。\n"
                 L"• 摄像头权限受 Windows“隐私和安全性 → 摄像头”设置影响。\n"
                 L"• 媒体画面仍可受 Filter、Address、UV Scale/Offset 等参数影响。",
                 16, 554, 588, 102, 2);

        AddLabel(L"初始化对象参数（资源创建后锁定，释放后可修改）",
                 16, 54, 588, 26, 3);
        AddLabel(L"Device / SwapChain", 16, 92, 180, 24, 3);
        AddLabel(L"Driver", 28, 128, 150, 22, 3);
        driverMode_ = AddCombo(IdDriverMode, 190, 124, 214, 3, {L"HARDWARE（显卡）", L"WARP（CPU）"});
        debugLayer_ = AddControl(L"BUTTON", L"Debug Layer", BS_AUTOCHECKBOX | WS_TABSTOP,
                                 IdDebugLayer, 422, 126, 160, 24, 3);
        AddLabel(L"SwapEffect", 28, 164, 150, 22, 3);
        swapMode_ = AddCombo(IdSwapMode, 190, 160, 214, 3, {L"DISCARD", L"FLIP_SEQUENTIAL"});
        bgraSupport_ = AddControl(L"BUTTON", L"BGRA Support", BS_AUTOCHECKBOX | WS_TABSTOP,
                                  IdBgraSupport, 422, 162, 160, 24, 3);
        AddLabel(L"BufferCount", 28, 200, 150, 22, 3);
        bufferCount_ = AddCombo(IdBufferCount, 190, 196, 214, 3, {L"1", L"2", L"3"});

        AddLabel(L"RTV / Viewport", 16, 244, 180, 24, 3);
        AddLabel(L"Viewport 覆盖", 28, 280, 150, 22, 3);
        viewportPercent_ = AddCombo(IdViewportPercent, 190, 276, 214, 3,
                                    {L"100%", L"75%", L"50%", L"25%"});

        AddLabel(L"Pipeline / RasterizerState", 16, 324, 240, 24, 3);
        AddLabel(L"FillMode", 28, 360, 150, 22, 3);
        fillMode_ = AddCombo(IdFillMode, 190, 356, 214, 3, {L"SOLID", L"WIREFRAME"});
        AddLabel(L"CullMode", 28, 396, 150, 22, 3);
        cullMode_ = AddCombo(IdCullMode, 190, 392, 214, 3, {L"NONE", L"BACK", L"FRONT"});
        frontCcw_ = AddControl(L"BUTTON", L"FrontCounterClockwise", BS_AUTOCHECKBOX | WS_TABSTOP,
                               IdFrontCcw, 422, 394, 182, 24, 3);

        AddLabel(L"ConstantBuffer", 16, 440, 180, 24, 3);
        AddLabel(L"ByteWidth", 28, 476, 150, 22, 3);
        constantBytes_ = AddCombo(IdConstantBytes, 190, 472, 214, 3, {L"16 bytes", L"32 bytes", L"64 bytes"});
        AddLabel(L"更新方式", 28, 512, 150, 22, 3);
        constantUpdate_ = AddCombo(IdConstantUpdate, 190, 508, 294, 3,
                                    {L"DYNAMIC + Map(WRITE_DISCARD)", L"DEFAULT + UpdateSubresource"});

        AddLabel(L"Texture2D", 16, 556, 180, 24, 3);
        AddLabel(L"纹理尺寸", 28, 592, 150, 22, 3);
        textureSize_ = AddCombo(IdTextureSize, 190, 588, 214, 3,
                                {L"128 × 128", L"256 × 256", L"512 × 512", L"1024 × 1024"});
        fullMipChain_ = AddControl(L"BUTTON", L"完整 Mip 链", BS_AUTOCHECKBOX | WS_TABSTOP,
                                   IdFullMipChain, 422, 590, 160, 24, 3);
        resetInitParams_ = AddControl(L"BUTTON", L"恢复初始化默认参数", BS_PUSHBUTTON | WS_TABSTOP,
                                      IdResetInitParams, 16, 642, 588, 32, 3);
        AddLabel(L"参数因果讲解（选择任一控件，内容随当前值更新）", 16, 682, 588, 22, 3);
        initParamStatus_ = AddControl(
            L"STATIC", L"", SS_LEFT | WS_BORDER,
            0, 16, 708, 588, 116, 3);

        ApplyInitSettingsToControls();
        RefreshInitParameterExplanation();
    }

    void SetPage(int page)
    {
        if (page == activePage_) return;
        SendMessageW(mainWindow_, WM_SETREDRAW, FALSE, 0);
        activePage_ = page;
        for (const auto& p : placements_)
            if (p.page >= 0 && p.page != activePage_) ShowWindow(p.window, SW_HIDE);
        for (const auto& p : placements_)
            if (p.page < 0 || p.page == activePage_) ShowWindow(p.window, SW_SHOWNA);
        SendMessageW(mainWindow_, WM_SETREDRAW, TRUE, 0);
        RedrawWindow(mainWindow_, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        InvalidateRect(renderWindow_, nullptr, TRUE);
        SetFocus(page == 0 ? pageFlow_ : (page == 1 ? pageSampler_ :
                 (page == 2 ? pageMedia_ : pageInitParams_)));
    }

    void ApplyInitSettingsToControls()
    {
        ComboBox_SetCurSel(driverMode_, static_cast<int>(initSettings_.driver));
        Button_SetCheck(debugLayer_, initSettings_.debugLayer ? BST_CHECKED : BST_UNCHECKED);
        Button_SetCheck(bgraSupport_, initSettings_.bgraSupport ? BST_CHECKED : BST_UNCHECKED);
        ComboBox_SetCurSel(bufferCount_, static_cast<int>(initSettings_.bufferCount - 1));
        ComboBox_SetCurSel(swapMode_, static_cast<int>(initSettings_.swapMode));
        const int viewportIndex = initSettings_.viewportPercent == 100 ? 0 :
            (initSettings_.viewportPercent == 75 ? 1 : (initSettings_.viewportPercent == 50 ? 2 : 3));
        ComboBox_SetCurSel(viewportPercent_, viewportIndex);
        ComboBox_SetCurSel(fillMode_, static_cast<int>(initSettings_.fillMode));
        ComboBox_SetCurSel(cullMode_, static_cast<int>(initSettings_.cullMode));
        Button_SetCheck(frontCcw_, initSettings_.frontCounterClockwise ? BST_CHECKED : BST_UNCHECKED);
        ComboBox_SetCurSel(constantBytes_, initSettings_.constantBufferBytes == 16 ? 0 :
                           (initSettings_.constantBufferBytes == 32 ? 1 : 2));
        ComboBox_SetCurSel(constantUpdate_, static_cast<int>(initSettings_.constantUpdate));
        ComboBox_SetCurSel(textureSize_, initSettings_.textureSize == 128 ? 0 :
                           (initSettings_.textureSize == 256 ? 1 :
                            (initSettings_.textureSize == 512 ? 2 : 3)));
        Button_SetCheck(fullMipChain_, initSettings_.fullMipChain ? BST_CHECKED : BST_UNCHECKED);
    }

    void ReadInitSettingsFromControls()
    {
        initSettings_.driver = static_cast<DriverMode>(std::max(0, ComboBox_GetCurSel(driverMode_)));
        initSettings_.debugLayer = Button_GetCheck(debugLayer_) == BST_CHECKED;
        initSettings_.bgraSupport = Button_GetCheck(bgraSupport_) == BST_CHECKED;
        initSettings_.bufferCount = static_cast<UINT>(std::max(0, ComboBox_GetCurSel(bufferCount_)) + 1);
        initSettings_.swapMode = static_cast<SwapMode>(std::max(0, ComboBox_GetCurSel(swapMode_)));
        if (initSettings_.swapMode == SwapMode::FlipSequential &&
            initSettings_.bufferCount < 2) {
            initSettings_.bufferCount = 2;
            ComboBox_SetCurSel(bufferCount_, 1);
        }
        static constexpr UINT viewportValues[] = {100, 75, 50, 25};
        initSettings_.viewportPercent = viewportValues[std::clamp(ComboBox_GetCurSel(viewportPercent_), 0, 3)];
        initSettings_.fillMode = static_cast<FillMode>(std::max(0, ComboBox_GetCurSel(fillMode_)));
        initSettings_.cullMode = static_cast<CullMode>(std::max(0, ComboBox_GetCurSel(cullMode_)));
        initSettings_.frontCounterClockwise = Button_GetCheck(frontCcw_) == BST_CHECKED;
        static constexpr UINT constantValues[] = {16, 32, 64};
        initSettings_.constantBufferBytes = constantValues[std::clamp(ComboBox_GetCurSel(constantBytes_), 0, 2)];
        initSettings_.constantUpdate = static_cast<ConstantUpdateMode>(
            std::max(0, ComboBox_GetCurSel(constantUpdate_)));
        static constexpr UINT textureValues[] = {128, 256, 512, 1024};
        initSettings_.textureSize = textureValues[std::clamp(ComboBox_GetCurSel(textureSize_), 0, 3)];
        initSettings_.fullMipChain = Button_GetCheck(fullMipChain_) == BST_CHECKED;
        UpdateInitParameterLocks();
    }

    void UpdateInitParameterLocks()
    {
        const RendererState s = renderer_.State();
        const std::array<HWND, 5> deviceControls = {
            driverMode_, debugLayer_, bgraSupport_, bufferCount_, swapMode_};
        for (HWND h : deviceControls) SetEnabledIfChanged(h, !s.deviceAndSwapChain);
        SetEnabledIfChanged(viewportPercent_, !s.renderTarget);
        const std::array<HWND, 3> pipelineControls = {fillMode_, cullMode_, frontCcw_};
        for (HWND h : pipelineControls) SetEnabledIfChanged(h, !s.pipeline);
        SetEnabledIfChanged(constantBytes_, !s.constantBuffer);
        SetEnabledIfChanged(constantUpdate_, !s.constantBuffer);
        SetEnabledIfChanged(textureSize_, !s.textures);
        SetEnabledIfChanged(fullMipChain_, !s.textures);
        const bool anyResource = s.deviceAndSwapChain || s.renderTarget || s.pipeline ||
                                 s.constantBuffer || s.textures || s.sampler;
        SetEnabledIfChanged(resetInitParams_, !anyResource);

        RefreshInitParameterExplanation();
    }

    void ChooseAndOpenMp4()
    {
        wchar_t path[MAX_PATH] = {};
        OPENFILENAMEW dialog = {};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = mainWindow_;
        dialog.lpstrFilter = L"MP4 视频 (*.mp4)\0*.mp4\0所有文件 (*.*)\0*.*\0\0";
        dialog.lpstrFile = path;
        dialog.nMaxFile = ARRAYSIZE(path);
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&dialog)) return;

        const bool loop = Button_GetCheck(loopMedia_) == BST_CHECKED;
        const bool ok = media_.OpenFile(path, loop);
        SetWindowTextW(mp4Path_, path);
        AppendLog(media_.LastMessage(), ok);
        if (ok) {
            renderer_.UseExternalFrame(true);
            if (!renderer_.IsReady()) InitializeAllWithLog();
        }
        UpdateMediaUi();
    }

    void RefreshCameras()
    {
        cameraNames_ = media_.EnumerateCameras();
        ComboBox_ResetContent(cameraList_);
        for (const auto& name : cameraNames_)
            ComboBox_AddString(cameraList_, name.c_str());
        if (cameraNames_.empty()) {
            ComboBox_AddString(cameraList_, L"未发现可用摄像头");
            ComboBox_SetCurSel(cameraList_, 0);
        } else {
            ComboBox_SetCurSel(cameraList_, 0);
        }
        AppendLog(media_.LastMessage(), !cameraNames_.empty());
        UpdateMediaUi();
    }

    void StartSelectedCamera()
    {
        const int selected = ComboBox_GetCurSel(cameraList_);
        if (selected < 0 || static_cast<size_t>(selected) >= cameraNames_.size()) {
            AppendLog(L"请先刷新并选择一个摄像头。", false);
            return;
        }
        const bool ok = media_.StartCamera(static_cast<UINT>(selected));
        AppendLog(media_.LastMessage(), ok);
        if (ok) {
            renderer_.UseExternalFrame(true);
            if (!renderer_.IsReady()) InitializeAllWithLog();
        }
        UpdateMediaUi();
    }

    void UpdateMediaUi()
    {
        SetEnabledIfChanged(pauseMedia_, media_.IsOpen() && !media_.IsCamera());
        SetEnabledIfChanged(stopMedia_, media_.IsOpen() && !media_.IsCamera());
        SetEnabledIfChanged(stopCamera_, media_.IsOpen() && media_.IsCamera());
        SetEnabledIfChanged(startCamera_, !cameraNames_.empty());
        SetTextIfChanged(pauseMedia_, media_.IsPaused() ? L"继续播放" : L"暂停 / 继续");

        wchar_t text[1024] = {};
        swprintf_s(text,
            L"状态：%s\n输入：%s\n尺寸：%u × %u    帧率：%.2f    已解码：%llu 帧\n"
            L"GPU：%s，通过 PSSetShaderResources(t0) 进入当前渲染管线",
            !media_.IsOpen() ? L"无媒体输入" :
                (media_.IsPaused() ? L"已暂停" :
                 (media_.IsCamera() ? L"摄像头采集中" : L"MP4 播放中")),
            media_.SourceName().empty() ? L"-" : media_.SourceName().c_str(),
            media_.Width(), media_.Height(), media_.FrameRate(), media_.DecodedFrames(),
            renderer_.IsReady() ? L"D3D11 就绪" : L"D3D11 未就绪");
        SetTextIfChanged(mediaStatus_, text);
    }

    void InitializeAllWithLog()
    {
        while (!renderer_.IsReady()) {
            selectedExplainStep_ = renderer_.NextInitStep();
            const bool ok = renderer_.ExecuteNextInitStep(settings_, initSettings_);
            AppendLog(renderer_.LastMessage(), ok);
            if (!ok) break;
        }
        if (!renderer_.HasPresentedSurface())
            InvalidateRect(renderWindow_, nullptr, FALSE);
        if (renderer_.IsReady()) selectedExplainStep_ = InitStep::Complete;
        UpdateAllUi();
    }

    void ResizeFromWindow()
    {
        RECT rect = {};
        GetClientRect(renderWindow_, &rect);
        Report(renderer_.Resize(static_cast<UINT>(std::max<LONG>(1, rect.right)),
                                static_cast<UINT>(std::max<LONG>(1, rect.bottom))));
    }

    void Report(bool success)
    {
        AppendLog(renderer_.LastMessage(), success);
        if (!renderer_.HasPresentedSurface())
            InvalidateRect(renderWindow_, nullptr, FALSE);
        UpdateAllUi();
    }

    void AppendLog(const std::wstring& message, bool success)
    {
        SYSTEMTIME time = {};
        GetLocalTime(&time);
        wchar_t line[1024] = {};
        swprintf_s(line, L"[%02u:%02u:%02u] %s %s\r\n",
                   time.wHour, time.wMinute, time.wSecond,
                   success ? L"✓" : L"✗", message.c_str());
        const int length = GetWindowTextLengthW(log_);
        SendMessageW(log_, EM_SETSEL, length, length);
        SendMessageW(log_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(line));
        SendMessageW(log_, EM_SCROLLCARET, 0, 0);
    }

    void ApplySettingsToControls()
    {
        ComboBox_SetCurSel(filter_, static_cast<int>(settings_.filter));
        ComboBox_SetCurSel(addressU_, static_cast<int>(settings_.addressU));
        ComboBox_SetCurSel(addressV_, static_cast<int>(settings_.addressV));
        ComboBox_SetCurSel(addressW_, static_cast<int>(settings_.addressW));
        ComboBox_SetCurSel(borderColor_, static_cast<int>(settings_.border));
        SendMessageW(mipBias_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(settings_.mipLodBias * 4.0f)));
        SendMessageW(anisotropy_, TBM_SETPOS, TRUE, settings_.maxAnisotropy);
        SendMessageW(minLod_, TBM_SETPOS, TRUE, static_cast<LPARAM>(settings_.minLod));
        SendMessageW(maxLod_, TBM_SETPOS, TRUE, static_cast<LPARAM>(settings_.maxLod));
        SendMessageW(uvScaleX_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(settings_.uvScaleX * 4.0f)));
        SendMessageW(uvScaleY_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(settings_.uvScaleY * 4.0f)));
        SendMessageW(uvOffsetX_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(settings_.uvOffsetX * 100.0f)));
        SendMessageW(uvOffsetY_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(settings_.uvOffsetY * 100.0f)));
        Button_SetCheck(coloredMips_, settings_.coloredMips ? BST_CHECKED : BST_UNCHECKED);
        Button_SetCheck(vsync_, settings_.vsync ? BST_CHECKED : BST_UNCHECKED);
    }

    void UpdateSettingsFromControls(bool logChange)
    {
        settings_.filter = static_cast<FilterMode>(std::max(0, ComboBox_GetCurSel(filter_)));
        settings_.addressU = static_cast<AddressMode>(std::max(0, ComboBox_GetCurSel(addressU_)));
        settings_.addressV = static_cast<AddressMode>(std::max(0, ComboBox_GetCurSel(addressV_)));
        settings_.addressW = static_cast<AddressMode>(std::max(0, ComboBox_GetCurSel(addressW_)));
        settings_.border = static_cast<BorderMode>(std::max(0, ComboBox_GetCurSel(borderColor_)));
        settings_.mipLodBias = static_cast<float>(SendMessageW(mipBias_, TBM_GETPOS, 0, 0)) / 4.0f;
        settings_.maxAnisotropy = static_cast<UINT>(SendMessageW(anisotropy_, TBM_GETPOS, 0, 0));
        settings_.minLod = static_cast<float>(SendMessageW(minLod_, TBM_GETPOS, 0, 0));
        settings_.maxLod = static_cast<float>(SendMessageW(maxLod_, TBM_GETPOS, 0, 0));
        if (settings_.minLod > settings_.maxLod) {
            settings_.maxLod = settings_.minLod;
            SendMessageW(maxLod_, TBM_SETPOS, TRUE, static_cast<LPARAM>(settings_.maxLod));
        }
        settings_.uvScaleX = static_cast<float>(SendMessageW(uvScaleX_, TBM_GETPOS, 0, 0)) / 4.0f;
        settings_.uvScaleY = static_cast<float>(SendMessageW(uvScaleY_, TBM_GETPOS, 0, 0)) / 4.0f;
        settings_.uvOffsetX = static_cast<float>(SendMessageW(uvOffsetX_, TBM_GETPOS, 0, 0)) / 100.0f;
        settings_.uvOffsetY = static_cast<float>(SendMessageW(uvOffsetY_, TBM_GETPOS, 0, 0)) / 100.0f;
        settings_.coloredMips = Button_GetCheck(coloredMips_) == BST_CHECKED;
        settings_.vsync = Button_GetCheck(vsync_) == BST_CHECKED;
        ++settings_.samplerRevision;

        wchar_t value[32] = {};
        swprintf_s(value, L"%.2f", settings_.mipLodBias); SetWindowTextW(mipBiasValue_, value);
        swprintf_s(value, L"%u", settings_.maxAnisotropy); SetWindowTextW(anisotropyValue_, value);
        swprintf_s(value, L"%.0f", settings_.minLod); SetWindowTextW(minLodValue_, value);
        swprintf_s(value, L"%.0f", settings_.maxLod); SetWindowTextW(maxLodValue_, value);
        swprintf_s(value, L"%.2f", settings_.uvScaleX); SetWindowTextW(uvScaleXValue_, value);
        swprintf_s(value, L"%.2f", settings_.uvScaleY); SetWindowTextW(uvScaleYValue_, value);
        swprintf_s(value, L"%.2f", settings_.uvOffsetX); SetWindowTextW(uvOffsetXValue_, value);
        swprintf_s(value, L"%.2f", settings_.uvOffsetY); SetWindowTextW(uvOffsetYValue_, value);
        EnableWindow(anisotropy_, settings_.filter == FilterMode::Anisotropic);
        EnableWindow(borderColor_, settings_.addressU == AddressMode::Border ||
                                      settings_.addressV == AddressMode::Border);
        if (logChange) AppendLog(L"参数已更新，下次 Bind Pipeline 时会重建 SamplerState。", true);
        UpdateAllUi();
    }

    void UpdateAllUi()
    {
        const RendererState s = renderer_.State();
        const std::array<bool, 6> ready = {s.deviceAndSwapChain, s.renderTarget, s.pipeline,
                                           s.constantBuffer, s.textures, s.sampler};
        for (size_t i = 0; i < ready.size(); ++i)
            SetTextIfChanged(stageStates_[i], ready[i] ? L"● 已创建" : L"○ 未创建");

        SetEnabledIfChanged(stageButtons_[0], true);
        for (int i = 1; i < 6; ++i) SetEnabledIfChanged(stageButtons_[i], s.deviceAndSwapChain);
        SetEnabledIfChanged(initNext_, !renderer_.IsReady());
        SetEnabledIfChanged(initAll_, !renderer_.IsReady());
        SetEnabledIfChanged(releaseAll_, s.deviceAndSwapChain);
        SetEnabledIfChanged(updateConstants_, s.constantBuffer);
        SetEnabledIfChanged(clearRtv_, s.renderTarget);
        SetEnabledIfChanged(bindPipeline_, renderer_.IsReady());
        SetEnabledIfChanged(draw_, s.constantsUpdated && s.targetCleared && s.pipelineBound);
        SetEnabledIfChanged(present_, s.drawIssued);
        SetEnabledIfChanged(singleFrame_, renderer_.IsReady());
        SetEnabledIfChanged(resizeBuffers_, s.deviceAndSwapChain);
        SetEnabledIfChanged(continuousCheck_, renderer_.IsReady());

        static constexpr std::array<const wchar_t*, 7> nextNames = {
            L"Device/Context/SwapChain", L"BackBuffer/RTV/Viewport", L"Pipeline resources",
            L"ConstantBuffer", L"Texture/SRV/Mips", L"SamplerState", L"已完成"};
        const int next = static_cast<int>(renderer_.NextInitStep());
        wchar_t flow[768] = {};
        swprintf_s(flow,
            L"初始化：%s    下一步：%s    FeatureLevel: 0x%X\n"
            L"单帧：CB[%s]  Clear[%s]  Bind[%s]  Draw[%s]  Present[%s]\n"
            L"统计：Draw=%llu  Present=%llu  FPS=%.1f    连续渲染：%s",
            renderer_.IsReady() ? L"就绪" : L"未完成", nextNames[std::clamp(next, 0, 6)],
            static_cast<unsigned int>(renderer_.FeatureLevel()),
            s.constantsUpdated ? L"✓" : L"-", s.targetCleared ? L"✓" : L"-",
            s.pipelineBound ? L"✓" : L"-", s.drawIssued ? L"✓" : L"-",
            s.presented ? L"✓" : L"-", renderer_.DrawCount(), renderer_.PresentCount(),
            renderer_.Fps(), continuous_ ? L"ON" : L"OFF");
        SetTextIfChanged(flowStatus_, flow);

        static constexpr std::array<const wchar_t*, 4> filterNames = {
            L"POINT", L"BILINEAR", L"TRILINEAR", L"ANISOTROPIC"};
        wchar_t sampler[512] = {};
        swprintf_s(sampler,
            L"SamplerState: %s    Filter=%s    Mip %.0f..%.0f / Bias %.2f\n"
            L"UV Scale=(%.2f, %.2f)  Offset=(%.2f, %.2f)  MaxAniso=%u\n"
            L"参数改动后：点“6. Create/Rebuild SamplerState”观察创建，\n"
            L"或在 Bind/Single Frame/连续渲染时按 revision 自动重建。",
            s.sampler ? L"已创建" : L"未创建",
            filterNames[static_cast<size_t>(settings_.filter)],
            settings_.minLod, settings_.maxLod, settings_.mipLodBias,
            settings_.uvScaleX, settings_.uvScaleY, settings_.uvOffsetX, settings_.uvOffsetY,
            settings_.maxAnisotropy);
        SetTextIfChanged(samplerStatus_, sampler);
        UpdateInitParameterLocks();
    }

    HWND mainWindow_ = nullptr;
    HWND renderWindow_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = 96;
    Renderer renderer_;
    MediaSource media_;
    LabSettings settings_;
    InitSettings initSettings_;
    InitStep selectedExplainStep_ = InitStep::DeviceAndSwapChain;
    int selectedInitParameterId_ = IdDriverMode;
    std::vector<Placement> placements_;
    int activePage_ = 0;
    bool continuous_ = false;
    ULONGLONG lastUiUpdateMs_ = 0;

    HWND pageFlow_ = nullptr, pageSampler_ = nullptr, pageMedia_ = nullptr;
    HWND pageInitParams_ = nullptr;
    std::array<HWND, 6> stageButtons_{};
    std::array<HWND, 6> stageStates_{};
    HWND initNext_ = nullptr, initAll_ = nullptr, releaseAll_ = nullptr;
    HWND updateConstants_ = nullptr, clearRtv_ = nullptr, bindPipeline_ = nullptr;
    HWND draw_ = nullptr, present_ = nullptr, singleFrame_ = nullptr;
    HWND resizeBuffers_ = nullptr, continuousCheck_ = nullptr;
    HWND flowStatus_ = nullptr, log_ = nullptr, samplerStatus_ = nullptr;
    HWND filter_ = nullptr, addressU_ = nullptr, addressV_ = nullptr, addressW_ = nullptr;
    HWND borderColor_ = nullptr, mipBias_ = nullptr, anisotropy_ = nullptr;
    HWND minLod_ = nullptr, maxLod_ = nullptr, uvScaleX_ = nullptr, uvScaleY_ = nullptr;
    HWND uvOffsetX_ = nullptr, uvOffsetY_ = nullptr, coloredMips_ = nullptr, vsync_ = nullptr;
    HWND mipBiasValue_ = nullptr, anisotropyValue_ = nullptr, minLodValue_ = nullptr;
    HWND maxLodValue_ = nullptr, uvScaleXValue_ = nullptr, uvScaleYValue_ = nullptr;
    HWND uvOffsetXValue_ = nullptr, uvOffsetYValue_ = nullptr;
    HWND mp4Path_ = nullptr, chooseMp4_ = nullptr, pauseMedia_ = nullptr;
    HWND stopMedia_ = nullptr, loopMedia_ = nullptr, cameraList_ = nullptr;
    HWND refreshCameras_ = nullptr, startCamera_ = nullptr, stopCamera_ = nullptr;
    HWND mediaStatus_ = nullptr;
    HWND driverMode_ = nullptr, debugLayer_ = nullptr, bgraSupport_ = nullptr;
    HWND bufferCount_ = nullptr, swapMode_ = nullptr, viewportPercent_ = nullptr;
    HWND fillMode_ = nullptr, cullMode_ = nullptr, frontCcw_ = nullptr;
    HWND constantBytes_ = nullptr, constantUpdate_ = nullptr;
    HWND textureSize_ = nullptr, fullMipChain_ = nullptr, resetInitParams_ = nullptr;
    HWND initParamStatus_ = nullptr;
    std::vector<std::wstring> cameraNames_;
};

LRESULT CALLBACK RenderWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    Application* app = reinterpret_cast<Application*>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        app = static_cast<Application*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }

    switch (message) {
    case WM_ERASEBKGND:
        // WM_PAINT draws a stable placeholder before the first Present.
        // Suppressing the default erase also avoids a white flash on resize.
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint = {};
        HDC dc = BeginPaint(window, &paint);
        if (!app || !app->HasPresentedFrame()) {
            if (app) {
                app->PaintRenderPlaceholder(window, dc);
            } else {
                FillRect(dc, &paint.rcPaint,
                         static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            }
        }
        EndPaint(window, &paint);
        return 0;
    }
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

LRESULT CALLBACK MainWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    Application* app = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        app = static_cast<Application*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    switch (message) {
    case WM_CREATE: return app && app->Create(window) ? 0 : -1;
    case WM_SIZE: if (app && wParam != SIZE_MINIMIZED) app->Layout(); return 0;
    case WM_DPICHANGED:
        if (app) app->OnDpiChanged(HIWORD(wParam), reinterpret_cast<const RECT*>(lParam));
        return 0;
    case WM_GETMINMAXINFO: {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
        const UINT dpi = GetDpiForWindow(window);
        limits->ptMinTrackSize.x = MulDiv(840, static_cast<int>(dpi), 96);
        limits->ptMinTrackSize.y = MulDiv(880, static_cast<int>(dpi), 96);
        return 0;
    }
    case WM_ERASEBKGND:
        // WS_CLIPCHILDREN protects visible controls and the render child. Clear
        // the remaining panel so hidden pages cannot leave visual ghosts.
        {
        RECT client = {};
        GetClientRect(window, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client,
                 reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_BTNFACE + 1)));
        return 1;
        }
    case WM_COMMAND: if (app) app->OnCommand(wParam); return 0;
    case WM_HSCROLL: if (app) app->OnScroll(); return 0;
    case WM_KEYDOWN: if (wParam == VK_ESCAPE) DestroyWindow(window); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    default: return DefWindowProcW(window, message, wParam, lParam);
    }
}

bool RegisterWindowClasses(HINSTANCE instance)
{
    WNDCLASSEXW renderClass = {};
    renderClass.cbSize = sizeof(renderClass);
    renderClass.lpfnWndProc = RenderWindowProc;
    renderClass.hInstance = instance;
    renderClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    renderClass.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    renderClass.lpszClassName = kRenderClassName;
    if (!RegisterClassExW(&renderClass)) return false;

    WNDCLASSEXW mainClass = {};
    mainClass.cbSize = sizeof(mainClass);
    mainClass.style = CS_HREDRAW | CS_VREDRAW;
    mainClass.lpfnWndProc = MainWindowProc;
    mainClass.hInstance = instance;
    mainClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    mainClass.hbrBackground = reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_BTNFACE + 1));
    mainClass.lpszClassName = kMainClassName;
    return RegisterClassExW(&mainClass) != 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX controls = {sizeof(INITCOMMONCONTROLSEX), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    if (!RegisterWindowClasses(instance)) return 1;

    RECT windowRect = {0, 0, 1540, 920};
    AdjustWindowRect(&windowRect, WS_OVERLAPPEDWINDOW, FALSE);
    RECT workArea = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const int width = windowRect.right - windowRect.left;
    const int height = windowRect.bottom - windowRect.top;
    const int x = workArea.left + std::max(0, (static_cast<int>(workArea.right - workArea.left) - width) / 2);
    const int y = workArea.top + std::max(0, (static_cast<int>(workArea.bottom - workArea.top) - height) / 2);

    Application app;
    HWND window = CreateWindowExW(0, kMainClassName, kWindowTitle,
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, width, height,
        nullptr, nullptr, instance, &app);
    if (!window) return 1;

    const bool smokeTest = std::wstring(GetCommandLineW()).find(L"--smoke-test") != std::wstring::npos;
    if (smokeTest) {
        const bool ok = app.RunSmokeTest();
        DestroyWindow(window);
        return ok ? 0 : 2;
    }

    ShowWindow(window, showCommand);
    UpdateWindow(window);
    MSG message = {};
    while (message.message != WM_QUIT) {
        if (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        } else {
            app.Idle();
        }
    }
    return static_cast<int>(message.wParam);
}
