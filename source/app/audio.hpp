#pragma once

// The audio player: MP3, FLAC, WAV and OGG (dr_libs and stb_vorbis), out
// through SDL's audio. A folder is the playlist; it goes on playing while
// the other screens are used. Decoding happens in SDL's audio callback, a
// little at a time.

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace audio {

bool isAudio(const std::string &name); // by extension: mp3 flac wav ogg

class Decoder;

class Player {
public:
    Player();
    ~Player();

    // Plays list[index]; the rest of the list follows.
    bool play(const std::vector<std::string> &list, int index, std::string &error);
    void toggle(); // pause / go on
    void stop();
    void next();
    void previous(); // back to the start, or the track before when near it
    void seek(double seconds); // forward (or back, negative)

    bool active() const;  // a track is loaded (playing or paused)
    bool paused() const;
    std::string current() const;
    int index() const;
    int count() const;
    double position() const; // seconds
    double duration() const; // seconds, < 0 when not known without reading the whole file

    // Called each frame: moves to the next track when one ends.
    void update();
    std::string lastError() const;

private:
    bool open(int index, std::string &error);
    void close();
    static void callback(void *self, uint8_t *stream, int length);

    mutable std::mutex mutex_;
    std::vector<std::string> list_;
    int index_ = -1;
    std::unique_ptr<Decoder> decoder_;
    uint32_t device_ = 0;
    bool paused_ = false;
    bool ended_ = false;
    uint64_t frame_ = 0; // frames played of this track
    int rate_ = 0;
    // An MP3's length is only known by reading it through: a thread counts
    // it while the track plays, and puts it here (0 until then).
    std::shared_ptr<std::atomic<uint64_t>> counted_;
    std::string error_;
};

} // namespace audio
