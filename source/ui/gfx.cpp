#include "gfx.hpp"

#include "platform.hpp"
#include "qrcodegen.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "stb_image.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ui {

namespace {

constexpr int DiscSize = 128;

void setColor(SDL_Texture *texture, Color color)
{
    SDL_SetTextureColorMod(texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(texture, color.a);
}

int key(Font font) { return font.size * 4 + static_cast<int>(font.weight); }

// Bytes of one UTF-8 character starting at text[i].
size_t charLength(const std::string &text, size_t i)
{
    const unsigned char c = static_cast<unsigned char>(text[i]);
    return c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
}

} // namespace

bool Gfx::init(SDL_Renderer *renderer, std::string &error)
{
    renderer_ = renderer;
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    if (TTF_Init() != 0) {
        error = TTF_GetError();
        return false;
    }
    disc_ = makeDisc(DiscSize);
    background_ = makeBackground();
    startLoader();
    if (font(Font{18, Weight::Regular}) == nullptr) {
        error = "Font not found: " + platform::asset("fonts/Inter-Regular.otf");
        return false;
    }
    return true;
}

void Gfx::shutdown()
{
    stopLoader();
    for (auto &thumb : thumbs_) {
        if (thumb.second.texture != nullptr) {
            SDL_DestroyTexture(thumb.second.texture);
        }
    }
    thumbs_.clear();
    clearWallpaper();
    if (qrTexture_ != nullptr) {
        SDL_DestroyTexture(qrTexture_);
        qrTexture_ = nullptr;
    }
    for (auto &atlas : atlases_) {
        if (atlas.second.texture != nullptr) {
            SDL_DestroyTexture(atlas.second.texture);
        }
    }
    atlases_.clear();
    for (auto &picture : pictures_) {
        if (picture.second.texture != nullptr) {
            SDL_DestroyTexture(picture.second.texture);
        }
    }
    pictures_.clear();
    for (auto &font : fonts_) {
        if (font.second != nullptr) {
            TTF_CloseFont(font.second);
        }
    }
    fonts_.clear();
    if (disc_ != nullptr) {
        SDL_DestroyTexture(disc_);
    }
    if (background_ != nullptr) {
        SDL_DestroyTexture(background_);
    }
    for (auto &r : rings_) {
        if (r.second != nullptr) {
            SDL_DestroyTexture(r.second);
        }
    }
    rings_.clear();
    TTF_Quit();
}

void Gfx::endFrame()
{
    ++frame_;
    lastDraws_ = draws_;
    draws_ = 0;
    takeLoaded();
    // Keep the covers of the last few screens; let the rest go.
    if (thumbs_.size() > 160) {
        for (auto it = thumbs_.begin(); it != thumbs_.end();) {
            if (!it->second.pending && frame_ - it->second.lastUsed > 600) {
                if (it->second.texture != nullptr) {
                    SDL_DestroyTexture(it->second.texture);
                }
                it = thumbs_.erase(it);
            } else {
                ++it;
            }
        }
    }
}

std::string Gfx::rendererName() const
{
    SDL_RendererInfo info;
    if (renderer_ == nullptr || SDL_GetRendererInfo(renderer_, &info) != 0) {
        return "?";
    }
    return info.name != nullptr ? info.name : "?";
}

SDL_Texture *Gfx::makeDisc(int size)
{
    SDL_Surface *surface =
        SDL_CreateRGBSurfaceWithFormat(0, size, size, 32, SDL_PIXELFORMAT_RGBA32);
    if (surface == nullptr) {
        return nullptr;
    }
    const float center = size / 2.0f;
    uint32_t *pixels = static_cast<uint32_t *>(surface->pixels);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float dx = x + 0.5f - center;
            const float dy = y + 0.5f - center;
            const float edge = center - std::sqrt(dx * dx + dy * dy);
            const float alpha = std::max(0.0f, std::min(1.0f, edge + 0.5f));
            pixels[y * (surface->pitch / 4) + x] =
                SDL_MapRGBA(surface->format, 255, 255, 255,
                            static_cast<uint8_t>(alpha * 255));
        }
    }
    SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer_, surface);
    SDL_FreeSurface(surface);
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    return texture;
}

