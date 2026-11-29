#include "text_render.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <sstream>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <opencv2/imgproc.hpp>

#include "logger.h"
#include "util.h"

namespace tiktokcliper {
namespace {

std::vector<std::uint32_t> decode_utf8(std::string_view text) {
    std::vector<std::uint32_t> codepoints;
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::uint32_t cp = 0;
        std::size_t length = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0u) == 0xC0u) {
            cp = c & 0x1Fu;
            length = 2;
        } else if ((c & 0xF0u) == 0xE0u) {
            cp = c & 0x0Fu;
            length = 3;
        } else if ((c & 0xF8u) == 0xF0u) {
            cp = c & 0x07u;
            length = 4;
        } else {
            ++i;
            continue;
        }
        if (i + length > text.size()) break;
        for (std::size_t j = 1; j < length; ++j) {
            const auto continuation = static_cast<unsigned char>(text[i + j]);
            if ((continuation & 0xC0u) != 0x80u) {
                cp = 0;
                break;
            }
            cp = (cp << 6) | (continuation & 0x3Fu);
        }
        if (cp != 0) codepoints.push_back(cp);
        i += length;
    }
    return codepoints;
}

void blend_mask(cv::Mat& image, const cv::Mat& mask, int offset_x, int offset_y,
                const cv::Scalar& color, double alpha) {
    if (mask.empty() || alpha <= 0.0) return;
    const int x0 = std::max(0, offset_x);
    const int y0 = std::max(0, offset_y);
    const int x1 = std::min(image.cols, offset_x + mask.cols);
    const int y1 = std::min(image.rows, offset_y + mask.rows);
    if (x1 <= x0 || y1 <= y0) return;
    for (int y = y0; y < y1; ++y) {
        auto* row = image.ptr<cv::Vec3b>(y);
        const auto* mask_row = mask.ptr<unsigned char>(y - offset_y);
        for (int x = x0; x < x1; ++x) {
            const double a = (mask_row[x - offset_x] / 255.0) * alpha;
            if (a <= 0.0) continue;
            auto& pixel = row[x];
            for (int channel = 0; channel < 3; ++channel) {
                pixel[channel] = static_cast<unsigned char>(std::clamp(
                    pixel[channel] * (1.0 - a) + color[channel] * a, 0.0, 255.0));
            }
        }
    }
}

} // namespace

struct FreeTypeFont::Impl {
    FT_Library library = nullptr;
    FT_Face face = nullptr;
    int pixel_size = 32;
    bool loaded = false;

    ~Impl() {
        if (face) FT_Done_Face(face);
        if (library) FT_Done_FreeType(library);
    }
};

FreeTypeFont::FreeTypeFont() : impl_(std::make_unique<Impl>()) {}

FreeTypeFont::~FreeTypeFont() = default;

bool FreeTypeFont::load(const std::string& path, int size) {
    if (!impl_) return false;
    impl_->pixel_size = std::max(8, size);
    if (FT_Init_FreeType(&impl_->library) != 0) {
        LOG_WARN("FreeType: не удалось инициализировать библиотеку");
        return false;
    }
    if (FT_New_Face(impl_->library, path.c_str(), 0, &impl_->face) != 0) {
        LOG_WARN("FreeType: не удалось открыть шрифт ", path);
        return false;
    }
    if (FT_Set_Pixel_Sizes(impl_->face, 0, static_cast<FT_UInt>(impl_->pixel_size)) != 0) {
        LOG_WARN("FreeType: не удалось задать размер шрифта");
        return false;
    }
    FT_Select_Charmap(impl_->face, FT_ENCODING_UNICODE);
    impl_->loaded = true;
    return true;
}

bool FreeTypeFont::valid() const {
    return impl_ && impl_->loaded && impl_->face;
}

int FreeTypeFont::pixel_size() const {
    return impl_ ? impl_->pixel_size : 0;
}

int FreeTypeFont::line_height() const {
    if (!valid()) return 0;
    const auto height = static_cast<int>(impl_->face->size->metrics.height >> 6);
    return std::max(impl_->pixel_size, static_cast<int>(height * 1.18));
}

int FreeTypeFont::measure(std::string_view text) const {
    if (!valid()) return 0;
    int width = 0;
    for (std::uint32_t codepoint : decode_utf8(text)) {
        if (FT_Load_Char(impl_->face, codepoint, FT_LOAD_DEFAULT) == 0) {
            width += static_cast<int>(impl_->face->glyph->advance.x >> 6);
        }
    }
    return width;
}

