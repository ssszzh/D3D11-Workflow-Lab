#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

struct VideoFrame
{
    UINT width = 0;
    UINT height = 0;
    UINT stride = 0;
    LONGLONG timestamp100ns = 0;
    std::vector<std::uint8_t> bgra;
};

class MediaSource
{
public:
    MediaSource();
    ~MediaSource();
    MediaSource(const MediaSource&) = delete;
    MediaSource& operator=(const MediaSource&) = delete;

    bool OpenFile(const std::wstring& path, bool loop);
    std::vector<std::wstring> EnumerateCameras();
    bool StartCamera(UINT index);
    void Stop();
    void TogglePause();
    bool Tick(VideoFrame& frame);

    bool IsOpen() const noexcept { return reader_ != nullptr; }
    bool IsPlaying() const noexcept { return reader_ && !paused_ && !ended_; }
    bool IsPaused() const noexcept { return paused_; }
    bool IsCamera() const noexcept { return camera_; }
    UINT Width() const noexcept { return width_; }
    UINT Height() const noexcept { return height_; }
    double FrameRate() const noexcept { return frameRate_; }
    std::uint64_t DecodedFrames() const noexcept { return decodedFrames_; }
    const std::wstring& SourceName() const noexcept { return sourceName_; }
    const std::wstring& LastMessage() const noexcept { return lastMessage_; }

private:
    bool CreateReaderFromUrl(const std::wstring& path);
    bool ConfigureReader(Microsoft::WRL::ComPtr<IMFSourceReader> reader);
    bool RefreshFormat();
    bool SeekToStart();
    bool CopySample(IMFSample* sample, LONGLONG timestamp, VideoFrame& frame);
    bool Fail(const wchar_t* operation, HRESULT hr);

    bool comInitialized_ = false;
    bool mfInitialized_ = false;
    bool camera_ = false;
    bool paused_ = false;
    bool ended_ = false;
    bool loop_ = false;
    bool clockStarted_ = false;
    UINT width_ = 0;
    UINT height_ = 0;
    LONG stride_ = 0;
    double frameRate_ = 0.0;
    LONGLONG mediaStart100ns_ = 0;
    LONGLONG pendingTimestamp100ns_ = 0;
    ULONGLONG clockStartMs_ = 0;
    std::uint64_t decodedFrames_ = 0;
    std::wstring sourceName_;
    std::wstring lastMessage_;

    Microsoft::WRL::ComPtr<IMFMediaSource> mediaSource_;
    Microsoft::WRL::ComPtr<IMFSourceReader> reader_;
    Microsoft::WRL::ComPtr<IMFSample> pendingSample_;
};
