# D3D11 Workflow Lab

面向 C++ 显示渲染、图形和音视频岗位的 Windows 交互式实验室。

它把 D3D11 初始化、资源依赖、逐帧提交、采样器参数以及媒体纹理上传变成可操作、可观察、可解释的流程。程序启动时只创建 Win32 窗口；Device、SwapChain、RTV、Shader、Buffer、Texture、Sampler 和每帧提交均可从界面逐步执行。

> 项目定位：教学与面试训练工具，而不是 PIX 或 RenderDoc 的替代品。

## 为什么做这个项目

普通 D3D11 示例通常一次性完成初始化，初学者只能看到最终三角形或纹理，很难建立“对象为什么按这个顺序创建、参数进入了哪个描述符、Draw 和 Present 分别发生了什么”的直觉。

本项目将这条链路拆成两个显式状态机：

```text
Device/SwapChain → BackBuffer/RTV/Viewport → Pipeline → ConstantBuffer
→ Texture/SRV/Mips → SamplerState

Update CB → Clear RTV → Bind Pipeline → Draw → Present
```

画面尚未 Present 时，左侧显示当前步骤讲解板：依赖对象、关键 API、实时描述符值、执行结果和面试重点会随右侧操作同步变化。完成 Draw + Present 后，左侧才显示真实 SwapChain 内容。

## 功能亮点

- 六阶段 D3D11 初始化，可逐步执行、自动执行或逆序释放。
- 五阶段单帧渲染流程，明确区分 CPU 更新、GPU 命令提交和屏幕呈现。
- 初始化参数真实进入 D3D11/DXGI 描述符，而不是界面模拟值。
- 采样器、UV、Mip 和 Address 模式可实时对照观察。
- Media Foundation 读取本地 MP4 和摄像头，并上传为 D3D11 BGRA Texture2D/SRV。
- 每个初始化对象创建后锁定对应参数，释放后重新开放，体现资源不可变性。
- 依赖校验、HRESULT 和操作日志便于学习失败路径。
- Per-Monitor V2 DPI、四页控制面板、小窗口约束和差分刷新。
- `--smoke-test` 同时检查默认配置和备选配置的创建、渲染与释放。

## 快速导航

