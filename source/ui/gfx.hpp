#pragma once

// Desenho do EXP VITA sobre o SDL2: retângulos arredondados, brilho de foco,
// texto com a fonte Inter (em cache), ícones brancos tingidos na hora,
// imagens PNG, o fundo e QR codes. O mesmo código desenha na tela do Vita e,
// no PC, numa janela ou numa imagem para conferir o visual.

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>

#include <pthread.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <map>
#include <unordered_map>
#include <string>
#include <vector>

namespace ui {

struct Color {
    uint8_t r = 255, g = 255, b = 255, a = 255;
    Color withAlpha(uint8_t alpha) const { return Color{r, g, b, alpha}; }
    Color fade(float factor) const
    {
        return Color{r, g, b, static_cast<uint8_t>(a * factor)};
    }
};

constexpr Color rgb(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255)
{
    return Color{r, g, b, a};
}

enum class Weight { Light, Regular, SemiBold };
enum class Align { Left, Center, Right };

struct Font {
    int size = 18;
    Weight weight = Weight::Regular;
};

class Gfx {
public:
    static constexpr int Width = 960;
    static constexpr int Height = 544;

    bool init(SDL_Renderer *renderer, std::string &error);
    void shutdown();
    // Called once a frame, after drawing: drops text not drawn for a while.
    void endFrame();

    void clear();
    void background();

    void rect(float x, float y, float w, float h, Color color);
    void round(float x, float y, float w, float h, float radius, Color color);
    // A rounded outline of the given thickness.
    void outline(float x, float y, float w, float h, float radius, float thickness,
                 Color color);
    // A soft light around a box, for what has the focus.
    void glow(float x, float y, float w, float h, float radius, Color color,
              float spread);
    // A horizontal bar: track and the part done (0..1).
    void bar(float x, float y, float w, float h, float part, Color track, Color fill);

    // Draws text and returns its width. maxWidth > 0 cuts it with "…".
    int text(const std::string &value, float x, float y, Font font, Color color,
             Align align = Align::Left, int maxWidth = 0);
    int textWidth(const std::string &value, Font font);
    int lineHeight(Font font);
    std::string fit(const std::string &value, Font font, int maxWidth);
    // Lines of at most maxWidth, breaking between words.
    std::vector<std::string> wrap(const std::string &value, Font font, int maxWidth);
    // Draws wrapped text, at most maxLines, and returns the height used.
    int paragraph(const std::string &value, float x, float y, Font font, Color color,
                  int maxWidth, int maxLines = 99, float spacing = 1.35f);

    void icon(const std::string &name, float x, float y, float size, Color color);
    // A PNG from the assets, drawn at w x h (0 keeps its size).
    void image(const std::string &name, float x, float y, float w = 0, float h = 0,
               uint8_t alpha = 255);
    SDL_Point imageSize(const std::string &name);

    void qr(const std::string &textToEncode, float x, float y, float size);

    // GPU draw calls in the last whole frame (each is costly on the Vita).
    unsigned drawCalls() const { return lastDraws_; }

    // Draws every letter the app uses into the font's atlas now, at start.
    // A letter first drawn mid-screen means a texture update while the GPU
    // is busy, which makes the Vita wait: that is a stutter.
    void warmUp(Font font, const std::string &letters);

    // A wallpaper from any image file (PNG, JPG or BMP), cut to fill the
    // screen. False, with error set, when it cannot be used.
    bool setWallpaper(const std::string &path, std::string &error);
    void clearWallpaper();
    bool hasWallpaper() const { return wallpaper_ != nullptr; }

    // A picture from any file, made small (at most size x size) on a thread
    // of its own: nullptr until it is ready, so lists never wait for the
    // memory card. Drawn with drawPicture.
    SDL_Texture *picture(const std::string &path, int size, int &w, int &h);
    void drawPicture(SDL_Texture *texture, float x, float y, float w, float h,
                     uint8_t alpha = 255);

