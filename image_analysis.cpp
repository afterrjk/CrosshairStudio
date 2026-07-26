#define NOMINMAX

#include "image_analysis.h"

#include <algorithm>
#include <array>
#include <cmath>

using namespace Gdiplus;

namespace ImageAnalysis {

bool IsTintable(Image* image) {
    if (!image || image->GetLastStatus() != Ok || image->GetWidth() < 1 || image->GetHeight() < 1)
        return false;

    const int sourceWidth = (int)image->GetWidth();
    const int sourceHeight = (int)image->GetHeight();
    const float scale = std::min(1.0f, std::min(128.0f / sourceWidth, 128.0f / sourceHeight));
    const int width = std::max(1, (int)std::round(sourceWidth * scale));
    const int height = std::max(1, (int)std::round(sourceHeight * scale));
    Bitmap sample(width, height, PixelFormat32bppARGB);
    Graphics graphics(&sample);
    graphics.Clear(Color(0, 0, 0, 0));
    graphics.SetCompositingMode(CompositingModeSourceCopy);
    graphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    graphics.DrawImage(image, 0, 0, width, height);

    BitmapData data = {};
    Rect bounds(0, 0, width, height);
    if (sample.LockBits(&bounds, ImageLockModeRead, PixelFormat32bppARGB, &data) != Ok) return false;

    std::array<double, 24> hueWeights = {};
    std::array<int, 16> grayBins = {};
    double chromaticWeight = 0.0;
    int visible = 0, neutral = 0;
    for (int y = 0; y < height; ++y) {
        const BYTE* row = static_cast<const BYTE*>(data.Scan0) + y * data.Stride;
        for (int x = 0; x < width; ++x) {
            const BYTE* pixel = row + x * 4;
            int b = pixel[0], g = pixel[1], r = pixel[2], a = pixel[3];
            if (a < 24) continue;
            ++visible;
            int maximum = std::max(r, std::max(g, b));
            int minimum = std::min(r, std::min(g, b));
            int chroma = maximum - minimum;
            if (chroma < 24) {
                ++neutral;
                ++grayBins[std::min(15, (r + g + b) / 48)];
                continue;
            }
            double hue = 0.0;
            if (maximum == r) hue = 60.0 * std::fmod((g - b) / (double)chroma, 6.0);
            else if (maximum == g) hue = 60.0 * ((b - r) / (double)chroma + 2.0);
            else hue = 60.0 * ((r - g) / (double)chroma + 4.0);
            if (hue < 0.0) hue += 360.0;
            int bin = std::min(23, (int)(hue / 15.0));
            double weight = (a / 255.0) * (chroma / 255.0);
            hueWeights[bin] += weight;
            chromaticWeight += weight;
        }
    }
    sample.UnlockBits(&data);
    if (visible < 4) return false;

    if (chromaticWeight > 1.0) {
        double dominant = 0.0;
        for (int i = 0; i < 24; ++i) {
            dominant = std::max(dominant, hueWeights[(i + 23) % 24] + hueWeights[i] +
                hueWeights[(i + 1) % 24]);
        }
        return dominant / chromaticWeight >= 0.90 && neutral <= visible * 0.35;
    }

    int occupiedBins = 0, strongest[3] = {};
    for (int count : grayBins) {
        if (count > 0) ++occupiedBins;
        if (count > strongest[0]) { strongest[2] = strongest[1]; strongest[1] = strongest[0]; strongest[0] = count; }
        else if (count > strongest[1]) { strongest[2] = strongest[1]; strongest[1] = count; }
        else if (count > strongest[2]) strongest[2] = count;
    }
    int dominantGray = strongest[0] + strongest[1] + strongest[2];
    double coverage = visible / (double)(width * height);
    return occupiedBins <= 6 && dominantGray >= visible * 0.90 && coverage <= 0.72;
}

}  // namespace ImageAnalysis
