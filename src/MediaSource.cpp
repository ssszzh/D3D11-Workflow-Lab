#include "MediaSource.h"

#include <mfapi.h>
#include <mferror.h>
#include <propvarutil.h>

#include <algorithm>
#include <cstring>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

namespace {
constexpr DWORD kVideoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
}

MediaSource::MediaSource()
{
    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    comInitialized_ = SUCCEEDED(coHr);
    const HRESULT mfHr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    mfInitialized_ = SUCCEEDED(mfHr);
    if (!mfInitialized_) Fail(L"MFStartup", mfHr);
}

MediaSource::~MediaSource()
{
    Stop();
    if (mfInitialized_) MFShutdown();
    if (comInitialized_) CoUninitialize();
}

bool MediaSource::Fail(const wchar_t* operation, HRESULT hr)
{
    wchar_t text[512] = {};
    swprintf_s(text, L"%s 失败，HRESULT=0x%08X", operation,
               static_cast<unsigned int>(hr));
    lastMessage_ = text;
    OutputDebugStringW(text);
    OutputDebugStringW(L"\n");
    return false;
}

bool MediaSource::CreateReaderFromUrl(const std::wstring& path)
{
    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(attributes.ReleaseAndGetAddressOf(), 2);
    if (FAILED(hr)) return Fail(L"MFCreateAttributes", hr);
    attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    ComPtr<IMFSourceReader> reader;
    hr = MFCreateSourceReaderFromURL(path.c_str(), attributes.Get(),
                                     reader.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return Fail(L"MFCreateSourceReaderFromURL", hr);
    return ConfigureReader(std::move(reader));
}

bool MediaSource::ConfigureReader(ComPtr<IMFSourceReader> reader)
{
    if (!reader) return false;
    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    reader->SetStreamSelection(kVideoStream, TRUE);

    ComPtr<IMFMediaType> outputType;
    HRESULT hr = MFCreateMediaType(outputType.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return Fail(L"MFCreateMediaType", hr);
    outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    outputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    hr = reader->SetCurrentMediaType(kVideoStream,
                                     nullptr, outputType.Get());
    if (FAILED(hr)) return Fail(L"SetCurrentMediaType(RGB32)", hr);

    reader_ = std::move(reader);
    if (!RefreshFormat()) {
        reader_.Reset();
        return false;
    }
    paused_ = false;
    ended_ = false;
    clockStarted_ = false;
    decodedFrames_ = 0;
    pendingSample_.Reset();
    return true;
}

bool MediaSource::RefreshFormat()
{
    ComPtr<IMFMediaType> type;
    HRESULT hr = reader_->GetCurrentMediaType(
        kVideoStream, type.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return Fail(L"GetCurrentMediaType", hr);
    hr = MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width_, &height_);
    if (FAILED(hr)) return Fail(L"MFGetAttributeSize(MF_MT_FRAME_SIZE)", hr);

    UINT32 numerator = 0;
    UINT32 denominator = 0;
    if (SUCCEEDED(MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE,
                                      &numerator, &denominator)) && denominator != 0) {
        frameRate_ = static_cast<double>(numerator) / denominator;
    } else {
        frameRate_ = 0.0;
    }
    UINT32 strideValue = width_ * 4;
    type->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideValue);
    stride_ = static_cast<LONG>(strideValue);
    if (stride_ == 0) stride_ = static_cast<LONG>(width_ * 4);
    return true;
}

bool MediaSource::OpenFile(const std::wstring& path, bool loop)
{
    Stop();
    if (!mfInitialized_) return false;
    if (!CreateReaderFromUrl(path)) return false;
    camera_ = false;
    loop_ = loop;
    sourceName_ = path;
    lastMessage_ = L"已打开本地视频：" + path;
    return true;
}

std::vector<std::wstring> MediaSource::EnumerateCameras()
{
    std::vector<std::wstring> names;
    if (!mfInitialized_) return names;
    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(attributes.ReleaseAndGetAddressOf(), 1);
    if (FAILED(hr)) {
        Fail(L"MFCreateAttributes(camera)", hr);
        return names;
    }
    attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                        MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    hr = MFEnumDeviceSources(attributes.Get(), &devices, &count);
    if (FAILED(hr)) {
        Fail(L"MFEnumDeviceSources", hr);
        return names;
    }
    for (UINT32 i = 0; i < count; ++i) {
        wchar_t* name = nullptr;
        UINT32 length = 0;
        if (SUCCEEDED(devices[i]->GetAllocatedString(
                MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &length))) {
            names.emplace_back(name);
            CoTaskMemFree(name);
        } else {
            names.emplace_back(L"未命名摄像头");
        }
        devices[i]->Release();
    }
    CoTaskMemFree(devices);
    wchar_t text[128] = {};
    swprintf_s(text, L"已发现 %u 个本地摄像头", count);
    lastMessage_ = text;
    return names;
}

