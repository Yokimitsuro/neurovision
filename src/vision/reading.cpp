#include "vision/reading.hpp"

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>

#include <algorithm>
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

std::wstring recognize(const OcrEngine& engine, const RegionPixels& pixels) {
    const auto& area = pixels.request.region;
    const auto size = static_cast<std::uint32_t>(pixels.bgra.size());
    Buffer buffer(size);
    buffer.Length(size);
    std::memcpy(buffer.data(), pixels.bgra.data(), size);
    const auto bitmap = SoftwareBitmap::CreateCopyFromBuffer(buffer, BitmapPixelFormat::Bgra8,
                                                            area.right - area.left, area.bottom - area.top,
                                                            BitmapAlphaMode::Ignore);
    auto result = engine.RecognizeAsync(bitmap).get();
    std::wstring text;
    for (const auto& line : result.Lines()) {
        if (!text.empty()) {
            text += L"\r\n";
        }
        text += line.Text().c_str();
    }
    return text;
}

}  // namespace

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
        auto engine = OcrEngine::TryCreateFromUserProfileLanguages();
        if (!engine) {
            const auto languages = OcrEngine::AvailableRecognizerLanguages();
            if (languages.Size()) {
                engine = OcrEngine::TryCreateFromLanguage(languages.GetAt(0));
            }
        }
        if (!engine) {
            on_status_(false, L"Windows no tiene un idioma de lectura disponible.");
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
        on_status_(false, L"Lectura de Windows indisponible. " + std::wstring(error.message().c_str()));
    } catch (const std::exception&) {
        ready_ = false;
        on_status_(false, L"La lectura local se detuvo por un error.");
    }
}

}  // namespace neurovision
