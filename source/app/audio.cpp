#include "audio.hpp"

#include <SDL2/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <thread>

#define DR_MP3_IMPLEMENTATION
#define DR_FLAC_IMPLEMENTATION
#define DR_WAV_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-value"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#pragma GCC diagnostic ignored "-Wtype-limits"
#pragma GCC diagnostic ignored "-Wshadow"
#endif
#include "../third_party/dr_libs/dr_mp3.h"
#include "../third_party/dr_libs/dr_flac.h"
#include "../third_party/dr_libs/dr_wav.h"
#undef L
#undef C
#undef R
#include "../third_party/stb/stb_vorbis.c"
#undef L
#undef C
#undef R
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace audio {

namespace {

std::string extension(const std::string &name)
{
    const size_t dot = name.find_last_of('.');
    std::string ext = dot == std::string::npos ? "" : name.substr(dot + 1);
    for (char &c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

} // namespace

bool isAudio(const std::string &name)
{
    const std::string ext = extension(name);
    return ext == "mp3" || ext == "flac" || ext == "wav" || ext == "ogg";
}

// One opened file: 16-bit samples, interleaved.
class Decoder {
public:
    virtual ~Decoder() = default;
    virtual size_t read(int16_t *out, size_t frames) = 0;
    virtual bool seek(uint64_t frame) = 0;
    int channels = 0, rate = 0;
    uint64_t total = 0; // frames, 0 when unknown
};

namespace {

class Mp3 : public Decoder {
public:
    bool open(const std::string &path)
    {
        if (!drmp3_init_file(&mp3_, path.c_str(), nullptr)) return false;
        opened_ = true;
        channels = static_cast<int>(mp3_.channels);
        rate = static_cast<int>(mp3_.sampleRate);
        return true;
    }
    ~Mp3() override
    {
        if (opened_) drmp3_uninit(&mp3_);
    }
    size_t read(int16_t *out, size_t frames) override
    {
        return static_cast<size_t>(drmp3_read_pcm_frames_s16(&mp3_, frames, out));
    }
    bool seek(uint64_t frame) override { return drmp3_seek_to_pcm_frame(&mp3_, frame) != 0; }

private:
    drmp3 mp3_{};
    bool opened_ = false;
};

class Flac : public Decoder {
public:
    bool open(const std::string &path)
    {
        flac_ = drflac_open_file(path.c_str(), nullptr);
        if (flac_ == nullptr) return false;
        channels = flac_->channels;
        rate = static_cast<int>(flac_->sampleRate);
        total = flac_->totalPCMFrameCount;
        return true;
    }
    ~Flac() override
    {
        if (flac_ != nullptr) drflac_close(flac_);
    }
    size_t read(int16_t *out, size_t frames) override
    {
        return static_cast<size_t>(drflac_read_pcm_frames_s16(flac_, frames, out));
    }
    bool seek(uint64_t frame) override { return drflac_seek_to_pcm_frame(flac_, frame) != 0; }

private:
    drflac *flac_ = nullptr;
};

class Wav : public Decoder {
public:
    bool open(const std::string &path)
    {
        if (!drwav_init_file(&wav_, path.c_str(), nullptr)) return false;
        opened_ = true;
        channels = wav_.channels;
        rate = static_cast<int>(wav_.sampleRate);
        total = wav_.totalPCMFrameCount;
        return true;
    }
    ~Wav() override
    {
        if (opened_) drwav_uninit(&wav_);
    }
    size_t read(int16_t *out, size_t frames) override
    {
        return static_cast<size_t>(drwav_read_pcm_frames_s16(&wav_, frames, out));
    }
    bool seek(uint64_t frame) override { return drwav_seek_to_pcm_frame(&wav_, frame) != 0; }

private:
    drwav wav_{};
    bool opened_ = false;
};

class Ogg : public Decoder {
public:
    bool open(const std::string &path)
    {
        int error = 0;
        ogg_ = stb_vorbis_open_filename(path.c_str(), &error, nullptr);
        if (ogg_ == nullptr) return false;
        const stb_vorbis_info info = stb_vorbis_get_info(ogg_);
        channels = info.channels;
        rate = static_cast<int>(info.sample_rate);
        total = stb_vorbis_stream_length_in_samples(ogg_);
        return true;
    }
    ~Ogg() override
    {
        if (ogg_ != nullptr) stb_vorbis_close(ogg_);
    }
    size_t read(int16_t *out, size_t frames) override
    {
        return static_cast<size_t>(
            stb_vorbis_get_samples_short_interleaved(ogg_, channels, out, static_cast<int>(frames * channels)));
    }
    bool seek(uint64_t frame) override { return stb_vorbis_seek(ogg_, static_cast<unsigned>(frame)) != 0; }

private:
    stb_vorbis *ogg_ = nullptr;
};

std::unique_ptr<Decoder> openDecoder(const std::string &path)
{
    const std::string ext = extension(path);
    if (ext == "mp3") {
        std::unique_ptr<Mp3> d(new Mp3());
        if (d->open(path)) return d;
    } else if (ext == "flac") {
        std::unique_ptr<Flac> d(new Flac());
        if (d->open(path)) return d;
    } else if (ext == "wav") {
        std::unique_ptr<Wav> d(new Wav());
        if (d->open(path)) return d;
    } else if (ext == "ogg") {
        std::unique_ptr<Ogg> d(new Ogg());
        if (d->open(path)) return d;
    }
    return nullptr;
}

} // namespace

Player::Player() = default;

Player::~Player()
{
    close();
}

void Player::callback(void *self, uint8_t *stream, int length)
{
    Player &player = *static_cast<Player *>(self);
    std::memset(stream, 0, static_cast<size_t>(length));
    std::lock_guard<std::mutex> lock(player.mutex_);
    Decoder *d = player.decoder_.get();
    if (d == nullptr || player.paused_ || player.ended_) return;
    const size_t frameBytes = sizeof(int16_t) * static_cast<size_t>(d->channels);
    const size_t wanted = static_cast<size_t>(length) / frameBytes;
    size_t got = 0;
    auto *out = reinterpret_cast<int16_t *>(stream);
    while (got < wanted) {
        const size_t n = d->read(out + got * d->channels, wanted - got);
        if (n == 0) {
            player.ended_ = true;
            break;
        }
        got += n;
    }
    player.frame_ += got;
}

void Player::close()
{
    uint32_t device = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        device = device_;
        device_ = 0;
    }
    // Closing waits for the callback, so it is done without the lock.
    if (device != 0) SDL_CloseAudioDevice(device);
    std::lock_guard<std::mutex> lock(mutex_);
    decoder_.reset();
}

bool Player::open(int index, std::string &error)
{
    close();
    if (index < 0 || index >= static_cast<int>(list_.size())) return false;
    if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        error = SDL_GetError();
        return false;
    }
    std::unique_ptr<Decoder> decoder = openDecoder(list_[index]);
    if (!decoder || decoder->channels <= 0 || decoder->rate <= 0) {
        error = "decode";
        return false;
    }
    SDL_AudioSpec want{}, have{};
    want.freq = decoder->rate;
    want.format = AUDIO_S16SYS;
    want.channels = static_cast<Uint8>(std::min(decoder->channels, 8));
    want.samples = 2048;
    want.callback = callback;
    want.userdata = this;
    std::shared_ptr<std::atomic<uint64_t>> counted;
    if (decoder->total == 0 && extension(list_[index]) == "mp3") {
        counted = std::make_shared<std::atomic<uint64_t>>(0);
        const std::string path = list_[index];
        std::thread([counted, path] {
            drmp3 mp3;
            if (drmp3_init_file(&mp3, path.c_str(), nullptr)) {
                counted->store(drmp3_get_pcm_frame_count(&mp3));
                drmp3_uninit(&mp3);
            }
        }).detach();
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        decoder_ = std::move(decoder);
        counted_ = counted;
        index_ = index;
        paused_ = false;
        ended_ = false;
        frame_ = 0;
        rate_ = want.freq;
    }
    // SDL converts rate and channels to what the Vita plays.
    const SDL_AudioDeviceID device = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (device == 0) {
        error = SDL_GetError();
        std::lock_guard<std::mutex> lock(mutex_);
        decoder_.reset();
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        device_ = device;
    }
    SDL_PauseAudioDevice(device, 0);
    return true;
}

bool Player::play(const std::vector<std::string> &list, int index, std::string &error)
{
    list_ = list;
    // A file that will not open is skipped, the next one tried.
    for (int tries = 0; tries < static_cast<int>(list_.size()); ++tries) {
        const int at = (index + tries) % static_cast<int>(list_.size());
        if (open(at, error)) {
            error_.clear();
            return true;
        }
    }
    error_ = error;
    return false;
}

void Player::toggle()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (decoder_) paused_ = !paused_;
}

