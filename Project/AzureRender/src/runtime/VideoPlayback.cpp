#include "runtime/VideoPlayback.hpp"
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <string_view>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#endif

namespace azurerender {
namespace {
#ifdef _WIN32
using Microsoft::WRL::ComPtr;
void check(HRESULT result) {
    if (FAILED(result)) throw std::runtime_error("Video decoder error " + std::to_string(static_cast<unsigned>(result)));
}

struct MediaSession {
    MediaSession() {
        check(CoInitializeEx(nullptr,COINIT_MULTITHREADED));
        const auto result = MFStartup(MF_VERSION);
        if (FAILED(result)) CoUninitialize();
        check(result);
    }
    ~MediaSession() { MFShutdown(); CoUninitialize(); }
};

class Source {
    static constexpr DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    ComPtr<IMFSourceReader> reader_;
    UINT32 width_ = 0, height_ = 0;
    LONG stride_ = 0;
    LONGLONG first_ = 0;
    bool started_ = false, eof_ = false;
public:
    explicit Source(const std::filesystem::path& path) {
        ComPtr<IMFByteStream> file;
        check(MFCreateFile(MF_ACCESSMODE_READ,MF_OPENMODE_FAIL_IF_NOT_EXIST,MF_FILEFLAGS_NONE,path.c_str(),&file));
        ComPtr<IMFAttributes> options;
        check(MFCreateAttributes(&options,1));
        check(options->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING,TRUE));
        check(MFCreateSourceReaderFromByteStream(file.Get(),options.Get(),&reader_));
        check(reader_->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS),FALSE));
        check(reader_->SetStreamSelection(stream,TRUE));
        ComPtr<IMFMediaType> type;
        check(reader_->GetNativeMediaType(stream,0,&type));
        check(MFGetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,&width_,&height_));
        if (!width_ || !height_ || width_ > 4096 || height_ > 4096 || width_*height_ > 3840*2160)
            throw std::invalid_argument("Video exceeds the decoded frame budget");
        type.Reset();
        check(MFCreateMediaType(&type));
        check(type->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video));
        check(type->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_RGB32));
        check(reader_->SetCurrentMediaType(stream,nullptr,type.Get()));
        type.Reset();
        check(reader_->GetCurrentMediaType(stream,&type));
        UINT32 w=0,h=0;
        check(MFGetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,&w,&h));
        if (w!=width_ || h!=height_) throw std::runtime_error("Unsupported video conversion size");
        UINT32 raw = 0;
        if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE,&raw))) stride_ = static_cast<LONG>(raw);
        else check(MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1,width_,&stride_));
        const auto pitch = std::abs(static_cast<long long>(stride_));
        if (pitch < width_*4 || pitch > 32768) throw std::runtime_error("Unsupported video stride");
    }

    bool next(VideoPlayback::Frame& frame) {
        for (unsigned empty=0; !eof_; ++empty) {
            if (empty > 64) throw std::runtime_error("Too many empty video samples");
            DWORD flags = 0;
            LONGLONG timestamp = 0;
            ComPtr<IMFSample> sample;
            check(reader_->ReadSample(stream,0,nullptr,&flags,&timestamp,&sample));
            if (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED))
                throw std::runtime_error("Video decode failed or changed format");
            eof_ = (flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0;
            if (!sample) continue;
            if (!started_) { first_=timestamp; started_=true; }
            LONGLONG duration = 0;
            if (FAILED(sample->GetSampleDuration(&duration)) || duration<=0) duration=333333;
            frame.timestamp = (static_cast<double>(timestamp) - static_cast<double>(first_)) / 1e7;
            frame.duration = std::min(10.,static_cast<double>(duration)/1e7);
            if (frame.timestamp < 0 || frame.timestamp > 7200)
                throw std::runtime_error("Video timestamp outside supported duration");
            frame.width = static_cast<int>(width_);
            frame.height = static_cast<int>(height_);
            frame.pixels.resize(std::size_t(width_)*height_*4);
            ComPtr<IMFMediaBuffer> buffer;
            check(sample->ConvertToContiguousBuffer(&buffer));
            DWORD size=0;
            BYTE* data=nullptr;
            check(buffer->Lock(&data,nullptr,&size));
            if (size < std::size_t(std::abs(stride_))*height_) {
                buffer->Unlock();
                throw std::runtime_error("Truncated video sample");
            }
            auto* dst = frame.pixels.data();
            for (UINT32 y=0; y<height_; ++y) {
                const auto row = stride_ < 0 ? height_-1-y : y;
                const BYTE* src = data + std::size_t(row)*std::abs(stride_);
                for (UINT32 x=0; x<width_; ++x, src+=4, dst+=4) {
                    dst[0]=src[2]; dst[1]=src[1]; dst[2]=src[0]; dst[3]=255;
                }
            }
            check(buffer->Unlock());
            return true;
        }
        return false;
    }
};
#endif
}

