// Waternoose startup. Only the game presenter displays frames.
#include "xenia/app/opening.h"

#include <algorithm>
#include <cstring>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

#include "xenia/base/platform_win.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmsystem.h>
#include <wrl/client.h>
#include "ArcadiaRenderer.h"

#include "xenia/apu/apu_flags.h"
#include "xenia/base/filesystem.h"
#include "xenia/base/logging.h"
#include "xenia/base/string.h"
#include "xenia/base/opening.h"
#include "xenia/hid/input_system.h"
#include "xenia/ui/imgui_dialog.h"
#include "xenia/ui/imgui_drawer.h"

#include "xenia/private_tv/session.h"
namespace xe::app {
namespace {
using Microsoft::WRL::ComPtr;
using Bytes = std::vector<uint8_t>;
using Path = std::filesystem::path;
struct Picture {
  UINT32 width, height;
  uint64_t ms;
  Bytes rgba;
};

// Decode the two short stereo tracks before starting the presentation clock.
// Keep at most four decoded video frames in flight, regardless of game speed.
class Movies {
 public:
  std::atomic<bool> failed{false};
  Bytes pcm;
  uint64_t duration = 0;

  void Start(Path first, Path second) {
    worker_ = std::thread([this, first, second] {
      HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
      if (FAILED(hr)) { failed = true; return; }
      if (SUCCEEDED(MFStartup(MF_VERSION))) {
        if (!Decode(first, second)) failed = true;
        MFShutdown();
      } else {
        failed = true;
      }
      CoUninitialize();
    });
  }
  ~Movies() {
    {
      std::lock_guard lock(mutex_);
      stop_ = true;
    }
    space_.notify_one();
    if (worker_.joinable()) worker_.join();
  }
  bool Pop(uint64_t now, Picture& frame) {
    std::lock_guard lock(mutex_);
    bool changed = false;
    while (!queue_.empty() && queue_.front().ms <= now) {
      frame = std::move(queue_.front());
      queue_.pop_front();
      changed = true;
    }
    if (changed) space_.notify_one();
    return changed;
  }