SDL_Texture *Gfx::makeBackground()
{
    // Made small and stretched: smooth colour changes do not need pixels.
    const int w = 240, h = 136;
    SDL_Surface *surface =
        SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
    if (surface == nullptr) {
        return nullptr;
    }
    uint32_t *pixels = static_cast<uint32_t *>(surface->pixels);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float u = x / float(w), v = y / float(h);
            // Deep blue, darker below, with a soft light at the top right
            // and a faint one at the bottom left.
            float r = 6 + 4 * (1 - v), g = 16 + 10 * (1 - v), b = 38 + 26 * (1 - v);
            const float d1 = std::hypot((u - 0.85f) * 1.6f, (v - 0.05f) * 1.0f);
            const float glow1 = std::max(0.0f, 1.0f - d1 / 0.9f);
            r += 22 * glow1 * glow1;
            g += 70 * glow1 * glow1;
            b += 140 * glow1 * glow1;
            const float d2 = std::hypot((u - 0.05f) * 1.4f, (v - 1.0f) * 1.2f);
            const float glow2 = std::max(0.0f, 1.0f - d2 / 0.8f);
            g += 26 * glow2 * glow2;
            b += 40 * glow2 * glow2;
            pixels[y * (surface->pitch / 4) + x] = SDL_MapRGBA(
                surface->format, static_cast<uint8_t>(std::min(255.0f, r)),
                static_cast<uint8_t>(std::min(255.0f, g)),
                static_cast<uint8_t>(std::min(255.0f, b)), 255);
        }
    }
    SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer_, surface);
    SDL_FreeSurface(surface);
    return texture;
}

void Gfx::clear()
{
    SDL_SetRenderDrawColor(renderer_, 4, 10, 24, 255);
    SDL_RenderClear(renderer_);
}

void Gfx::background()
{
    if (wallpaper_ != nullptr) {
        (++draws_, SDL_RenderCopy)(renderer_, wallpaper_, nullptr, nullptr);
        // A veil, darker at the top and bottom where the bars are, so text
        // stays easy to read on any picture.
        rect(0, 0, Width, Height, rgb(4, 10, 24, 120));
        for (int i = 0; i < 12; ++i) {
            const uint8_t a = static_cast<uint8_t>(110 - i * 9);
            rect(0, i * 6.0f, Width, 6, rgb(4, 10, 24, a));
            rect(0, Height - (i + 1) * 6.0f, Width, 6, rgb(4, 10, 24, a));
        }
        return;
    }
    if (background_ != nullptr) {
        (++draws_, SDL_RenderCopy)(renderer_, background_, nullptr, nullptr);
    } else {
        clear();
    }
}

void Gfx::rect(float x, float y, float w, float h, Color color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    const float x2 = std::round(x + w), y2 = std::round(y + h);
    SDL_FRect box{std::round(x), std::round(y), x2 - std::round(x), y2 - std::round(y)};
    (++draws_, SDL_RenderFillRectF)(renderer_, &box);
}

void Gfx::round(float x, float y, float w, float h, float radius, Color color)
{
    // Whole pixels: pieces that meet between pixels leave a seam.
    const float x2 = std::round(x + w), y2 = std::round(y + h);
    x = std::round(x);
    y = std::round(y);
    w = x2 - x;
    h = y2 - y;
    radius = std::round(radius);
    if (w <= 0 || h <= 0) {
        return;
    }
    radius = std::min(radius, std::min(w, h) / 2);
    if (radius < 1 || disc_ == nullptr) {
        rect(x, y, w, h, color);
        return;
    }
    // One draw call for the whole shape: on the Vita each call costs far
    // more than the triangles in it.
    shapeVertices_.clear();
    shapeIndices_.clear();
    addRound(x, y, w, h, radius, color);
    flushShapes(disc_);
}

void Gfx::addQuad(float x0, float y0, float x1, float y1, float u0, float v0, float u1,
                  float v1, SDL_Color color)
{
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    const int base = static_cast<int>(shapeVertices_.size());
    shapeVertices_.push_back({{x0, y0}, color, {u0, v0}});
    shapeVertices_.push_back({{x1, y0}, color, {u1, v0}});
    shapeVertices_.push_back({{x1, y1}, color, {u1, v1}});
    shapeVertices_.push_back({{x0, y1}, color, {u0, v1}});
    for (int i : {0, 1, 2, 0, 2, 3}) {
        shapeIndices_.push_back(base + i);
    }
}

void Gfx::addRound(float x, float y, float w, float h, float radius, Color color)
{
    // Nine pieces of the disc texture: its quarters for the corners and its
    // solid middle for the rest. The pieces do not overlap, so see-through
    // colours stay even.
    const SDL_Color c{color.r, color.g, color.b, color.a};
    const float r = radius, m = 0.5f; // m: the solid middle of the disc
    const float xs[4] = {x, x + r, x + w - r, x + w};
    const float ys[4] = {y, y + r, y + h - r, y + h};
    const float us[4] = {0.0f, m, m, 1.0f};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            addQuad(xs[col], ys[row], xs[col + 1], ys[row + 1], us[col], us[row], us[col + 1],
                    us[row + 1], c);
        }
    }
}