void Player::stop()
{
    close();
    std::lock_guard<std::mutex> lock(mutex_);
    index_ = -1;
}

void Player::next()
{
    std::string error;
    const int at = index();
    if (at < 0) return;
    if (at + 1 >= count()) {
        stop();
        return;
    }
    if (!open(at + 1, error)) error_ = error;
}

void Player::previous()
{
    std::string error;
    const int at = index();
    if (at < 0) return;
    if (position() > 3 || at == 0) {
        seek(-position());
        return;
    }
    if (!open(at - 1, error)) error_ = error;
}

void Player::seek(double seconds)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!decoder_ || rate_ <= 0) return;
    const double target = std::max(0.0, static_cast<double>(frame_) / rate_ + seconds);
    uint64_t frame = static_cast<uint64_t>(target * rate_);
    if (decoder_->total > 0 && frame >= decoder_->total) frame = decoder_->total - 1;
    if (decoder_->seek(frame)) {
        frame_ = frame;
        ended_ = false;
    }
}

bool Player::active() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return decoder_ != nullptr;
}

bool Player::paused() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return paused_;
}

std::string Player::current() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return index_ >= 0 && index_ < static_cast<int>(list_.size()) ? list_[index_] : "";
}

int Player::index() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return decoder_ ? index_ : -1;
}

int Player::count() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<int>(list_.size());
}

double Player::position() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return rate_ > 0 ? static_cast<double>(frame_) / rate_ : 0;
}

double Player::duration() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!decoder_ || rate_ <= 0) return -1;
    uint64_t total = decoder_->total;
    if (total == 0 && counted_) total = counted_->load();
    return total > 0 ? static_cast<double>(total) / rate_ : -1;
}

void Player::update()
{
    bool ended = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ended = decoder_ && ended_;
    }
    if (ended) next();
}

std::string Player::lastError() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return error_;
}

} // namespace audio