 private:
  bool Decode(const Path& first, const Path& second) {
    std::error_code ec;
    bool arcadia = !first.empty() && std::filesystem::is_regular_file(first, ec);
    if (arcadia && !Read(first, true, 0)) return false;
    if (!Read(second, true, arcadia ? 4000 : 0)) return false;
    duration = arcadia ? 9000 : 5000;
    pcm.resize(size_t(duration) * 192);
    arcadia_intro::Renderer renderer;
    if (arcadia && renderer.start(first, arcadia_intro::PowerOn, &arcadia_intro::Waternoose)) {
      for (unsigned f = 0; f < 270; ++f) {
        Picture picture{1280, 720, f * 1000 / 30, Bytes(1280 * 720 * 4)};
        if (!renderer.draw(f, picture.rgba.data())) return false;
        std::unique_lock lock(mutex_);
        space_.wait(lock, [this] { return stop_ || queue_.size() < 4; });
        if (stop_) return true;
        queue_.push_back(std::move(picture));
      }
      return true;
    }
    if (arcadia && !Read(first, false, 0)) return false;
    return Read(second, false, arcadia ? 4000 : 0);
  }
  bool Read(const Path& path, bool audio, uint64_t base) {
    ComPtr<IMFAttributes> attr;
    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFMediaType> type;
    DWORD stream = audio ? MF_SOURCE_READER_FIRST_AUDIO_STREAM : MF_SOURCE_READER_FIRST_VIDEO_STREAM;
    if (FAILED(MFCreateAttributes(&attr, 1)) ||
        FAILED(attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE)) ||
        FAILED(MFCreateSourceReaderFromURL(path.c_str(), attr.Get(), &reader)) ||
        FAILED(reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE)) ||
        FAILED(reader->SetStreamSelection(stream, TRUE)) ||
        FAILED(MFCreateMediaType(&type))) return false;
    type->SetGUID(MF_MT_MAJOR_TYPE, audio ? MFMediaType_Audio : MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, audio ? MFAudioFormat_PCM : MFVideoFormat_RGB32);
    if (audio) {
      type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
      type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
      type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    }
    if (FAILED(reader->SetCurrentMediaType(stream, nullptr, type.Get()))) return false;
    UINT32 w = 0, h = 0;
    LONG stride = 0;
    auto check_layout = [&]() {
      ComPtr<IMFMediaType> actual;
      GUID format{};
      if (FAILED(reader->GetCurrentMediaType(stream, &actual)) ||
          FAILED(actual->GetGUID(MF_MT_SUBTYPE, &format)) || format != MFVideoFormat_RGB32 ||
          FAILED(MFGetAttributeSize(actual.Get(), MF_MT_FRAME_SIZE, &w, &h)) ||
          !w || !h || w > 1920 || h > 1080) return false;
      stride = static_cast<LONG>(MFGetAttributeUINT32(actual.Get(), MF_MT_DEFAULT_STRIDE, w * 4));
      return stride == LONG(w * 4) || stride == -LONG(w * 4);
    };
    if (!audio && !check_layout()) return false;
    const UINT32 visible_width = w, visible_height = h;
    if (audio) pcm.resize(size_t(base) * 192);
    LONGLONG initial = 0;
    bool seen = false;
    for (;;) {
      DWORD flags = 0;
      LONGLONG pts = 0;
      ComPtr<IMFSample> sample;
      if (FAILED(reader->ReadSample(stream, 0, nullptr, &flags, &pts, &sample)) ||
          (flags & MF_SOURCE_READERF_ERROR)) return false;
      // Windows can announce a stride change along with the very first sample.
      if (!audio && (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) &&
          !check_layout()) return false;
      if (!audio && (w != visible_width || h < visible_height ||
                     h - visible_height >= 16)) return false;
      if (!sample) {
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return seen;
        continue;
      }
      if (!seen) initial = pts;
      uint64_t ms = base + uint64_t(std::max<LONGLONG>(0, pts - initial) / 10000);
      seen = true;
      ComPtr<IMFMediaBuffer> buffer;
      BYTE* ptr = nullptr;
      DWORD bytes = 0;
      if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) ||
          FAILED(buffer->Lock(&ptr, nullptr, &bytes))) return false;
      if (audio) {
        if (pcm.size() + bytes > 192 * 10500) { buffer->Unlock(); return false; }
        pcm.insert(pcm.end(), ptr, ptr + bytes);
        buffer->Unlock();
      } else {
        // H.264 pads 756 rows to 768. Upload only the visible rectangle.
        if (bytes < w * visible_height * 4) { buffer->Unlock(); return false; }
        Picture picture{w, visible_height, ms, Bytes(w * visible_height * 4)};
        for (UINT32 y = 0; y < visible_height; ++y) {
          auto* src = ptr + (stride < 0 ? std::min<UINT32>(h, bytes / (w * 4)) - 1 - y : y) * w * 4;
          auto* dst = picture.rgba.data() + y * w * 4;
          for (UINT32 x = 0; x < w * 4; x += 4) {
            dst[x] = src[x+2]; dst[x+1] = src[x+1];
            dst[x+2] = src[x]; dst[x+3] = 255;
          }
        }
        buffer->Unlock();
        std::unique_lock lock(mutex_);
        space_.wait(lock, [this] { return stop_ || queue_.size() < 4; });
        if (stop_) return true;
        queue_.push_back(std::move(picture));
      }
      if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return true;
    }
  }
  std::mutex mutex_;
  std::condition_variable space_;
  std::deque<Picture> queue_;
  bool stop_ = false;
  std::thread worker_;
};

class Opening final : public ui::ImGuiDialog {
 public:
  Opening(ui::ImGuiDrawer* drawer, hid::InputSystem* input, const Path& video)
      : ImGuiDialog(drawer), input_(input) {
    XELOGI("Opening scheduled (private TV: {})", tv5::enabled());
    opening::awaiting_frame = true;
    opening::active = true;
    input_->AddUIInputBlocker();
    movies_.Start(std::filesystem::path(xe::to_utf16(opening::power_on)), video);
  }
  ~Opening() override {
    if (sound_) {
      waveOutReset(sound_);
      waveOutUnprepareHeader(sound_, &header_, sizeof(header_));
      waveOutClose(sound_);
    }
    input_->RemoveUIInputBlocker();
    XELOGI("Opening released (playback started: {})", start_ != 0);
    opening::awaiting_frame = false;
    opening::active = false;
  }