void Gfx::flushShapes(SDL_Texture *texture)
{
    if (shapeIndices_.empty()) {
        return;
    }
    SDL_SetTextureColorMod(texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(texture, 255);
    (++draws_, SDL_RenderGeometry)(renderer_, texture, shapeVertices_.data(),
                                   static_cast<int>(shapeVertices_.size()), shapeIndices_.data(),
                                   static_cast<int>(shapeIndices_.size()));
    shapeVertices_.clear();
    shapeIndices_.clear();
}

SDL_Texture *Gfx::ring(int radius, int thickness)
{
    const int id = radius * 64 + thickness;
    const auto found = rings_.find(id);
    if (found != rings_.end()) {
        return found->second;
    }
    // The top-left quarter of a ring, smoothed: each pixel is as opaque as
    // the share of it inside the band between radius - thickness and radius.
    const int size = std::max(1, radius);
    // One more column, solid: the straight edges are drawn from it, so the
    // whole outline is one draw call.
    SDL_Surface *surface =
        SDL_CreateRGBSurfaceWithFormat(0, size + 2, size, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture *texture = nullptr;
    if (surface != nullptr) {
        uint32_t *pixels = static_cast<uint32_t *>(surface->pixels);
        const float outer = float(radius), inner = float(radius - thickness);
        for (int py = 0; py < size; ++py) {
            for (int px = 0; px < size; ++px) {
                float cover = 0;
                for (int sy = 0; sy < 4; ++sy) {
                    for (int sx = 0; sx < 4; ++sx) {
                        const float dx = radius - (px + (sx + 0.5f) / 4);
                        const float dy = radius - (py + (sy + 0.5f) / 4);
                        const float d = std::sqrt(dx * dx + dy * dy);
                        cover += (d <= outer && d >= inner) ? 1.0f : 0.0f;
                    }
                }
                pixels[py * (surface->pitch / 4) + px] = SDL_MapRGBA(
                    surface->format, 255, 255, 255, static_cast<uint8_t>(cover / 16 * 255));
            }
            for (int px = size; px < size + 2; ++px) {
                pixels[py * (surface->pitch / 4) + px] =
                    SDL_MapRGBA(surface->format, 255, 255, 255, 255);
            }
        }
        texture = SDL_CreateTextureFromSurface(renderer_, surface);
        SDL_FreeSurface(surface);
        if (texture != nullptr) {
            SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
        }
    }
    rings_[id] = texture;
    return texture;
}

void Gfx::outline(float x, float y, float w, float h, float radius, float thickness,
                  Color color)
{
    const float x2 = std::round(x + w), y2 = std::round(y + h);
    x = std::round(x);
    y = std::round(y);
    w = x2 - x;
    h = y2 - y;
    const int r = static_cast<int>(std::round(std::min(radius, std::min(w, h) / 2)));
    const int t = std::max(1, static_cast<int>(std::round(thickness)));
    SDL_Texture *corner = r > 0 ? ring(r, t) : nullptr;
    if (corner == nullptr) {
        rect(x, y, w, t, color);
        rect(x, y + h - t, w, t, color);
        rect(x, y + t, t, h - 2 * t, color);
        rect(x + w - t, y + t, t, h - 2 * t, color);
        return;
    }
    // Corners from the quarter ring (mirrored by swapping its texture
    // coordinates), edges from its solid column: one draw call.
    const SDL_Color c{color.r, color.g, color.b, color.a};
    const float texW = float(r + 2);
    const float a = 0.0f, b = float(r) / texW;          // the quarter ring
    const float solid = (float(r) + 1.0f) / texW;       // middle of the solid column
    shapeVertices_.clear();
    shapeIndices_.clear();
    addQuad(x, y, x + r, y + r, a, 0, b, 1, c);
    addQuad(x + w - r, y, x + w, y + r, b, 0, a, 1, c);
    addQuad(x, y + h - r, x + r, y + h, a, 1, b, 0, c);
    addQuad(x + w - r, y + h - r, x + w, y + h, b, 1, a, 0, c);
    addQuad(x + r, y, x + w - r, y + t, solid, 0.5f, solid, 0.5f, c);
    addQuad(x + r, y + h - t, x + w - r, y + h, solid, 0.5f, solid, 0.5f, c);
    addQuad(x, y + r, x + t, y + h - r, solid, 0.5f, solid, 0.5f, c);
    addQuad(x + w - t, y + r, x + w, y + h - r, solid, 0.5f, solid, 0.5f, c);
    flushShapes(corner);
}

void Gfx::glow(float x, float y, float w, float h, float radius, Color color,
               float spread)
{
    // Five widening layers, drawn together in one call.
    const int layers = 5;
    shapeVertices_.clear();
    shapeIndices_.clear();
    for (int i = layers; i >= 1; --i) {
        const float grow = spread * i / layers;
        const float strength = (1.0f - float(i) / (layers + 1));
        float lx = std::round(x - grow), ly = std::round(y - grow);
        float lw = std::round(x + w + grow) - lx, lh = std::round(y + h + grow) - ly;
        float lr = std::min(std::round(radius + grow), std::min(lw, lh) / 2);
        if (lw > 0 && lh > 0) {
            addRound(lx, ly, lw, lh, lr, color.fade(strength * strength * 0.22f));
        }
    }
    if (disc_ != nullptr) {
        flushShapes(disc_);
    }
}

void Gfx::bar(float x, float y, float w, float h, float part, Color track, Color fill)
{
    part = std::max(0.0f, std::min(1.0f, part));
    round(x, y, w, h, h / 2, track);
    if (part > 0) {
        round(x, y, std::max(h, w * part), h, h / 2, fill);
    }
}

TTF_Font *Gfx::font(Font font)
{
    const int id = key(font);
    const auto found = fonts_.find(id);
    if (found != fonts_.end()) {
        return found->second;
    }
    const char *file = font.weight == Weight::Light      ? "fonts/Inter-Light.otf"
                       : font.weight == Weight::SemiBold ? "fonts/Inter-SemiBold.otf"
                                                         : "fonts/Inter-Regular.otf";
    TTF_Font *opened = TTF_OpenFont(platform::asset(file).c_str(), font.size);
    if (opened != nullptr) {
        TTF_SetFontHinting(opened, TTF_HINTING_LIGHT);
    }
    fonts_[id] = opened;
    return opened;
}

Gfx::Atlas &Gfx::atlasFor(Font style)
{
    Atlas &atlas = atlases_[key(style)];
    if (atlas.texture == nullptr) {
        atlas.size = style.size <= 22 ? 512 : 1024;
        atlas.texture = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ABGR8888,
                                          SDL_TEXTUREACCESS_STATIC, atlas.size, atlas.size);
        if (atlas.texture != nullptr) {
            SDL_SetTextureBlendMode(atlas.texture, SDL_BLENDMODE_BLEND);
            std::vector<uint32_t> clear(static_cast<size_t>(atlas.size) * atlas.size, 0);
            SDL_UpdateTexture(atlas.texture, nullptr, clear.data(), atlas.size * 4);
        }
    }
    return atlas;
}

const Gfx::Glyph &Gfx::glyph(Font style, uint32_t codepoint, Atlas *&out)
{
    static const Glyph none;
    Atlas &atlas = atlasFor(style);
    out = &atlas;
    const auto found = atlas.glyphs.find(codepoint);
    if (found != atlas.glyphs.end()) {
        return found->second;
    }
    TTF_Font *opened = font(style);
    if (opened == nullptr || atlas.texture == nullptr) {
        return none;
    }
    Glyph made;
    int minx = 0, maxx = 0, miny = 0, maxy = 0, advance = 0;
    if (TTF_GlyphMetrics32(opened, codepoint, &minx, &maxx, &miny, &maxy, &advance) == 0) {
        made.advance = advance;
    }
    SDL_Surface *rendered =
        TTF_RenderGlyph32_Blended(opened, codepoint, SDL_Color{255, 255, 255, 255});
    SDL_Surface *surface =
        rendered != nullptr ? SDL_ConvertSurfaceFormat(rendered, SDL_PIXELFORMAT_ABGR8888, 0)
                            : nullptr;
    if (rendered != nullptr) {
        SDL_FreeSurface(rendered);
    }
    if (surface != nullptr && surface->w > 0 && surface->h > 0) {
        const int w = surface->w, h = surface->h;
        if (atlas.x + w + 1 > atlas.size) {
            atlas.x = 0;
            atlas.y += atlas.row + 1;
            atlas.row = 0;
        }
        if (atlas.y + h + 1 > atlas.size) {
            // Full: start again. The letters still in use come back as they
            // are drawn.
            atlas.glyphs.clear();
            atlas.x = atlas.y = atlas.row = 0;
        }
        SDL_Rect place{atlas.x, atlas.y, w, h};
        SDL_UpdateTexture(atlas.texture, &place, surface->pixels, surface->pitch);
        made.src = place;
        atlas.x += w + 1;
        atlas.row = std::max(atlas.row, h);
    }
    if (surface != nullptr) {
        SDL_FreeSurface(surface);
    }
    return atlas.glyphs[codepoint] = made;
}

namespace {

// The next character of UTF-8 text, moving i past it.
uint32_t nextCodepoint(const std::string &text, size_t &i)
{
    const unsigned char c = static_cast<unsigned char>(text[i]);
    const size_t length = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    uint32_t codepoint = length == 1 ? c : length == 2 ? (c & 0x1F) : length == 3 ? (c & 0x0F) : (c & 0x07);
    for (size_t k = 1; k < length && i + k < text.size(); ++k) {
        codepoint = (codepoint << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
    }
    i += length;
    return codepoint;
}

} // namespace

int Gfx::measure(const std::string &value, Font style)
{
    int width = 0;
    Atlas *atlas = nullptr;
    for (size_t i = 0; i < value.size();) {
        width += glyph(style, nextCodepoint(value, i), atlas).advance;
    }
    return width;
}

int Gfx::textWidth(const std::string &value, Font style)
{
    if (value.empty()) {
        return 0;
    }
    const std::string id = std::to_string(key(style)) + '|' + value;
    const auto found = widths_.find(id);
    if (found != widths_.end()) {
        return found->second;
    }
    if (widths_.size() > 4000) {
        widths_.clear();
    }
    return widths_[id] = measure(value, style);
}

int Gfx::lineHeight(Font style)
{
    TTF_Font *opened = font(style);
    return opened == nullptr ? style.size : TTF_FontHeight(opened);
}

std::string Gfx::fit(const std::string &value, Font style, int maxWidth)
{
    if (maxWidth <= 0 || textWidth(value, style) <= maxWidth) {
        return value;
    }
    const std::string id =
        std::to_string(key(style)) + '|' + std::to_string(maxWidth) + '|' + value;
    const auto known = fits_.find(id);
    if (known != fits_.end()) {
        return known->second;
    }
    if (fits_.size() > 1000) {
        fits_.clear();
    }
    const std::string dots = "\xE2\x80\xA6"; // …
    std::string cut = value;
    while (!cut.empty() && textWidth(cut + dots, style) > maxWidth) {
        // Step back one whole UTF-8 character.
        size_t end = cut.size() - 1;
        while (end > 0 && (static_cast<unsigned char>(cut[end]) & 0xC0) == 0x80) {
            --end;
        }
        cut.erase(end);
    }
    return fits_[id] = cut + dots;
}

std::vector<std::string> Gfx::wrap(const std::string &value, Font style, int maxWidth)
{
    const std::string id =
        std::to_string(key(style)) + '|' + std::to_string(maxWidth) + '|' + value;
    const auto known = wraps_.find(id);
    if (known != wraps_.end()) {
        return known->second;
    }
    if (wraps_.size() > 500) {
        wraps_.clear();
    }
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= value.size()) {
        const size_t newline = value.find('\n', start);
        const std::string paragraph =
            value.substr(start, newline == std::string::npos ? std::string::npos
                                                             : newline - start);
        std::string line;
        size_t i = 0;
        while (i < paragraph.size()) {
            size_t space = paragraph.find(' ', i);
            std::string word = paragraph.substr(
                i, space == std::string::npos ? std::string::npos : space - i);
            const std::string tried = line.empty() ? word : line + " " + word;
            if (textWidth(tried, style) <= maxWidth || line.empty()) {
                // A word longer than the line is cut by characters.
                if (line.empty() && textWidth(word, style) > maxWidth) {
                    std::string piece;
                    for (size_t c = 0; c < word.size(); c += charLength(word, c)) {
                        const std::string next = piece + word.substr(c, charLength(word, c));
                        if (textWidth(next, style) > maxWidth && !piece.empty()) {
                            lines.push_back(piece);
                            piece = word.substr(c, charLength(word, c));
                        } else {
                            piece = next;
                        }
                    }
                    line = piece;
                } else {
                    line = tried;
                }
            } else {
                lines.push_back(line);
                line = word;
            }
            if (space == std::string::npos) {
                break;
            }
            i = space + 1;
        }
        lines.push_back(line);
        if (newline == std::string::npos) {
            break;
        }
        start = newline + 1;
    }
    return wraps_[id] = lines;
}

int Gfx::paragraph(const std::string &value, float x, float y, Font style, Color color,
                   int maxWidth, int maxLines, float spacing)
{
    auto lines = wrap(value, style, maxWidth);
    const int step = static_cast<int>(lineHeight(style) * spacing);
    int used = 0;
    for (size_t i = 0; i < lines.size() && static_cast<int>(i) < maxLines; ++i) {
        std::string line = lines[i];
        if (static_cast<int>(i) == maxLines - 1 && i + 1 < lines.size()) {
            line = fit(line + " " + lines[i + 1], style, maxWidth);
        }
        text(line, x, y + used, style, color);
        used += step;
    }
    return used;
}

int Gfx::text(const std::string &value, float x, float y, Font style, Color color,
              Align align, int maxWidth)
{
    const std::string shown = maxWidth > 0 ? fit(value, style, maxWidth) : value;
    if (shown.empty()) {
        return 0;
    }
    const int width = textWidth(shown, style);
    float pen = x;
    if (align == Align::Center) {
        pen = x - width / 2.0f;
    } else if (align == Align::Right) {
        pen = x - width;
    }
    pen = std::floor(pen);
    const float top = std::floor(y);
    // Letters first (this may add some to the atlas), then one batch.
    Atlas *atlas = nullptr;
    vertices_.clear();
    indices_.clear();
    const SDL_Color tint{color.r, color.g, color.b, color.a};
    std::vector<std::pair<SDL_Rect, float>> quads;
    for (size_t i = 0; i < shown.size();) {
        const Glyph &g = glyph(style, nextCodepoint(shown, i), atlas);
        if (g.src.w > 0) {
            quads.emplace_back(g.src, pen);
        }
        pen += g.advance;
    }
    if (atlas == nullptr || atlas->texture == nullptr || quads.empty()) {
        return width;
    }
    const float size = static_cast<float>(atlas->size);
    for (const auto &quad : quads) {
        const SDL_Rect &r = quad.first;
        const float left = quad.second, right = left + r.w;
        const float bottom = top + r.h;
        const float u0 = r.x / size, v0 = r.y / size;
        const float u1 = (r.x + r.w) / size, v1 = (r.y + r.h) / size;
        const int base = static_cast<int>(vertices_.size());
        vertices_.push_back({{left, top}, tint, {u0, v0}});
        vertices_.push_back({{right, top}, tint, {u1, v0}});
        vertices_.push_back({{right, bottom}, tint, {u1, v1}});
        vertices_.push_back({{left, bottom}, tint, {u0, v1}});
        const int corners[6] = {0, 1, 2, 0, 2, 3};
        for (int c : corners) {
            indices_.push_back(base + c);
        }
    }
    SDL_SetTextureColorMod(atlas->texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(atlas->texture, 255);
    (++draws_, SDL_RenderGeometry)(renderer_, atlas->texture, vertices_.data(),
                       static_cast<int>(vertices_.size()), indices_.data(),
                       static_cast<int>(indices_.size()));
    return width;
}

Gfx::Picture *Gfx::picture(const std::string &path)
{
    auto found = pictures_.find(path);
    if (found != pictures_.end()) {
        return found->second.texture != nullptr ? &found->second : nullptr;
    }
    Picture picture;
    SDL_RWops *file = SDL_RWFromFile(platform::asset(path).c_str(), "rb");
    if (file != nullptr) {
        const Sint64 size = SDL_RWsize(file);
        std::vector<unsigned char> bytes(size > 0 ? size : 0);
        if (size > 0 && SDL_RWread(file, bytes.data(), 1, bytes.size()) == bytes.size()) {
            int w = 0, h = 0, channels = 0;
            unsigned char *pixels = stbi_load_from_memory(
                bytes.data(), static_cast<int>(bytes.size()), &w, &h, &channels, 4);
            if (pixels != nullptr) {
                SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormatFrom(
                    pixels, w, h, 32, w * 4, SDL_PIXELFORMAT_RGBA32);
                if (surface != nullptr) {
                    picture.texture = SDL_CreateTextureFromSurface(renderer_, surface);
                    picture.w = w;
                    picture.h = h;
                    SDL_FreeSurface(surface);
                    SDL_SetTextureBlendMode(picture.texture, SDL_BLENDMODE_BLEND);
                }
                stbi_image_free(pixels);
            }
        }
        SDL_RWclose(file);
    }
    pictures_[path] = picture;
    return picture.texture != nullptr ? &pictures_[path] : nullptr;
}

void Gfx::icon(const std::string &name, float x, float y, float size, Color color)
{
    Picture *found = picture("icons/" + name + ".png");
    if (found == nullptr) {
        return;
    }
    setColor(found->texture, color);
    SDL_FRect box{x, y, size, size};
    (++draws_, SDL_RenderCopyF)(renderer_, found->texture, nullptr, &box);
}

void Gfx::image(const std::string &name, float x, float y, float w, float h,
                uint8_t alpha)
{
    Picture *found = picture(name);
    if (found == nullptr) {
        return;
    }
    setColor(found->texture, Color{255, 255, 255, alpha});
    SDL_FRect box{x, y, w > 0 ? w : float(found->w), h > 0 ? h : float(found->h)};
    (++draws_, SDL_RenderCopyF)(renderer_, found->texture, nullptr, &box);
}

SDL_Point Gfx::imageSize(const std::string &name)
{
    Picture *found = picture(name);
    return found == nullptr ? SDL_Point{0, 0} : SDL_Point{found->w, found->h};
}

void Gfx::qr(const std::string &textToEncode, float x, float y, float size)
{
    if (textToEncode != qrText_) {
        qrText_ = textToEncode;
        static uint8_t code[qrcodegen_BUFFER_LEN_MAX];
        static uint8_t temp[qrcodegen_BUFFER_LEN_MAX];
        qrSize_ = 0;
        qrModules_.clear();
        if (qrTexture_ != nullptr) {
            SDL_DestroyTexture(qrTexture_);
            qrTexture_ = nullptr;
        }
        if (qrcodegen_encodeText(textToEncode.c_str(), temp, code, qrcodegen_Ecc_MEDIUM,
                                 1, 10, qrcodegen_Mask_AUTO, true)) {
            qrSize_ = qrcodegen_getSize(code);
            qrModules_.resize(qrSize_ * qrSize_);
            for (int row = 0; row < qrSize_; ++row) {
                for (int col = 0; col < qrSize_; ++col) {
                    qrModules_[row * qrSize_ + col] = qrcodegen_getModule(code, col, row);
                }
            }
        }
    }
    round(x, y, size, size, size * 0.06f, rgb(255, 255, 255));
    if (qrSize_ == 0) {
        return;
    }
    if (qrTexture_ == nullptr) {
        // One small texture, scaled up without smoothing: one draw instead
        // of a rectangle per module (hundreds of GPU calls each frame).
        std::vector<uint32_t> pixels(static_cast<size_t>(qrSize_) * qrSize_);
        for (size_t i = 0; i < pixels.size(); ++i) {
            pixels[i] = qrModules_[i] ? 0xFF221008u : 0xFFFFFFFFu; // ABGR: rgb(8,16,34)
        }
        qrTexture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ABGR8888,
                                       SDL_TEXTUREACCESS_STATIC, qrSize_, qrSize_);
        if (qrTexture_ == nullptr) {
            return;
        }
        SDL_SetTextureScaleMode(qrTexture_, SDL_ScaleModeNearest);
        SDL_UpdateTexture(qrTexture_, nullptr, pixels.data(), qrSize_ * 4);
    }
    const float cell = std::floor((size - size * 0.12f) / qrSize_);
    const float offset = std::floor((size - cell * qrSize_) / 2);
    const SDL_Rect box{static_cast<int>(x + offset), static_cast<int>(y + offset),
                       static_cast<int>(cell * qrSize_), static_cast<int>(cell * qrSize_)};
    (++draws_, SDL_RenderCopy)(renderer_, qrTexture_, nullptr, &box);
}

void Gfx::warmUp(Font style, const std::string &letters)
{
    Atlas *atlas = nullptr;
    for (size_t i = 0; i < letters.size();) {
        glyph(style, nextCodepoint(letters, i), atlas);
    }
}

namespace {

// Area-average resize of an RGBA picture (crop x, y, cw, ch of the source to
// w x h): what keeps a big photo smooth when made small.
std::vector<uint8_t> resample(const uint8_t *src, int sw, int cx, int cy, int cw, int ch,
                              int w, int h)
{
    std::vector<uint8_t> out(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        const int y0 = cy + y * ch / h, y1 = std::max(y0 + 1, cy + (y + 1) * ch / h);
        for (int x = 0; x < w; ++x) {
            const int x0 = cx + x * cw / w, x1 = std::max(x0 + 1, cx + (x + 1) * cw / w);
            unsigned sum[4] = {0, 0, 0, 0};
            unsigned count = 0;
            // Big steps are sampled, not summed whole: enough for a picture.
            const int stepY = std::max(1, (y1 - y0) / 4), stepX = std::max(1, (x1 - x0) / 4);
            for (int yy = y0; yy < y1; yy += stepY) {
                for (int xx = x0; xx < x1; xx += stepX) {
                    const uint8_t *p = src + (static_cast<size_t>(yy) * sw + xx) * 4;
                    for (int c = 0; c < 4; ++c) sum[c] += p[c];
                    ++count;
                }
            }
            uint8_t *d = &out[(static_cast<size_t>(y) * w + x) * 4];
            for (int c = 0; c < 4; ++c) d[c] = static_cast<uint8_t>(sum[c] / std::max(1u, count));
        }
    }
    return out;
}

SDL_Texture *upload(SDL_Renderer *renderer, const std::vector<uint8_t> &pixels, int w, int h)
{
    SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888,
                                             SDL_TEXTUREACCESS_STATIC, w, h);
    if (texture != nullptr) {
        SDL_UpdateTexture(texture, nullptr, pixels.data(), w * 4);
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    }
    return texture;
}

} // namespace