struct VideoPlayback::Impl {
    std::mutex mutex;
    std::condition_variable room;
    std::deque<Frame> queue;
    std::string failure;
    bool exit=false, done=false;
    bool paused=false, started=false, ended=false;
    double position=0, lastEnd=0;
    std::thread worker;

    explicit Impl(const std::filesystem::path& file) {
#ifdef _WIN32
        if (!std::filesystem::is_regular_file(file) || std::filesystem::file_size(file)>4ULL*1024*1024*1024)
            throw std::invalid_argument("Video must be a local file up to 4 GiB");
        char header[12]{};
        std::ifstream input(file, std::ios::binary);
        if (!input.read(header,12) || std::string_view(header+4,4)!="ftyp")
            throw std::invalid_argument("Expected a local MP4 file");
        worker = std::thread([this, path=std::filesystem::absolute(file)] {
            try {
                MediaSession media;
                Source source(path);
                double previous=-1;
                for (;;) {
                    {
                        std::unique_lock lock(mutex);
                        room.wait(lock,[&] { return exit || queue.size()<3; });
                        if (exit) return;
                    }
                    Frame frame;
                    if (!source.next(frame)) break;
                    if (frame.timestamp < previous) throw std::runtime_error("Non-monotonic video timestamps");
                    previous = frame.timestamp;
                    std::lock_guard lock(mutex);
                    queue.push_back(std::move(frame));
                }
                if (previous<0) throw std::runtime_error("Video has no frames");
                std::lock_guard lock(mutex);
                done=true;
            } catch (const std::exception& error) {
                std::lock_guard lock(mutex);
                failure=error.what();
            }
        });
#else
        (void)file;
        throw std::runtime_error("No platform video decoder available");
#endif
    }
    ~Impl() {
        { std::lock_guard lock(mutex); exit=true; }
        room.notify_one();
        if (worker.joinable()) worker.join();
    }
};

VideoPlayback::VideoPlayback(const std::filesystem::path& file):impl_(std::make_unique<Impl>(file)) {}
VideoPlayback::~VideoPlayback() = default;
void VideoPlayback::pause(bool value) { impl_->paused=value; }
std::optional<VideoPlayback::Frame> VideoPlayback::update(double delta) {
    if (!(delta>=0 && std::isfinite(delta))) throw std::invalid_argument("Invalid video delta");
    auto& v=*impl_;
    std::unique_lock lock(v.mutex);
    if (v.paused || v.ended || !v.failure.empty()) return {};
    if (v.started) v.position += delta;
    std::optional<Frame> result;
    while (!v.queue.empty() && v.queue.front().timestamp <= v.position+1.e-6) {
        result.emplace(std::move(v.queue.front()));
        v.queue.pop_front();
        v.started=true;
        v.lastEnd=result->timestamp+result->duration;
    }
    if (!result && v.done && v.queue.empty() && v.position>=v.lastEnd) v.ended=true;
    lock.unlock();
    if (result) v.room.notify_one();
    return result;
}
std::string VideoPlayback::state() const {
    auto& v=*impl_;
    std::lock_guard lock(v.mutex);
    if (!v.failure.empty()) return "failed";
    return v.ended ? "ended" : v.paused ? "paused" : v.started ? "playing" : "opening";
}
std::string VideoPlayback::error() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->failure;
}
}