    SDL_Renderer *renderer() const { return renderer_; }
    // The renderer SDL is using ("VITA gxm" is the Vita's own GPU path).
    std::string rendererName() const;

private:
    // Text is drawn from an atlas: each letter is drawn once into one
    // texture per font, and a line becomes one batch of quads. Making a
    // texture for every new string is slow on the Vita's GPU.
    struct Glyph {
        SDL_Rect src{0, 0, 0, 0};
        int advance = 0;
    };
    struct Atlas {
        SDL_Texture *texture = nullptr;
        int size = 512;
        int x = 0, y = 0, row = 0;
        std::unordered_map<uint32_t, Glyph> glyphs;
    };
    struct Picture {
        SDL_Texture *texture = nullptr;
        int w = 0, h = 0;
    };

    TTF_Font *font(Font font);
    const Glyph &glyph(Font font, uint32_t codepoint, Atlas *&atlas);
    Atlas &atlasFor(Font font);
    Picture *picture(const std::string &path);
    void startLoader();
    void stopLoader();
    static void *loaderLoop(void *self);
    void takeLoaded();
    SDL_Texture *makeDisc(int size);
    // Shapes made of textured quads, sent to the GPU in one call.
    void addQuad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                 SDL_Color color);
    void addRound(float x, float y, float w, float h, float radius, Color color);
    void flushShapes(SDL_Texture *texture);
    std::vector<SDL_Vertex> shapeVertices_;
    std::vector<int> shapeIndices_;
    SDL_Texture *ring(int radius, int thickness);
    SDL_Texture *makeBackground();

    SDL_Renderer *renderer_ = nullptr;
    SDL_Texture *disc_ = nullptr;
    SDL_Texture *background_ = nullptr;
    std::map<int, TTF_Font *> fonts_;
    std::map<int, Atlas> atlases_;
    std::vector<SDL_Vertex> vertices_;
    std::vector<int> indices_;
    std::map<std::string, Picture> pictures_;
    std::map<int, SDL_Texture *> rings_;
    SDL_Texture *wallpaper_ = nullptr;

    struct Loaded {
        std::string key;
        std::vector<uint8_t> pixels; // RGBA
        int w = 0, h = 0;
    };
    struct Thumb {
        SDL_Texture *texture = nullptr;
        int w = 0, h = 0;
        unsigned lastUsed = 0;
        bool pending = false;
    };
    std::map<std::string, Thumb> thumbs_;
    std::mutex loadMutex_;
    std::deque<std::pair<std::string, int>> loadQueue_;
    std::vector<Loaded> loaded_;
    pthread_t loader_{};
    bool loaderRunning_ = false;
    std::atomic<bool> loaderStop_{false};
    // Measuring text is slow on the Vita: widths, cut lines and wrapped
    // paragraphs are worked out once and kept.
    std::unordered_map<std::string, int> widths_;
    std::unordered_map<std::string, std::string> fits_;
    std::unordered_map<std::string, std::vector<std::string>> wraps_;
    int measure(const std::string &value, Font font);
    unsigned frame_ = 0;
    unsigned draws_ = 0, lastDraws_ = 0;

    std::string qrText_;
    std::vector<bool> qrModules_;
    int qrSize_ = 0;
    SDL_Texture *qrTexture_ = nullptr; // the code, one pixel per module
};

// The palette, close to the PS5's: deep blue, white text, a bright blue for
// what is chosen.
namespace palette {
constexpr Color Text = rgb(244, 247, 252);
constexpr Color Muted = rgb(160, 176, 204);
constexpr Color Faint = rgb(102, 120, 152);
constexpr Color Accent = rgb(64, 156, 255);
constexpr Color AccentSoft = rgb(64, 156, 255, 60);
constexpr Color Good = rgb(76, 205, 134);
constexpr Color Warn = rgb(255, 184, 77);
constexpr Color Bad = rgb(255, 99, 99);
constexpr Color Card = rgb(255, 255, 255, 18);
constexpr Color CardHover = rgb(255, 255, 255, 36);
constexpr Color Line = rgb(255, 255, 255, 26);
constexpr Color Panel = rgb(10, 22, 44, 245);
constexpr Color Shade = rgb(2, 6, 14, 170);
} // namespace palette

} // namespace ui