 private:
  tv5::movie_audio private_audio_;
  void Play() {
    auto& pcm = movies_.pcm;
    uint32_t volume = std::min<uint32_t>(cvars::volume, 100);
    if (!volume || pcm.empty()) return;
    if (tv5::enabled()) {
      private_audio_.start(pcm.data(), pcm.size(), int(volume));
      return;
    }
    for (size_t i = 0; i < pcm.size(); i += 2) {
      int16_t v;
      std::memcpy(&v, pcm.data() + i, 2);
      v = int16_t(int(v) * int(volume) / 100);
      std::memcpy(pcm.data() + i, &v, 2);
    }
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0};
    header_.lpData = reinterpret_cast<char*>(pcm.data());
    header_.dwBufferLength = DWORD(pcm.size());
    if (waveOutOpen(&sound_, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) ||
        waveOutPrepareHeader(sound_, &header_, sizeof(header_)) ||
        waveOutWrite(sound_, &header_, sizeof(header_))) {
      XELOGW("Opening soundtrack unavailable");
    }
  }

  void OnDraw(ImGuiIO& io) override {
    uint64_t now = GetTickCount64();
    bool down = ImGui::IsKeyDown(ImGuiKey_Escape) || ImGui::IsKeyDown(ImGuiKey_Enter);
    for (uint32_t i = 0; i < XUserMaxUserCount; ++i) {
      hid::X_INPUT_STATE pad{};
      if (input_->GetStateForUI(i, 1, &pad) == X_ERROR_SUCCESS) {
        down |= (pad.gamepad.buttons & (hid::X_INPUT_GAMEPAD_START | hid::X_INPUT_GAMEPAD_A)) != 0;
      }
    }
    // Never skip on the same press that launched the game.
    if (!down && now - entered_ > 180) ready_ = true;
    if (ready_ && down) {
      opening::awaiting_frame = false;
      XELOGI("Opening skipped");
      Close();
      return;
    }
    if (movies_.failed || (!start_ && now - entered_ > 6000)) {
      XELOGW("Opening unavailable, continuing to game");
      Close();
      return;
    }
    uint64_t elapsed = start_ ? now - start_ : 0;
    if (start_ && elapsed >= movies_.duration) {
      XELOGI("Opening complete at {} ms", elapsed);
      Close();
      return;
    }
    auto* layer = ImGui::GetForegroundDrawList();
    layer->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32_BLACK);
    if (!start_ && opening::cover && now - entered_ < 3800 &&
        IsWindowVisible(reinterpret_cast<HWND>(opening::cover))) return;
    Picture picture{};
    if (movies_.Pop(elapsed, picture)) {
      auto* renderer = imgui_drawer()->opening_renderer();
      if (!texture_ || width_ != picture.width || height_ != picture.height ||
          !renderer->UpdateTexture(texture_.get(), 0, 0, width_, height_,
                                   picture.rgba.data(), size_t(width_) * 4)) {
        width_ = picture.width;
        height_ = picture.height;
        texture_ = renderer->CreateTexture(width_, height_, ui::ImmediateTextureFilter::kLinear,
                                           false, picture.rgba.data());
        if (!texture_) { XELOGW("Opening texture unavailable"); Close(); return; }
        XELOGI("Opening video {}x{} at {} ms", width_, height_, elapsed);
      }
      if (!start_) {
        opening::awaiting_frame = false;
        Play();
        start_ = GetTickCount64();
      }
    }
    if (!texture_) return;
    float scale = std::min(io.DisplaySize.x / float(width_), io.DisplaySize.y / float(height_));
    ImVec2 origin((io.DisplaySize.x - width_ * scale) * .5f,
                  (io.DisplaySize.y - height_ * scale) * .5f);
    layer->AddImage(reinterpret_cast<ImTextureID>(texture_.get()), origin,
                    ImVec2(io.DisplaySize.x - origin.x, io.DisplaySize.y - origin.y));
  }
  Movies movies_;
  hid::InputSystem* input_;
  std::unique_ptr<ui::ImmediateTexture> texture_;
  UINT32 width_ = 0, height_ = 0;
  HWAVEOUT sound_ = nullptr;
  WAVEHDR header_{};
  uint64_t entered_ = GetTickCount64(), start_ = 0;
  bool ready_ = false;
};
}  // namespace

void StartOpening(ui::ImGuiDrawer* drawer, hid::InputSystem* input) {
  if (!drawer || !input || !drawer->opening_renderer() || opening::active) return;
  Path video = xe::filesystem::GetExecutableFolder() / "data" / "waternoose.mp4";
  std::error_code ec;
  if (std::filesystem::is_regular_file(video, ec)) new Opening(drawer, input, video);
}
}  // namespace xe::app
