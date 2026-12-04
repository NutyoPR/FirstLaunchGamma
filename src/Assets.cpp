#include "Assets.h"
#include "Config.h"

#include <d3d11.h>
#include <wrl/client.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_TGA
#define STBI_ONLY_BMP
#include <stb_image.h>

namespace Assets
{
    namespace
    {
        // decoded source image, 5 floats per pixel: r*wt, g*wt, b*wt, a, wt  (wt = a + eps)
        // Weighting colour by alpha avoids dark fringes; the eps keeps a colour for fully clear pixels.
        struct Source
        {
            int                w = 0, h = 0;
            std::vector<float> px;
            bool               tried = false;
        };

        constexpr float kEps = 1.0f / 1024.0f;

        std::unordered_map<std::string, Source>  sources;
        // A texture plus the D3D view that owns it: dropping the entry releases it, no manual Release().
        struct Owned
        {
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
            Texture                                          tex;
        };

        std::unordered_map<std::string, Owned> textures;   // key: path#height
        std::unordered_map<std::string, Owned> ditherTex;  // key: path#height#k{h|l}
        std::unordered_map<std::string, std::vector<std::uint8_t>> pixels;  // key: path#height, RGBA kept for dithering
        const Texture                            empty{};
        bool                                     fontPushed = false;

        std::filesystem::path GameDir()
        {
            wchar_t exe[MAX_PATH * 4]{};
            GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
            return std::filesystem::path(exe).parent_path();
        }