bool Gfx::setWallpaper(const std::string &path, std::string &error)
{
    int w = 0, h = 0, channels = 0;
    if (!stbi_info(path.c_str(), &w, &h, &channels)) {
        error = "Only PNG, JPG and BMP pictures can be used.";
        return false;
    }
    if (static_cast<long long>(w) * h > 4096LL * 4096) {
        error = "The picture is too big (at most 4096 x 4096).";
        return false;
    }
    unsigned char *pixels = stbi_load(path.c_str(), &w, &h, &channels, 4);
    if (pixels == nullptr) {
        error = "The picture could not be read.";
        return false;
    }
    // Cut to the screen's shape from the middle, then make it screen size.
    int cw = w, ch = h;
    if (static_cast<long long>(w) * Height > static_cast<long long>(h) * Width) {
        cw = h * Width / Height;
    } else {
        ch = w * Height / Width;
    }
    const auto fitted = resample(pixels, w, (w - cw) / 2, (h - ch) / 2, cw, ch, Width, Height);
    stbi_image_free(pixels);
    SDL_Texture *texture = upload(renderer_, fitted, Width, Height);
    if (texture == nullptr) {
        error = "The picture could not be shown.";
        return false;
    }
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
    clearWallpaper();
    wallpaper_ = texture;
    return true;
}

