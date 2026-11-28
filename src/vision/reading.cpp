#include "vision/reading.hpp"

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <string_view>

namespace neurovision {
namespace {

using winrt::Windows::Graphics::Imaging::BitmapAlphaMode;
using winrt::Windows::Graphics::Imaging::BitmapPixelFormat;
using winrt::Windows::Graphics::Imaging::SoftwareBitmap;
using winrt::Windows::Media::Ocr::OcrEngine;
using winrt::Windows::Storage::Streams::Buffer;

constexpr int failure_limit = 8;
constexpr int enlarge_height = 256;
constexpr double small_letter_height = 10;

bool contains_word(std::wstring_view text, std::wstring_view word) {
    for (auto pos = text.find(word); pos != text.npos; pos = text.find(word, pos + word.size())) {
        const auto end = pos + word.size();
        if ((pos == 0 || !std::iswalnum(text[pos - 1])) && (end == text.size() || !std::iswalnum(text[end]))) {
            return true;
        }
    }
    return false;
}

ReadingKind classify(std::wstring text) {
    CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    for (const auto* term : {L"error", L"fallo", L"falló", L"failed", L"exception", L"excepción", L"erreur", L"échec"}) {
        if (contains_word(text, term)) {
            return ReadingKind::possible_error;
        }
    }
    for (const auto* term : {L"aviso", L"advertencia", L"alerta", L"warning", L"notice", L"alerte", L"avertissement"}) {
        if (contains_word(text, term)) {
            return ReadingKind::notice;
        }
    }
    return ReadingKind::text;
}

// Doubles a crop with bilinear filtering. Windows OCR misses text whose letters are only a few pixels tall.
std::vector<std::uint8_t> enlarged(const std::vector<std::uint8_t>& bgra, int width, int height) {
    std::vector<std::uint8_t> result(static_cast<std::size_t>(width) * height * 16);
    auto* target = result.data();
    for (int y = 0; y < height * 2; ++y) {
        const float source_y = std::max(0.0f, (y + 0.5f) / 2 - 0.5f);
        const int top = static_cast<int>(source_y);
        const int bottom = std::min(top + 1, height - 1);
        const float down = source_y - top;
        for (int x = 0; x < width * 2; ++x) {
            const float source_x = std::max(0.0f, (x + 0.5f) / 2 - 0.5f);
            const int left = static_cast<int>(source_x);
            const int right = std::min(left + 1, width - 1);
            const float across = source_x - left;
            const auto* a = bgra.data() + (static_cast<std::size_t>(top) * width + left) * 4;
            const auto* b = bgra.data() + (static_cast<std::size_t>(top) * width + right) * 4;
            const auto* c = bgra.data() + (static_cast<std::size_t>(bottom) * width + left) * 4;
            const auto* d = bgra.data() + (static_cast<std::size_t>(bottom) * width + right) * 4;
            for (int channel = 0; channel < 4; ++channel) {
                const float upper = a[channel] + (b[channel] - a[channel]) * across;
                const float lower = c[channel] + (d[channel] - c[channel]) * across;
                *target++ = static_cast<std::uint8_t>(upper + (lower - upper) * down + 0.5f);
            }
        }
    }
    return result;
}

struct Recognition {
    std::wstring text;
    std::vector<TextLine> lines;
    double letter_height = 0;  // Median word height in source pixels.
};

// The OCR engine for the user's languages, or the first installed one; empty when none is installed.
OcrEngine user_engine() {
    auto engine = OcrEngine::TryCreateFromUserProfileLanguages();
    if (!engine) {
        const auto languages = OcrEngine::AvailableRecognizerLanguages();
        if (languages.Size()) {
            engine = OcrEngine::TryCreateFromLanguage(languages.GetAt(0));
        }
    }
    return engine;
}

Recognition read_pixels(const OcrEngine& engine, const std::vector<std::uint8_t>& bgra, int width, int height,
                        int scale) {
    const auto size = static_cast<std::uint32_t>(bgra.size());
    Buffer buffer(size);
    buffer.Length(size);
    std::memcpy(buffer.data(), bgra.data(), size);
    const auto bitmap = SoftwareBitmap::CreateCopyFromBuffer(buffer, BitmapPixelFormat::Bgra8, width, height,
                                                            BitmapAlphaMode::Ignore);
    const auto result = engine.RecognizeAsync(bitmap).get();
    Recognition recognition;
    std::vector<double> heights;
    for (const auto& line : result.Lines()) {
        if (!recognition.text.empty()) {
            recognition.text += L"\r\n";
        }
        recognition.text += line.Text().c_str();
        // A line's box joins its words, in the pixels of the image before any enlargement.
        double left = width, top = height, right = 0, bottom = 0;
        for (const auto& word : line.Words()) {
            const auto box = word.BoundingRect();
            heights.push_back(box.Height / scale);
            left = std::min<double>(left, box.X);
            top = std::min<double>(top, box.Y);
            right = std::max<double>(right, box.X + box.Width);
            bottom = std::max<double>(bottom, box.Y + box.Height);
        }
        recognition.lines.push_back({line.Text().c_str(),
            Rect{static_cast<int>(left / scale), static_cast<int>(top / scale),
                 static_cast<int>(std::ceil(right / scale)), static_cast<int>(std::ceil(bottom / scale))}});
    }
    if (!heights.empty()) {
        std::ranges::nth_element(heights, heights.begin() + heights.size() / 2);
        recognition.letter_height = heights[heights.size() / 2];
    }
    return recognition;
}

std::size_t readable_characters(std::wstring_view text) {
    return static_cast<std::size_t>(std::ranges::count_if(text, [](wchar_t ch) { return std::iswalnum(ch) != 0; }));
}

std::wstring recognize(const OcrEngine& engine, const RegionPixels& pixels) {
    const auto& area = pixels.request.region;
    const int width = area.right - area.left;
    const int height = area.bottom - area.top;
    auto first = read_pixels(engine, pixels.bgra, width, height, 1);
    // Enlarging recovers letters only a few pixels tall but can misread larger ones, so it is a second
    // attempt for small or missing text and wins only when it recognizes more characters.
    const bool tiny_text = first.text.empty() || first.letter_height < small_letter_height;
    if (!tiny_text || height > enlarge_height || width * 2 > static_cast<int>(OcrEngine::MaxImageDimension()) ||
        pixels.bgra.size() != static_cast<std::size_t>(width) * height * 4) {
        return first.text;
    }
    auto second = read_pixels(engine, enlarged(pixels.bgra, width, height), width * 2, height * 2, 2);
    return readable_characters(second.text) > readable_characters(first.text) ? second.text : first.text;
}

}  // namespace

std::optional<TextLayout> read_text(const std::vector<std::uint8_t>& bgra, int width, int height) {
    if (width <= 0 || height <= 0 || bgra.size() != static_cast<std::size_t>(width) * height * 4) {
        return std::nullopt;
    }
    const auto engine = user_engine();
    if (!engine) {
        return std::nullopt;
    }
    auto best = read_pixels(engine, bgra, width, height, 1);
    const auto largest = static_cast<int>(OcrEngine::MaxImageDimension());
    if ((best.text.empty() || best.letter_height < small_letter_height) && width * 2 <= largest &&
        height * 2 <= largest) {
        auto second = read_pixels(engine, enlarged(bgra, width, height), width * 2, height * 2, 2);
        if (readable_characters(second.text) > readable_characters(best.text)) {
            best = std::move(second);
        }
    }
    return TextLayout{engine.RecognizerLanguage().LanguageTag().c_str(), std::move(best.lines)};
}

bool RegionReadback::capture(ID3D11Texture2D* source, ReadRequest request) {
    const auto& rect = request.region;
    if (count_ == slots_.size() || rect.right - rect.left > max_width || rect.bottom - rect.top > max_height) {
        return false;
    }
    auto& slot = slots_[(head_ + count_) % slots_.size()];
    if (!slot.texture) {
        D3D11_TEXTURE2D_DESC description{};
        description.Width = max_width;
        description.Height = max_height;
        description.MipLevels = description.ArraySize = description.SampleDesc.Count = 1;
        description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        description.Usage = D3D11_USAGE_STAGING;
        description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check(gpu_.device->CreateTexture2D(&description, nullptr, &slot.texture), "Create region readback texture");
    }
    const D3D11_BOX box{static_cast<UINT>(rect.left), static_cast<UINT>(rect.top), 0,
                       static_cast<UINT>(rect.right), static_cast<UINT>(rect.bottom), 1};
    gpu_.context->CopySubresourceRegion(slot.texture.Get(), 0, 0, 0, 0, source, 0, &box);
    gpu_.context->Flush();  // The next desktop update may never come after a short flash.
    slot.request = request;
    ++count_;
    return true;
}

std::vector<RegionPixels> RegionReadback::collect(bool wait) {
    std::vector<RegionPixels> samples;
    while (count_) {
        const auto& slot = slots_[head_];
        const auto& area = slot.request.region;
        const int rows = area.bottom - area.top;
        const auto row_bytes = static_cast<std::size_t>(area.right - area.left) * 4;
        RegionPixels pixels{slot.request, std::vector<std::uint8_t>(row_bytes * rows)};
        D3D11_MAPPED_SUBRESOURCE data{};
        const auto result = gpu_.context->Map(slot.texture.Get(), 0, D3D11_MAP_READ,
                                             wait ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &data);
        if (result == DXGI_ERROR_WAS_STILL_DRAWING) {
            break;
        }
        check(result, "Read selected region");
        const auto* source = static_cast<const std::uint8_t*>(data.pData);
        for (int row = 0; row < rows; ++row) {
            std::memcpy(pixels.bgra.data() + row * row_bytes, source + row * data.RowPitch, row_bytes);
        }
        gpu_.context->Unmap(slot.texture.Get(), 0);
        samples.push_back(std::move(pixels));
        head_ = (head_ + 1) % slots_.size();
        --count_;
    }
    return samples;
}

RegionReader::RegionReader(ResultSink on_reading, StatusSink on_status)
    : on_reading_(std::move(on_reading)), on_status_(std::move(on_status)), worker_([this] { run(); }) {}

RegionReader::~RegionReader() {
    {
        std::lock_guard lock(mutex_);
        closing_ = true;
    }
    available_.notify_one();
    worker_.join();
}

bool RegionReader::enqueue(RegionPixels sample) {
    {
        std::lock_guard lock(mutex_);
        if (closing_ || !ready_ || queue_.size() >= 6) {
            return false;
        }
        queue_.push_back(std::move(sample));
    }
    available_.notify_one();
    return true;
}

void RegionReader::run() {
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment {
            ~Apartment() { winrt::uninit_apartment(); }
        } apartment;
        const auto engine = user_engine();
        if (!engine) {
            on_status_(false, L"Windows has no text recognition language installed.");
            return;
        }
        on_status_(true, engine.RecognizerLanguage().DisplayName().c_str());
        ready_ = true;
        std::deque<std::pair<std::uint64_t, std::wstring>> recent;
        int failures = 0;
        while (true) {
            RegionPixels sample;
            {
                std::unique_lock lock(mutex_);
                available_.wait(lock, [&] { return closing_ || !queue_.empty(); });
                if (queue_.empty()) {
                    break;
                }
                sample = std::move(queue_.front());
                queue_.pop_front();
            }
            std::wstring text;
            try {
                text = recognize(engine, sample);
                failures = 0;
            } catch (const winrt::hresult_error&) {
                // One rejected crop must not end reading for the session; a persistent failure still does.
                if (++failures < failure_limit) {
                    continue;
                }
                throw;
            }
            if (text.empty() || std::ranges::find(recent, std::pair{sample.request.id, text}) != recent.end()) {
                continue;
            }
            if (recent.size() >= 128) {
                recent.pop_front();
            }
            recent.emplace_back(sample.request.id, text);
            on_reading_({sample.request, classify(text), std::move(text)});
        }
    } catch (const winrt::hresult_error& error) {
        ready_ = false;
        on_status_(false, L"Windows text recognition is unavailable. " + std::wstring(error.message().c_str()));
    } catch (const std::exception&) {
        ready_ = false;
        on_status_(false, L"Local text recognition stopped after an error.");
    }
}

}  // namespace neurovision
