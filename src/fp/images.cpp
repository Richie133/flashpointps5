// Flashpoint PS5 - logos and screenshots as GL textures.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fp/images.hpp"

extern "C"
{
#include "third_party/stb/image.h"
#include "src/webp/decode.h" // libwebp's decoder (src/third_party/libwebp)
}

#include <GL/glcorearb.h>

#include <algorithm>
#include <utility>

namespace hui::fp
{

namespace
{
constexpr std::size_t kMaxTextures = 160;
constexpr int kUploadsPerFrame = 4;
constexpr int kMaxSide = 1024; // larger pictures are halved until they fit

void shrink(std::vector<unsigned char> &rgba, int &w, int &h)
{
    while (w > kMaxSide || h > kMaxSide)
    {
        const int nw = std::max(1, w / 2);
        const int nh = std::max(1, h / 2);
        std::vector<unsigned char> out(static_cast<std::size_t>(nw) * nh * 4);
        for (int y = 0; y < nh; ++y)
        {
            for (int x = 0; x < nw; ++x)
            {
                for (int c = 0; c < 4; ++c)
                {
                    const auto at = [&](int xx, int yy) {
                        xx = std::min(xx, w - 1);
                        yy = std::min(yy, h - 1);
                        return static_cast<int>(rgba[(static_cast<std::size_t>(yy) * w + xx) * 4 + c]);
                    };
                    const int sum = at(x * 2, y * 2) + at(x * 2 + 1, y * 2) + at(x * 2, y * 2 + 1) +
                                    at(x * 2 + 1, y * 2 + 1);
                    out[(static_cast<std::size_t>(y) * nw + x) * 4 + c] = static_cast<unsigned char>(sum / 4);
                }
            }
        }
        rgba.swap(out);
        w = nw;
        h = nh;
    }
}
} // namespace

Images::Images(const Backend &backend) : backend_(backend)
{
}

Images::~Images()
{
    for (auto &[rel, entry] : entries_)
    {
        if (entry.texture.id != 0)
        {
            GLuint id = entry.texture.id;
            glDeleteTextures(1, &id);
        }
        for (const Texture &t : entry.frames)
        {
            GLuint id = t.id;
            glDeleteTextures(1, &id);
        }
    }
}

Texture Images::get(const std::string &rel)
{
    Entry &entry = entries_[rel];
    entry.used = ++clock_;
    if (entry.failed && std::chrono::steady_clock::now() >= entry.retry_at)
        entry.failed = false; // a slow site or a busy moment shouldn't lose the picture for good
    if (entry.texture.id != 0 || entry.loading || entry.failed)
        return entry.texture;
    entry.loading = true;
    const std::uint64_t generation = generation_.load();
    workers_[next_worker_].queue([this, rel, generation] {
        if (generation != generation_.load())
            return; // cancelled while waiting
        Decoded decoded;
        decoded.rel = rel;
        std::string bytes;
        // the service may have to fetch it from the internet first
        if (backend_.get_bytes(rel.starts_with("/") ? rel : "/images/" + rel, &bytes, 20000))
        {
            const auto *data = reinterpret_cast<const unsigned char *>(bytes.data());
            // "RIFF" size "WEBP": Flash Museum's pictures; everything else goes to stb
            const bool webp = bytes.size() > 12 && bytes.compare(0, 4, "RIFF") == 0 && bytes.compare(8, 4, "WEBP") == 0;
            const bool gif = bytes.size() > 6 && bytes.compare(0, 4, "GIF8") == 0;
            int channels = 0;
            if (gif)
            {
                // every frame of an animated GIF (up to 60), each as big as the first
                int *delays = nullptr, frames = 0;
                unsigned char *all = stbi_load_gif_from_memory(data, static_cast<int>(bytes.size()), &delays,
                                                                &decoded.width, &decoded.height, &frames, &channels, 4);
                if (all != nullptr && frames > 1)
                {
                    const std::size_t size = static_cast<std::size_t>(decoded.width) * decoded.height * 4;
                    const int keep = std::min(frames, 60);
                    for (int f = 0; f < keep; ++f)
                    {
                        std::vector<unsigned char> px(all + size * f, all + size * (f + 1));
                        int w = decoded.width, h = decoded.height;
                        shrink(px, w, h);
                        if (f == 0)
                            decoded.rgba = std::move(px);
                        else
                            decoded.more.push_back(std::move(px));
                        decoded.delays.push_back(delays && delays[f] > 10 ? delays[f] : 100);
                    }
                    int w = decoded.width, h = decoded.height;
                    std::vector<unsigned char> probe(4 * static_cast<std::size_t>(w) * h);
                    shrink(probe, w, h); // the size every frame was shrunk to
                    decoded.width = w;
                    decoded.height = h;
                }
                if (all != nullptr)
                    stbi_image_free(all);
                if (delays != nullptr)
                    stbi_image_free(delays);
            }
            unsigned char *pixels =
                !decoded.rgba.empty() ? nullptr
                : webp ? WebPDecodeRGBA(data, bytes.size(), &decoded.width, &decoded.height)
                     : stbi_load_from_memory(data, static_cast<int>(bytes.size()), &decoded.width, &decoded.height,
                                             &channels, 4);
            if (pixels != nullptr)
            {
                decoded.rgba.assign(pixels, pixels + static_cast<std::size_t>(decoded.width) *
                                                         decoded.height * 4);
                if (webp)
                    WebPFree(pixels);
                else
                    stbi_image_free(pixels);
                shrink(decoded.rgba, decoded.width, decoded.height);
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        decoded_.push_back(std::move(decoded));
    });
    next_worker_ = (next_worker_ + 1) % 2;
    return entry.texture;
}

Texture Images::frame(const std::string &rel, double seconds)
{
    const Texture first = get(rel);
    const auto it = entries_.find(rel);
    if (it == entries_.end() || it->second.frames.empty())
        return first;
    const Entry &e = it->second;
    int total = 0;
    for (int d : e.delays)
        total += d;
    int t = total > 0 ? static_cast<int>(static_cast<long long>(seconds * 1000.0) % total) : 0;
    for (std::size_t i = 0; i < e.delays.size(); ++i)
    {
        if (t < e.delays[i])
            return i == 0 ? e.texture : e.frames[std::min(i - 1, e.frames.size() - 1)];
        t -= e.delays[i];
    }
    return first;
}

void Images::forget(const std::string &rel)
{
    const auto it = entries_.find(rel);
    if (it == entries_.end() || it->second.loading)
        return;
    std::vector<GLuint> ids;
    if (it->second.texture.id)
        ids.push_back(it->second.texture.id);
    for (const Texture &t : it->second.frames)
        ids.push_back(t.id);
    if (!ids.empty())
        glDeleteTextures(static_cast<GLsizei>(ids.size()), ids.data());
    entries_.erase(it);
}

void Images::cancel_pending()
{
    // Jobs already queued see their generation gone and skip the download;
    // their entries are marked so the next get() asks again.
    generation_.fetch_add(1);
    for (auto &[rel, entry] : entries_)
    {
        if (entry.loading)
            entry.loading = false;
    }
}

void Images::pump()
{
    std::vector<Decoded> ready;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::size_t n = std::min<std::size_t>(decoded_.size(), kUploadsPerFrame);
        ready.assign(std::make_move_iterator(decoded_.begin()),
                     std::make_move_iterator(decoded_.begin() + static_cast<std::ptrdiff_t>(n)));
        decoded_.erase(decoded_.begin(), decoded_.begin() + static_cast<std::ptrdiff_t>(n));
    }
    for (Decoded &d : ready)
    {
        Entry &entry = entries_[d.rel];
        entry.loading = false;
        if (d.rgba.empty())
        {
            // try again later, waiting longer each time (4 s, 8 s ... 5 min)
            entry.failed = true;
            entry.attempts = std::min(entry.attempts + 1, 7);
            entry.retry_at = std::chrono::steady_clock::now() + std::chrono::seconds(4 << (entry.attempts - 1));
            if (entry.attempts == 7)
                entry.retry_at = std::chrono::steady_clock::now() + std::chrono::minutes(5);
            continue;
        }
        if (entry.texture.id != 0)
            continue; // a second download of the same picture
        const auto upload = [&](const std::vector<unsigned char> &px) {
            GLuint texture = 0;
            glGenTextures(1, &texture);
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, d.width, d.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            return Texture{texture, d.width, d.height};
        };
        entry.texture = upload(d.rgba);
        for (const auto &px : d.more)
            entry.frames.push_back(upload(px));
        entry.delays = d.delays;
    }

    if (entries_.size() > kMaxTextures)
    {
        std::vector<std::pair<std::uint64_t, std::string>> order;
        order.reserve(entries_.size());
        for (const auto &[rel, entry] : entries_)
        {
            if (!entry.loading)
                order.emplace_back(entry.used, rel);
        }
        std::sort(order.begin(), order.end());
        std::size_t drop = entries_.size() - kMaxTextures;
        for (std::size_t i = 0; i < order.size() && drop > 0; ++i, --drop)
        {
            auto it = entries_.find(order[i].second);
            if (it->second.texture.id != 0)
            {
                GLuint id = it->second.texture.id;
                glDeleteTextures(1, &id);
            }
            for (const Texture &t : it->second.frames)
            {
                GLuint id = t.id;
                glDeleteTextures(1, &id);
            }
            entries_.erase(it);
        }
    }
}

} // namespace hui::fp