bool MediaSource::StartCamera(UINT index)
{
    Stop();
    ComPtr<IMFAttributes> enumAttributes;
    HRESULT hr = MFCreateAttributes(enumAttributes.ReleaseAndGetAddressOf(), 1);
    if (FAILED(hr)) return Fail(L"MFCreateAttributes(camera)", hr);
    enumAttributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                            MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    hr = MFEnumDeviceSources(enumAttributes.Get(), &devices, &count);
    if (FAILED(hr)) return Fail(L"MFEnumDeviceSources", hr);
    if (index >= count) {
        for (UINT32 i = 0; i < count; ++i) devices[i]->Release();
        CoTaskMemFree(devices);
        lastMessage_ = L"摄像头索引无效，请重新刷新设备列表";
        return false;
    }

    wchar_t* friendlyName = nullptr;
    UINT32 length = 0;
    devices[index]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME,
                                        &friendlyName, &length);
    hr = devices[index]->ActivateObject(IID_PPV_ARGS(mediaSource_.ReleaseAndGetAddressOf()));
    for (UINT32 i = 0; i < count; ++i) devices[i]->Release();
    CoTaskMemFree(devices);
    if (FAILED(hr)) {
        if (friendlyName) CoTaskMemFree(friendlyName);
        return Fail(L"IMFActivate::ActivateObject(camera)", hr);
    }

    ComPtr<IMFAttributes> readerAttributes;
    MFCreateAttributes(readerAttributes.ReleaseAndGetAddressOf(), 2);
    readerAttributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    ComPtr<IMFSourceReader> reader;
    hr = MFCreateSourceReaderFromMediaSource(
        mediaSource_.Get(), readerAttributes.Get(), reader.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        if (friendlyName) CoTaskMemFree(friendlyName);
        return Fail(L"MFCreateSourceReaderFromMediaSource(camera)", hr);
    }
    if (!ConfigureReader(std::move(reader))) {
        if (friendlyName) CoTaskMemFree(friendlyName);
        return false;
    }
    camera_ = true;
    loop_ = false;
    sourceName_ = friendlyName ? friendlyName : L"本地摄像头";
    if (friendlyName) CoTaskMemFree(friendlyName);
    lastMessage_ = L"已启动摄像头：" + sourceName_;
    return true;
}

void MediaSource::Stop()
{
    pendingSample_.Reset();
    reader_.Reset();
    if (mediaSource_) mediaSource_->Shutdown();
    mediaSource_.Reset();
    paused_ = false;
    ended_ = false;
    camera_ = false;
    clockStarted_ = false;
    width_ = height_ = 0;
    stride_ = 0;
    frameRate_ = 0.0;
    decodedFrames_ = 0;
    sourceName_.clear();
    lastMessage_ = L"媒体输入已停止";
}

void MediaSource::TogglePause()
{
    if (!reader_) return;
    paused_ = !paused_;
    if (!paused_) {
        clockStarted_ = false;
        pendingSample_.Reset();
    }
    lastMessage_ = paused_ ? L"视频已暂停" : L"视频继续播放";
}

bool MediaSource::SeekToStart()
{
    PROPVARIANT position;
    PropVariantInit(&position);
    position.vt = VT_I8;
    position.hVal.QuadPart = 0;
    const HRESULT hr = reader_->SetCurrentPosition(GUID_NULL, position);
    PropVariantClear(&position);
    if (FAILED(hr)) return Fail(L"IMFSourceReader::SetCurrentPosition", hr);
    reader_->Flush(kVideoStream);
    pendingSample_.Reset();
    clockStarted_ = false;
    ended_ = false;
    return true;
}

bool MediaSource::CopySample(IMFSample* sample, LONGLONG timestamp, VideoFrame& frame)
{
    ComPtr<IMFMediaBuffer> buffer;
    HRESULT hr = sample->ConvertToContiguousBuffer(buffer.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return Fail(L"IMFSample::ConvertToContiguousBuffer", hr);

    BYTE* data = nullptr;
    DWORD maximum = 0;
    DWORD current = 0;
    hr = buffer->Lock(&data, &maximum, &current);
    if (FAILED(hr)) return Fail(L"IMFMediaBuffer::Lock", hr);

    const UINT destinationStride = width_ * 4;
    frame.width = width_;
    frame.height = height_;
    frame.stride = destinationStride;
    frame.timestamp100ns = timestamp;
    frame.bgra.resize(static_cast<size_t>(destinationStride) * height_);
    const LONG sourceStride = stride_ == 0 ? static_cast<LONG>(destinationStride) : stride_;
    const UINT absoluteStride = static_cast<UINT>(sourceStride < 0 ? -sourceStride : sourceStride);
    for (UINT y = 0; y < height_; ++y) {
        const UINT sourceY = sourceStride < 0 ? (height_ - 1 - y) : y;
        const size_t sourceOffset = static_cast<size_t>(sourceY) * absoluteStride;
        if (sourceOffset + destinationStride > current) break;
        std::memcpy(frame.bgra.data() + static_cast<size_t>(y) * destinationStride,
                    data + sourceOffset, destinationStride);
    }
    buffer->Unlock();
    ++decodedFrames_;
    return true;
}

bool MediaSource::Tick(VideoFrame& frame)
{
    if (!reader_ || paused_ || ended_) return false;
    if (!pendingSample_) {
        DWORD streamIndex = 0;
        DWORD flags = 0;
        LONGLONG timestamp = 0;
        HRESULT hr = reader_->ReadSample(kVideoStream, 0,
                                         &streamIndex, &flags, &timestamp,
                                         pendingSample_.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return Fail(L"IMFSourceReader::ReadSample", hr);
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
            if (!RefreshFormat()) return false;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            if (loop_ && !camera_) return SeekToStart() && false;
            ended_ = true;
            lastMessage_ = L"视频播放完成";
            return false;
        }
        if (!pendingSample_) return false;
        pendingTimestamp100ns_ = timestamp;
        if (!clockStarted_) {
            clockStarted_ = true;
            clockStartMs_ = GetTickCount64();
            mediaStart100ns_ = timestamp;
        }
    }

    if (!camera_) {
        const LONGLONG relative100ns = std::max<LONGLONG>(0, pendingTimestamp100ns_ - mediaStart100ns_);
        const ULONGLONG targetMs = static_cast<ULONGLONG>(relative100ns / 10000);
        if (GetTickCount64() - clockStartMs_ < targetMs) return false;
    }
    ComPtr<IMFSample> sample = std::move(pendingSample_);
    return CopySample(sample.Get(), pendingTimestamp100ns_, frame);
}