- [初始化与工作流](#页面-1初始化与工作流)
- [初始化参数](#页面-2初始化参数)
- [采样器与-uv](#页面-3采样器与-uv-参数)
- [MP4 与摄像头](#页面-4mp4-与本地摄像头)
- [技术架构](#技术架构)
- [构建和运行](#构建和运行)

## 页面 1：初始化与工作流

### 初始化资源

| 步骤 | 界面按钮 | 核心 API / 资源 |
|---|---|---|
| 1 | Device + Context + SwapChain | `D3D11CreateDeviceAndSwapChain` |
| 2 | BackBuffer + RTV + Viewport | `GetBuffer`、`CreateRenderTargetView`、`RSSetViewports` |
| 3 | Shader + InputLayout + VertexBuffer + RS | `D3DCompileFromFile`、VS/PS、InputLayout、VertexBuffer、RasterizerState |
| 4 | ConstantBuffer | 可选 16/32/64 字节，以及 `DYNAMIC + Map` 或 `DEFAULT + UpdateSubresource` |
| 5 | Texture2D + SRV + Mip chain | 可选 128/256/512/1024 尺寸和单级/完整 Mip 链 |
| 6 | Create / Rebuild SamplerState | 根据参数页当前值调用 `CreateSamplerState` |

可以使用：

- **执行下一步**：按标准依赖顺序执行一步。
- **自动完成初始化**：顺序执行所有尚未完成的步骤。
- **每个资源按钮**：单独执行或检查该阶段。
- **ClearState + 释放**：解绑管线，按依赖逆序释放 COM 资源，回到未初始化状态。
- **左侧步骤讲解板**：尚未 Present 时，点击步骤即可阅读与当前参数一致的代码级说明；已创建步骤会标为完成。

### 单帧渲染工作流

| 步骤 | 界面按钮 | 可观察内容 |
|---|---|---|
| 1 | Update CB | 根据初始化选择执行 `Map(WRITE_DISCARD)` 或 `UpdateSubresource` |
| 2 | Clear RTV | 只清空后缓冲，尚未提交几何 |
| 3 | Bind Pipeline | 绑定 OM、RS、IA、VS、PS、CB、SRV 和 Sampler |
| 4 | Draw(6,0) | 向 Immediate Context 提交全屏四边形 |
| 5 | Present | 调用 `Present(1,0)` 或 `Present(0,0)` 把后缓冲显示到窗口 |

`Draw` 只在 Update、Clear 和 Bind 都完成后可用，`Present` 只在 Draw 后可用。因此可以明确观察“调用 Draw 不等于屏幕立即显示，Present 才会交换/提交后缓冲”。

还支持：

- **自动执行一帧**：一次跑完上述 5 步。
- **连续执行单帧工作流**：进入常规渲染循环。
- **ResizeBuffers + 重建 RTV**：执行 OM 解绑、RTV 释放、`ResizeBuffers`、BackBuffer/RTV/Viewport 重建。
- **资源与单帧状态**：实时显示初始化完成度、CB/Clear/Bind/Draw/Present、Draw/Present 计数和 FPS。
- **操作日志**：记录每次成功、失败、HRESULT 或依赖未满足的原因。

## 页面 2：初始化参数

这一页的选项直接进入对应的 D3D11/DXGI 描述符，不是只改变说明文字。对象创建后，其参数会锁定；释放全部资源后即可重新设置并对比。

参数页内置“因果讲解模式”。选择或修改任一控件后：

- 左侧在尚未 Present 时显示完整链路：`当前值 → API/描述符字段 → GPU 阶段 → 实际作用 → A/B 实验`；
- 右侧始终保留四行作用摘要，即使左侧正在显示渲染画面也不需要返回文档；
- 明确区分“直接改变画面”和“只改变兼容性、同步、内存或性能路径”的参数；
- CullMode/FrontCCW、Mip/Filter/UV 等组合参数会给出可直接复现的联动实验。

| 对象 | 可控参数 | 实际影响 |
|---|---|---|
| Device / SwapChain | HARDWARE/WARP、Debug Layer、BGRA Support、BufferCount、DISCARD/FLIP_SEQUENTIAL | `D3D11CreateDeviceAndSwapChain` 的 DriverType、Flags 和 `DXGI_SWAP_CHAIN_DESC` |
| RTV / Viewport | 25%/50%/75%/100% | `D3D11_VIEWPORT` 的尺寸与居中位置 |
| RasterizerState | SOLID/WIREFRAME、Cull NONE/BACK/FRONT、FrontCCW | `D3D11_RASTERIZER_DESC` |
| ConstantBuffer | 16/32/64 字节、Map/UpdateSubresource | Buffer Usage、CPUAccessFlags 和每帧更新路径 |
| Texture2D | 128/256/512/1024、单级/完整 Mip | Texture2D 尺寸、MipLevels 与 SRV 可见级数 |

默认值按钮可恢复项目的基准配置。Flip Sequential 会自动保证 `BufferCount >= 2`。

推荐先观察这四组因果关系：

1. `Viewport=25%`：NDC 只映射到中央 25% 区域，四周仍是 Clear 颜色。
2. `WIREFRAME`：全屏四边形只剩外框和内部对角线。
3. `Cull=BACK + FrontCCW`：单独切换 FrontCCW，可让同一四边形显示或消失。
4. `完整 Mip + 彩色 Mip + UV Scale=16 + TRILINEAR`：直接看到硬件选择了低级 Mip。

## 页面 3：采样器与 UV 参数

| 参数 | 范围 / 作用 |
|---|---|
| Filter | POINT、BILINEAR、TRILINEAR、ANISOTROPIC |
| Address U/V/W | WRAP、MIRROR、CLAMP、BORDER、MIRROR_ONCE |
| BorderColor | 黑、白、洋红、青 |
| MipLODBias | -4.00 到 +4.00，步长 0.25 |
| MaxAnisotropy | 1 到 16，仅 ANISOTROPIC 有效 |
| MinLOD / MaxLOD | 0 到 9 |
| UV Scale X/Y | 0.25 到 16.00 |
| UV Offset X/Y | -1.00 到 +1.00 |
| 彩色 Mip 可视化 | 每级 Mip 使用不同颜色 |
| VSync | 切换 `Present(1,0)` / `Present(0,0)` |

参数可以在 SamplerState 创建前先设置。Sampler 已创建后，可点击步骤 6 显式重建，也会在下一次 Bind/Single Frame/连续渲染时按 revision 自动重建。

## 页面 4：MP4 与本地摄像头

媒体页使用 Windows Media Foundation，不需要 FFmpeg 或其他第三方运行库。

### 本地 MP4

1. 点击 **选择 MP4 并播放**。
2. Source Reader 将视频转换为 `MFVideoFormat_RGB32`。
3. 按样本时间戳控制播放速度，支持暂停、继续、停止和循环。
4. 每帧上传到 `D3D11_USAGE_DYNAMIC` 的 BGRA `Texture2D`，再创建/复用 SRV。
5. 通过当前 Shader、SamplerState 和 Draw/Present 工作流显示。

### 本地摄像头

1. 点击 **刷新摄像头列表**，通过 `MFEnumDeviceSources` 枚举视频采集设备。
2. 选择设备后点击 **启动所选摄像头**。
3. 画面与 MP4 使用同一条 CPU BGRA → D3D11 Texture2D/SRV → PS → Present 链路。
4. 状态区显示设备名、分辨率、帧率、解码/采集帧数和 GPU 状态。

如果无法启动摄像头，请检查 Windows **设置 → 隐私和安全性 → 摄像头**，允许桌面应用访问。

## 高 DPI 界面

程序使用 Per-Monitor V2 DPI 感知，右侧面板和所有子控件都按当前显示器 DPI 换算。默认面板为 620 个逻辑像素，并在工作流、初始化参数、采样器、媒体四个页面之间切换，避免 4K/高缩放显示器上的控件裁切。状态文字采用差分刷新，只有内容或可用状态变化时才更新控件，并降低统计刷新频率，以避免视频连续渲染时右侧字体闪烁。

窗口最小尺寸约束为 840×880 个逻辑像素。缩小窗口时优先压缩左侧预览区，右侧面板保持完整宽度，确保顶部四个页面入口和参数控件不会重叠或被裁切；切换页面时会统一清理旧页面背景，避免控件残影。

## 技术架构

| 模块 | 文件 | 职责 |
|---|---|---|
| Win32 应用与实验 UI | `src/main.cpp` | 窗口、DPI、页面、初始化/单帧状态机、代码讲解和日志 |
| D3D11 Renderer | `src/Renderer.*` | DXGI/D3D11 资源创建、参数应用、纹理上传、Draw/Present |
| Media Foundation | `src/MediaSource.*` | MP4 解码、摄像头枚举与采集、RGB32/BGRA 帧输出 |
| HLSL | `shaders/quad.hlsl` | 全屏纹理四边形、UV Scale/Offset 常量 |

运行时数据流：

```text
MP4 / Camera
    ↓ Media Foundation Source Reader (RGB32/BGRA)
CPU frame buffer
    ↓ Map(WRITE_DISCARD) + row copy
D3D11 Texture2D → SRV(t0) → Pixel Shader + Sampler(s0)
    ↓
RTV / SwapChain → Present
```

项目仅使用 Windows SDK 自带组件，不依赖 FFmpeg、SDL、Qt 或其他第三方运行库。

## 目录结构

```text
D3D11_Workflow_Lab/
├─ CMakeLists.txt
├─ README.md
├─ shaders/
│  └─ quad.hlsl
└─ src/
   ├─ main.cpp
   ├─ Renderer.h / Renderer.cpp
   └─ MediaSource.h / MediaSource.cpp
```

## 推荐实验

1. 启动后直接点 Draw：按钮不可用，观察它依赖哪些资源和单帧阶段。
2. 点击六个初始化按钮但先不执行，阅读左侧随步骤变化的代码讲解；再逐步执行并观察资源状态从○变为●。
3. 按 Update → Clear → Bind → Draw：此时 Draw 已提交，但屏幕还未 Present；再点 Present。
4. 点 ClearState + 释放，确认六项资源和单帧状态全部回到初始值。
5. 点自动完成初始化 → 自动执行一帧，对比手动流程。
6. 释放资源，在初始化参数页选择 WARP、50% Viewport、WIREFRAME 和 64B UpdateSubresource，再重新初始化对比结果。
7. 在采样器页把 Address U 设为 BORDER，调整 UV Offset X 并重建 SamplerState。
8. UV Scale X=16、Y=1，对比 TRILINEAR 和 ANISOTROPIC。
9. 拖动窗口大小，观察 ResizeBuffers 和 RTV 重建日志。

## 构建和运行

需要 Windows 10/11 SDK、Visual Studio 2019 或更高版本、CMake 3.20+。

### Visual Studio 2019

```powershell
Set-Location 'D:\D3D11_Workflow_Lab'
cmake -S . -B build -G "Visual Studio 16 2019" -A x64
cmake --build build --config Debug
.\build\Debug\D3D11MinimalTexturedQuad.exe
```

也可以把生成器改成已经安装的 Visual Studio 2022：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Debug
```

无界面完整自检：

```powershell
.\build\Debug\D3D11MinimalTexturedQuad.exe --smoke-test
```

该模式会验证六个初始化阶段、Update/Clear/Bind/Draw/Present、Filter/Address 组合、默认与备选初始化描述符以及最终资源释放；成功时退出码为 0。

## 运行要求与权限

- 操作系统：Windows 10/11 x64。
- GPU：支持 D3D11；也可以选择 WARP 软件设备进行实验。
- MP4：由系统 Media Foundation 解码能力决定。
- 摄像头：需要在 Windows“隐私和安全性 → 摄像头”中允许桌面应用访问。
- 项目不会主动上传或保存 MP4、摄像头画面及操作日志。

## 已知限制

- 当前 UI 使用原生 Win32，教学内容和页面布局仍集中在 `main.cpp`。
- 视频帧通过 CPU BGRA 动态纹理上传，尚未实现 NV12/DXVA 零拷贝路径。
- 尚未加入深度缓冲、BlendState、MSAA、Compute Shader 或 D3D12 实验。
- 暂无安装包、自动更新、多语言和课程进度系统。

## 路线图

- [ ] 错误注入实验：cbuffer 错误对齐、资源 Hazard、Cull/FrontCCW、错误 Mip 范围。
- [ ] 参数快照、A/B 对照和实验报告导出。
- [ ] 将教学内容从 C++ 拆分为 Markdown/JSON 课程资源。
- [ ] NV12/P010、色彩空间、D3D11VA/DXVA 和零拷贝媒体链路。
- [ ] 深度/混合/MSAA，以及 D3D12 Resource Barrier/Fence 实验。
- [ ] 安装包、版本信息和 Windows/GPU/DPI 自动化回归矩阵。

## 许可证

Copyright 2026 Zhihao Su

本项目采用 [Apache License 2.0](LICENSE) 开源许可证。你可以在遵守许可证条款的前提下使用、修改和分发本项目。