void Gfx::clearWallpaper()
{
    if (wallpaper_ != nullptr) {
        SDL_DestroyTexture(wallpaper_);
        wallpaper_ = nullptr;
    }
}

SDL_Texture *Gfx::picture(const std::string &path, int size, int &w, int &h)
{
    const std::string id = std::to_string(size) + '|' + path;
    auto found = thumbs_.find(id);
    if (found != thumbs_.end()) {
        found->second.lastUsed = frame_;
        w = found->second.w;
        h = found->second.h;
        return found->second.texture;
    }
    Thumb &thumb = thumbs_[id];
    thumb.pending = true;
    thumb.lastUsed = frame_;
    std::lock_guard<std::mutex> lock(loadMutex_);
    loadQueue_.emplace_back(path, size);
    return nullptr;
}

void Gfx::drawPicture(SDL_Texture *texture, float x, float y, float w, float h, uint8_t alpha)
{
    if (texture == nullptr) {
        return;
    }
    SDL_SetTextureAlphaMod(texture, alpha);
    SDL_SetTextureColorMod(texture, 255, 255, 255);
    SDL_FRect box{std::round(x), std::round(y), std::round(w), std::round(h)};
    (++draws_, SDL_RenderCopyF)(renderer_, texture, nullptr, &box);
}

