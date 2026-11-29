#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <opencv2/core.hpp>

namespace tiktokcliper {

class FreeTypeFont {
public:
    FreeTypeFont();
    ~FreeTypeFont();
    FreeTypeFont(const FreeTypeFont&) = delete;
    FreeTypeFont& operator=(const FreeTypeFont&) = delete;

    bool load(const std::string& path, int pixel_size);
    bool valid() const;
    int pixel_size() const;
    int line_height() const;
    int measure(std::string_view text) const;
    std::vector<std::string> wrap(std::string_view text, int max_width) const;

    // Draws a centered block. `top_y` is the top of the first line. Returns the
    // height of the rendered block in pixels. UTF-8 is supported.
    int draw_block(cv::Mat& image,
                   std::string_view text,
                   int center_x,
                   int top_y,
                   int max_width,
                   const cv::Scalar& color,
                   int outline_px = 2,
                   int shadow_px = 1,
                   double shadow_alpha = 0.55);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

std::string find_font_file(const std::vector<std::filesystem::path>& preferred);

} // namespace tiktokcliper