std::vector<std::string> FreeTypeFont::wrap(std::string_view text, int max_width) const {
    std::vector<std::string> lines;
    if (!valid() || max_width <= 0) {
        lines.emplace_back(text);
        return lines;
    }
    for (const auto& paragraph : split(text, '\n')) {
        std::string current;
        std::istringstream words(paragraph);
        std::string word;
        while (words >> word) {
            const std::string candidate = current.empty() ? word : current + " " + word;
            if (!current.empty() && measure(candidate) > max_width) {
                lines.push_back(current);
                current = word;
            } else {
                current = candidate;
            }
        }
        if (!current.empty()) lines.push_back(current);
    }
    if (lines.empty()) lines.emplace_back();
    return lines;
}

int FreeTypeFont::draw_block(cv::Mat& image,
                             std::string_view text,
                             int center_x,
                             int top_y,
                             int max_width,
                             const cv::Scalar& color,
                             int outline_px,
                             int shadow_px,
                             double shadow_alpha) {
    if (!valid() || image.empty() || text.empty()) return 0;
    const auto lines = wrap(text, max_width);
    const int line_h = line_height();
    const int ascent = static_cast<int>(impl_->face->size->metrics.ascender >> 6);
    const int block_h = std::max(line_h, static_cast<int>(lines.size()) * line_h);
    const int block_w = std::max(1, max_width);
    cv::Mat mask(block_h, block_w, CV_8UC1, cv::Scalar(0));

    for (std::size_t line_index = 0; line_index < lines.size(); ++line_index) {
        const auto codepoints = decode_utf8(lines[line_index]);
        int line_width = 0;
        for (std::uint32_t cp : codepoints) {
            if (FT_Load_Char(impl_->face, cp, FT_LOAD_DEFAULT) == 0) {
                line_width += static_cast<int>(impl_->face->glyph->advance.x >> 6);
            }
        }
        int pen_x = std::max(0, (block_w - line_width) / 2);
        const int baseline = ascent + static_cast<int>(line_index) * line_h;
        for (std::uint32_t cp : codepoints) {
            if (FT_Load_Char(impl_->face, cp, FT_LOAD_RENDER) != 0) continue;
            FT_GlyphSlot glyph = impl_->face->glyph;
            const int gx = pen_x + glyph->bitmap_left;
            const int gy = baseline - glyph->bitmap_top;
            if (glyph->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY &&
                glyph->bitmap.pitch > 0) {
                for (unsigned row = 0; row < glyph->bitmap.rows; ++row) {
                    const int y = gy + static_cast<int>(row);
                    if (y < 0 || y >= mask.rows) continue;
                    const unsigned char* source =
                        glyph->bitmap.buffer + row * glyph->bitmap.pitch;
                    for (unsigned col = 0; col < glyph->bitmap.width; ++col) {
                        const int x = gx + static_cast<int>(col);
                        if (x < 0 || x >= mask.cols) continue;
                        mask.at<unsigned char>(y, x) = std::max(
                            mask.at<unsigned char>(y, x), source[col]);
                    }
                }
            }
            pen_x += static_cast<int>(glyph->advance.x >> 6);
        }
    }

    const int origin_x = center_x - block_w / 2;
    if (shadow_px > 0) {
        cv::Mat shadow;
        const int size = std::max(1, shadow_px * 2 + 1);
        cv::dilate(mask, shadow, cv::getStructuringElement(cv::MORPH_ELLIPSE, {size, size}));
        cv::GaussianBlur(shadow, shadow, {size * 2 + 1, size * 2 + 1}, 0);
        blend_mask(image, shadow, origin_x + shadow_px + 2, top_y + shadow_px + 3,
                   cv::Scalar(0, 0, 0), shadow_alpha);
    }
    if (outline_px > 0) {
        cv::Mat outline;
        const int size = std::max(1, outline_px * 2 + 1);
        cv::dilate(mask, outline, cv::getStructuringElement(cv::MORPH_ELLIPSE, {size, size}));
        blend_mask(image, outline, origin_x, top_y, cv::Scalar(0, 0, 0), 1.0);
    }
    blend_mask(image, mask, origin_x, top_y, color, 1.0);
    return block_h;
}

std::string find_font_file(const std::vector<std::filesystem::path>& preferred) {
    std::error_code ec;
    for (const auto& path : preferred) {
        if (std::filesystem::is_regular_file(path, ec)) return path_to_utf8(path);
    }
    const std::vector<std::filesystem::path> system_fonts = {
#ifdef _WIN32
        "C:/Windows/Fonts/Montserrat-Bold.ttf",
        "C:/Windows/Fonts/arialbd.ttf",
        "C:/Windows/Fonts/segoeuib.ttf",
        "C:/Windows/Fonts/calibrib.ttf"
#else
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
        "/Library/Fonts/Arial Bold.ttf"
#endif
    };
    for (const auto& path : system_fonts) {
        if (std::filesystem::is_regular_file(path, ec)) return path_to_utf8(path);
    }
    return {};
}

} // namespace tiktokcliper