void Gfx::startLoader()
{
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 512 * 1024);
    loaderRunning_ = pthread_create(&loader_, &attributes, loaderLoop, this) == 0;
    pthread_attr_destroy(&attributes);
}

void Gfx::stopLoader()
{
    if (loaderRunning_) {
        loaderStop_ = true;
        pthread_join(loader_, nullptr);
        loaderRunning_ = false;
    }
}

void *Gfx::loaderLoop(void *self)
{
    Gfx &gfx = *static_cast<Gfx *>(self);
    while (!gfx.loaderStop_) {
        std::pair<std::string, int> job;
        {
            std::lock_guard<std::mutex> lock(gfx.loadMutex_);
            if (!gfx.loadQueue_.empty()) {
                // Newest first: what is on the screen now.
                job = gfx.loadQueue_.back();
                gfx.loadQueue_.pop_back();
            }
        }
        if (job.first.empty()) {
            usleep(10 * 1000);
            continue;
        }
        Loaded result;
        result.key = std::to_string(job.second) + '|' + job.first;
        int w = 0, h = 0, channels = 0;
        if (stbi_info(job.first.c_str(), &w, &h, &channels) &&
            static_cast<long long>(w) * h <= 2048LL * 2048) {
            unsigned char *pixels = stbi_load(job.first.c_str(), &w, &h, &channels, 4);
            if (pixels != nullptr) {
                const float scale = std::min(1.0f, float(job.second) / std::max(w, h));
                result.w = std::max(1, static_cast<int>(w * scale));
                result.h = std::max(1, static_cast<int>(h * scale));
                result.pixels = resample(pixels, w, 0, 0, w, h, result.w, result.h);
                stbi_image_free(pixels);
            }
        }
        std::lock_guard<std::mutex> lock(gfx.loadMutex_);
        gfx.loaded_.push_back(std::move(result));
    }
    return nullptr;
}

void Gfx::takeLoaded()
{
    std::vector<Loaded> ready;
    {
        std::lock_guard<std::mutex> lock(loadMutex_);
        ready.swap(loaded_);
    }
    for (Loaded &item : ready) {
        auto found = thumbs_.find(item.key);
        if (found == thumbs_.end()) {
            continue;
        }
        found->second.pending = false;
        if (!item.pixels.empty()) {
            found->second.texture = upload(renderer_, item.pixels, item.w, item.h);
            found->second.w = item.w;
            found->second.h = item.h;
        }
    }
}

} // namespace ui
