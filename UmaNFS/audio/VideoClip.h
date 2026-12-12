// Uma Studio per-camera video overlay (Blender's camera Background Images with a movie; docs/navyki/camera_overlays.md).
// A video file from <game>\UmaStudio\video decoded by Windows Media Foundation (as the audio track) on a worker thread:
// the game thread asks for a time each frame (Want), the worker seeks back / far ahead or reads forward to the frame
// that covers it; the newest frame goes into a D3D9 texture on the game thread (Texture). Its own sound is not used.
// Shared code: no game addresses.
#pragma once
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct IDirect3DDevice9;
struct IDirect3DTexture9;

namespace audio {

class VideoClip {
public:
    explicit VideoClip(const std::string& path);
    ~VideoClip();
    const std::string& Path() const { return path_; }
    bool Ready() const { return ready_; }      // opened: size, length, fps known
    const std::string& Error() const { return error_; }
    float Length() const { return length_; }   // seconds
    float Fps() const { return fps_; }
    int Width() const { return w_; }
    int Height() const { return h_; }
    // the video time (s) to show; the worker decodes towards it
    void Want(float t);
    // the texture with the newest decoded frame (game thread; nullptr before the first one)
    IDirect3DTexture9* Texture(IDirect3DDevice9* dev);
    float ShownTime() const { return shownT_; }
    // tests (tests/videotest): a copy of the newest decoded frame (BGRA, Width x Height) and its time; false if none
    bool CopyFrame(std::vector<unsigned>& out, float& t) {
        std::lock_guard<std::mutex> l(m_);
        if (frame_.empty()) return false;
        out = frame_; t = frameT_;
        return true;
    }

private:
    void Run();
    std::string path_, error_;
    std::atomic<bool> ready_{false}, quit_{false};
    float length_ = 0, fps_ = 30;
    int w_ = 0, h_ = 0;
    std::thread worker_;
    std::mutex m_;
    std::condition_variable cv_;
    float want_ = 0; bool wantNew_ = false;
    std::vector<unsigned> frame_;  // decoded BGRA, w_ x h_, top-down
    float frameT_ = -1; bool frameNew_ = false;
    float shownT_ = -1;
    IDirect3DTexture9* tex_ = nullptr;
};

// the video files in a folder (names only: mp4 mov m4v wmv avi mkv webm)
std::vector<std::string> ListVideo(const std::string& dir);

}  // namespace audio
