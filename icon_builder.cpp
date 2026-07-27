#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define NOMINMAX

#include <windows.h>
#include <gdiplus.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <utility>
#include <vector>

using namespace Gdiplus;

#pragma pack(push, 1)
struct IconDirectory {
    std::uint16_t reserved;
    std::uint16_t type;
    std::uint16_t count;
};

struct IconDirectoryEntry {
    std::uint8_t width;
    std::uint8_t height;
    std::uint8_t colorCount;
    std::uint8_t reserved;
    std::uint16_t planes;
    std::uint16_t bitCount;
    std::uint32_t bytesInResource;
    std::uint32_t imageOffset;
};
#pragma pack(pop)

struct IconFrame {
    int size = 0;
    std::vector<std::uint8_t> bytes;
};

static IconFrame BuildFrame(Image& source, int size) {
    IconFrame frame;
    frame.size = size;

    Bitmap bitmap(size, size, PixelFormat32bppARGB);
    Graphics graphics(&bitmap);
    graphics.SetCompositingMode(CompositingModeSourceCopy);
    graphics.SetCompositingQuality(CompositingQualityHighQuality);
    graphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    graphics.Clear(Color(0, 0, 0, 0));

    const float sourceWidth = static_cast<float>(std::max<UINT>(1, source.GetWidth()));
    const float sourceHeight = static_cast<float>(std::max<UINT>(1, source.GetHeight()));
    const float scale = std::min(size / sourceWidth, size / sourceHeight);
    const float width = sourceWidth * scale;
    const float height = sourceHeight * scale;
    graphics.DrawImage(&source, RectF((size - width) * 0.5f, (size - height) * 0.5f, width, height));

    BITMAPINFOHEADER header = {};
    header.biSize = sizeof(header);
    header.biWidth = size;
    header.biHeight = size * 2;
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    header.biSizeImage = size * size * 4;

    const std::size_t pixelBytes = static_cast<std::size_t>(size) * size * 4;
    const std::size_t maskStride = static_cast<std::size_t>(((size + 31) / 32) * 4);
    const std::size_t maskBytes = maskStride * size;
    frame.bytes.resize(sizeof(header) + pixelBytes + maskBytes, 0);
    std::memcpy(frame.bytes.data(), &header, sizeof(header));

    Rect lockRect(0, 0, size, size);
    BitmapData data = {};
    if (bitmap.LockBits(&lockRect, ImageLockModeRead, PixelFormat32bppARGB, &data) != Ok) {
        frame.bytes.clear();
        return frame;
    }

    auto sourceRow = [&](int y) -> const std::uint8_t* {
        const auto* base = static_cast<const std::uint8_t*>(data.Scan0);
        if (data.Stride >= 0) return base + static_cast<std::size_t>(y) * data.Stride;
        return base + static_cast<std::size_t>(size - 1 - y) * (-data.Stride);
    };
    auto* destination = frame.bytes.data() + sizeof(header);
    for (int y = 0; y < size; ++y) {
        const std::uint8_t* row = sourceRow(size - 1 - y);
        std::memcpy(destination + static_cast<std::size_t>(y) * size * 4, row,
            static_cast<std::size_t>(size) * 4);
    }
    bitmap.UnlockBits(&data);
    return frame;
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) return 2;

    GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &input, nullptr) != Ok) return 3;

    int result = 0;
    {
        Image source(argv[1]);
        if (source.GetLastStatus() != Ok || source.GetWidth() == 0 || source.GetHeight() == 0) {
            result = 4;
        } else {
            const int sizes[] = {16, 20, 24, 32, 40, 48, 64, 96, 128, 256};
            std::vector<IconFrame> frames;
            for (int size : sizes) {
                IconFrame frame = BuildFrame(source, size);
                if (frame.bytes.empty()) {
                    result = 5;
                    break;
                }
                frames.push_back(std::move(frame));
            }

            if (result == 0) {
                FILE* output = _wfopen(argv[2], L"wb");
                if (!output) {
                    result = 6;
                } else {
                    IconDirectory directory = {0, 1, static_cast<std::uint16_t>(frames.size())};
                    std::fwrite(&directory, sizeof(directory), 1, output);
                    std::uint32_t offset = static_cast<std::uint32_t>(
                        sizeof(directory) + frames.size() * sizeof(IconDirectoryEntry));
                    for (const auto& frame : frames) {
                        IconDirectoryEntry entry = {};
                        entry.width = frame.size == 256 ? 0 : static_cast<std::uint8_t>(frame.size);
                        entry.height = frame.size == 256 ? 0 : static_cast<std::uint8_t>(frame.size);
                        entry.planes = 1;
                        entry.bitCount = 32;
                        entry.bytesInResource = static_cast<std::uint32_t>(frame.bytes.size());
                        entry.imageOffset = offset;
                        std::fwrite(&entry, sizeof(entry), 1, output);
                        offset += entry.bytesInResource;
                    }
                    for (const auto& frame : frames) {
                        std::fwrite(frame.bytes.data(), 1, frame.bytes.size(), output);
                    }
                    std::fclose(output);
                }
            }
        }
    }
    GdiplusShutdown(token);
    return result;
}
