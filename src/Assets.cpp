#include "Assets.h"
#include "Config.h"

namespace Assets
{
    namespace
    {
        std::unordered_map<std::string, Texture> cache;
        const Texture                            empty{};
        bool                                     fontPushed = false;

        std::filesystem::path GameDir()
        {
            wchar_t exe[MAX_PATH * 4]{};
            GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
            return std::filesystem::path(exe).parent_path();
        }

        // PNG: 8-byte signature, then IHDR with big-endian width/height at offsets 16/20
        bool PngSize(const std::string& path, float& w, float& h)
        {
            std::ifstream f(GameDir() / std::filesystem::path(path), std::ios::binary);
            unsigned char b[24]{};
            if (!f.read(reinterpret_cast<char*>(b), sizeof(b)) || b[1] != 'P' || b[2] != 'N' || b[3] != 'G') {
                return false;
            }
            auto be = [&](int o) { return float((b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]); };
            w = be(16);
            h = be(20);
            return true;
        }
    }

    const Texture& Get(const std::string& path)
    {
        if (path.empty()) {
            return empty;
        }
        if (auto it = cache.find(path); it != cache.end()) {
            return it->second;
        }
        Texture t;
        if (PngSize(path, t.w, t.h)) {
            t.id = SKSEMenuFramework::LoadTexture(path, { t.w, t.h });
        }
        if (!t) {
            logger::warn("Texture not loaded: {} (missing file, or not a PNG)", path);
        }
        return cache.emplace(path, t).first->second;
    }

    const Texture& Pick(const std::vector<std::string>& candidates, float drawSize, bool byHeight)
    {
        const Texture* best = nullptr;
        const Texture* largest = nullptr;
        auto           dim = [&](const Texture* t) { return byHeight ? t->h : t->w; };
        for (auto& c : candidates) {
            const auto& t = Get(c);
            if (!t) continue;
            if (!largest || dim(&t) > dim(largest)) largest = &t;
            if (dim(&t) >= drawSize - 0.5f && (!best || dim(&t) < dim(best))) best = &t;
        }
        return best ? *best : (largest ? *largest : empty);
    }

    void PushFontPx(float px)
    {
        const auto& cfg = Config::Get();
        float       size = cfg.fontSizes.back();
        for (float s : cfg.fontSizes) {
            if (s >= px - 0.5f) { size = s; break; }
        }
        auto before = ImGuiMCP::GetFont();
        SKSEMenuFramework::PushFont(std::format("{}{}", cfg.fontPrefix, static_cast<int>(size)));
        fontPushed = ImGuiMCP::GetFont() != before;
        ImGuiMCP::SetWindowFontScale(fontPushed ? std::min(1.0f, px / size) : px / ImGuiMCP::GetFontSize());
    }

    void PopFontPx()
    {
        ImGuiMCP::SetWindowFontScale(1.0f);
        if (fontPushed) {
            FontAwesome::Pop();  // SMF's pop for fonts pushed by name
            fontPushed = false;
        }
    }
}