        // needPixels=false only fills w/h (decoded pixels are dropped after use to save memory)
        Source& Load(const std::string& path, bool needPixels)
        {
            auto& s = sources[path];
            if (s.tried && (!needPixels || !s.px.empty() || s.w == 0)) {
                return s;
            }
            s.tried = true;
            std::ifstream f(GameDir() / std::filesystem::path(reinterpret_cast<const char8_t*>(path.c_str())), std::ios::binary);
            if (!f) {
                logger::warn("Image not found: {}", path);
                return s;
            }
            std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(f)), {});
            int  w = 0, h = 0, n = 0;
            if (!needPixels) {  // size only: read the header, don't decode
                if (stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &n)) {
                    s.w = w;
                    s.h = h;
                } else {
                    logger::warn("Can't read image {} ({})", path, stbi_failure_reason());
                }
                return s;
            }
            auto data = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &n, 4);
            if (!data) {
                logger::warn("Can't decode image {} ({})", path, stbi_failure_reason());
                return s;
            }
            s.w = w;
            s.h = h;
            s.px.resize(static_cast<size_t>(w) * h * 5);
            for (size_t i = 0, n4 = static_cast<size_t>(w) * h; i < n4; ++i) {
                const float a = data[i * 4 + 3] / 255.0f, wt = a + kEps;
                s.px[i * 5 + 0] = data[i * 4 + 0] / 255.0f * wt;
                s.px[i * 5 + 1] = data[i * 4 + 1] / 255.0f * wt;
                s.px[i * 5 + 2] = data[i * 4 + 2] / 255.0f * wt;
                s.px[i * 5 + 3] = a;
                s.px[i * 5 + 4] = wt;
            }
            stbi_image_free(data);
            return s;
        }

        // Area (box) filter along one axis, exact fractional coverage. Good for any downscale ratio.
        std::vector<float> ResizeAxis(const std::vector<float>& in, int w, int h, int outLen, bool horizontal)
        {
            const int inLen = horizontal ? w : h, other = horizontal ? h : w;
            const int ow = horizontal ? outLen : w, oh = horizontal ? h : outLen;
            std::vector<float> out(static_cast<size_t>(ow) * oh * 5, 0.0f);
            const double scale = static_cast<double>(inLen) / outLen;
            for (int o = 0; o < outLen; ++o) {
                const double s0 = o * scale, s1 = (o + 1) * scale;
                for (int i = static_cast<int>(s0); i < std::min(inLen, static_cast<int>(std::ceil(s1))); ++i) {
                    const float wgt = static_cast<float>((std::min<double>(s1, i + 1) - std::max<double>(s0, i)) / scale);
                    if (wgt <= 0.0f) continue;
                    for (int k = 0; k < other; ++k) {
                        const size_t src = horizontal ? (static_cast<size_t>(k) * w + i) : (static_cast<size_t>(i) * w + k);
                        const size_t dst = horizontal ? (static_cast<size_t>(k) * ow + o) : (static_cast<size_t>(o) * ow + k);
                        for (int c = 0; c < 5; ++c) out[dst * 5 + c] += in[src * 5 + c] * wgt;
                    }
                }
            }
            return out;
        }

        std::vector<std::uint8_t> Resample(const Source& s, int dw, int dh)
        {
            std::vector<float> px = s.px;
            int                w = s.w, h = s.h;
            if (dw != w) { px = ResizeAxis(px, w, h, dw, true); w = dw; }
            if (dh != h) { px = ResizeAxis(px, w, h, dh, false); h = dh; }

            std::vector<std::uint8_t> rgba(static_cast<size_t>(w) * h * 4);
            auto q = [](float v) { return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
            for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i) {
                const float wt = std::max(px[i * 5 + 4], 1e-8f);
                rgba[i * 4 + 0] = q(px[i * 5 + 0] / wt);
                rgba[i * 4 + 1] = q(px[i * 5 + 1] / wt);
                rgba[i * 4 + 2] = q(px[i * 5 + 2] / wt);
                rgba[i * 4 + 3] = q(px[i * 5 + 3]);
            }
            return rgba;
        }

        Owned Upload(const std::vector<std::uint8_t>& rgba, int w, int h)
        {
            auto device = reinterpret_cast<ID3D11Device*>(RE::BSGraphics::Renderer::GetDevice());
            if (!device || rgba.empty()) {
                return {};
            }
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = static_cast<UINT>(w);
            desc.Height = static_cast<UINT>(h);
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;  // not _SRGB: values go to the screen unchanged
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA                  init{ rgba.data(), static_cast<UINT>(w * 4), 0 };
            Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;  // the view keeps it alive
            Owned                                   o;
            if (FAILED(device->CreateTexture2D(&desc, &init, &tex))) {
                logger::error("CreateTexture2D failed ({}x{})", w, h);
                return {};
            }
            if (FAILED(device->CreateShaderResourceView(tex.Get(), nullptr, &o.srv))) {
                logger::error("CreateShaderResourceView failed");
                return {};
            }
            o.tex = { reinterpret_cast<ImGuiMCP::ImTextureID>(o.srv.Get()), static_cast<float>(w), static_cast<float>(h) };
            return o;
        }

        // pixel size Get() draws `path` at
        std::pair<int, int> Dims(const Source& s, float drawHeight)
        {
            int dh = s.h, dw = s.w;
            if (drawHeight > 0.5f && drawHeight < s.h) {
                dh = std::max(1, static_cast<int>(std::lround(drawHeight)));
                dw = std::max(1, static_cast<int>(std::lround(static_cast<double>(s.w) * dh / s.h)));
            }
            return { dw, dh };
        }
    }

    std::pair<float, float> Size(const std::string& path)
    {
        if (path.empty()) return { 0.0f, 0.0f };
        const auto& s = Load(path, false);
        return { static_cast<float>(s.w), static_cast<float>(s.h) };
    }

    const Texture& Get(const std::string& path, float drawHeight, bool keepPixels)
    {
        if (path.empty()) {
            return empty;
        }
        auto& s = Load(path, false);
        if (s.w <= 0 || s.h <= 0) {
            return empty;
        }
        const auto [dw, dh] = Dims(s, drawHeight);
        const auto key = std::format("{}#{}", path, dh);
        if (auto it = textures.find(key); it != textures.end()) {
            return it->second.tex;
        }
        if (!RE::BSGraphics::Renderer::GetDevice()) {
            return empty;  // too early: try again next frame instead of caching a failure
        }
        auto& src = Load(path, true);
        auto  rgba = src.px.empty() ? std::vector<std::uint8_t>{} : Resample(src, dw, dh);
        src.px.clear();  // the decoded source isn't needed again
        src.px.shrink_to_fit();
        auto o = Upload(rgba, dw, dh);
        if (o.tex) {
            logger::info("Texture {} ({}x{}) -> {}x{}", path, src.w, src.h, dw, dh);
        }
        if (keepPixels && !rgba.empty()) {
            pixels[key] = std::move(rgba);  // GetDither masks these instead of decoding the file again
        }
        return textures.emplace(key, std::move(o)).first->second.tex;
    }

    const Texture& GetDither(const std::string& path, float drawHeight, int k, bool high)
    {
        if (path.empty() || k <= 0 || k >= 16) {
            return empty;
        }
        auto& s = Load(path, false);
        if (s.w <= 0 || s.h <= 0) {
            return empty;
        }
        const auto [dw, dh] = Dims(s, drawHeight);
        const auto baseKey = std::format("{}#{}", path, dh);
        const auto key = std::format("{}#{}{}", baseKey, k, high ? 'h' : 'l');
        if (auto it = ditherTex.find(key); it != ditherTex.end()) {
            return it->second.tex;
        }
        auto px = pixels.find(baseKey);
        if (px == pixels.end()) {  // base texture was made without keepPixels (or freed): make the pixels once
            if (!RE::BSGraphics::Renderer::GetDevice()) {
                return empty;
            }
            auto& src = Load(path, true);
            if (src.px.empty()) {
                return ditherTex.emplace(key, Owned{}).first->second.tex;
            }
            px = pixels.emplace(baseKey, Resample(src, dw, dh)).first;
            src.px.clear();
            src.px.shrink_to_fit();
        }
        // 4x4 Bayer matrix: each threshold 0..15 once per tile, spread as evenly as possible
        static constexpr int bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
        auto rgba = px->second;
        for (int y = 0; y < dh; ++y) {
            for (int x = 0; x < dw; ++x) {
                if ((bayer[y & 3][x & 3] < k) != high) rgba[(static_cast<size_t>(y) * dw + x) * 4 + 3] = 0;
            }
        }
        return ditherTex.emplace(key, Upload(rgba, dw, dh)).first->second.tex;
    }

    void TrimDither(size_t maxTextures)
    {
        if (ditherTex.size() > maxTextures) ditherTex.clear();
    }

    void ReleaseDither()
    {
        ditherTex.clear();
        pixels.clear();
    }

    void PushFontPx(float px)
    {
        const auto& cfg = Config::Get();
        px = std::max(1.0f, px);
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
