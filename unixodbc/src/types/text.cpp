// 엄격한 UTF-8 <-> UTF-16 변환과 ANSI 경로(UTF-8 고정) 문자열 처리 구현이다.
#include "hwdbodbc/text.hpp"
#include <cstring>

namespace hwdbodbc {
namespace {
void validate_utf16(std::u16string_view input) {
    for (std::size_t i = 0; i < input.size(); ++i) {
        const auto value = input[i];
        if (value >= 0xd800 && value <= 0xdbff) {
            if (++i == input.size() || input[i] < 0xdc00 || input[i] > 0xdfff)
                throw DriverError("22021", "Invalid UTF-16 sequence.");
        } else if (value >= 0xdc00 && value <= 0xdfff) {
            throw DriverError("22021", "Invalid UTF-16 sequence.");
        }
    }
}
} // namespace

void secure_zero(void* data, std::size_t size) noexcept {
    if (!data || !size) return;
    volatile unsigned char* bytes = static_cast<volatile unsigned char*>(data);
    while (size--) *bytes++ = 0;
}

std::u16string utf16(std::string_view input) {
    std::u16string result;
    result.reserve(input.size());
    std::size_t i = 0;
    while (i < input.size()) {
        const auto first = static_cast<unsigned char>(input[i]);
        if (first < 0x80) {
            result.push_back(static_cast<char16_t>(first));
            ++i;
            continue;
        }
        unsigned code_point = 0;
        std::size_t width = 0;
        if (first >= 0xc2 && first <= 0xdf) { code_point = first & 0x1f; width = 2; }
        else if (first >= 0xe0 && first <= 0xef) { code_point = first & 0x0f; width = 3; }
        else if (first >= 0xf0 && first <= 0xf4) { code_point = first & 0x07; width = 4; }
        else throw DriverError("22021", "Invalid UTF-8 sequence.");
        if (i + width > input.size()) throw DriverError("22021", "Invalid UTF-8 sequence.");
        for (std::size_t k = 1; k < width; ++k) {
            const auto next = static_cast<unsigned char>(input[i + k]);
            if ((next & 0xc0) != 0x80) throw DriverError("22021", "Invalid UTF-8 sequence.");
            code_point = (code_point << 6) | (next & 0x3f);
        }
        if ((width == 3 && code_point < 0x800) || (width == 4 && code_point < 0x10000)
            || code_point > 0x10ffff || (code_point >= 0xd800 && code_point <= 0xdfff))
            throw DriverError("22021", "Invalid UTF-8 sequence.");
        if (code_point <= 0xffff) {
            result.push_back(static_cast<char16_t>(code_point));
        } else {
            code_point -= 0x10000;
            result.push_back(static_cast<char16_t>(0xd800 + (code_point >> 10)));
            result.push_back(static_cast<char16_t>(0xdc00 + (code_point & 0x3ff)));
        }
        i += width;
    }
    return result;
}

std::string utf8(std::u16string_view input) {
    validate_utf16(input);
    std::string result;
    result.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        unsigned code_point = input[i];
        if (code_point >= 0xd800 && code_point <= 0xdbff) {
            const unsigned low = input[++i];
            code_point = 0x10000 + ((code_point - 0xd800) << 10) + (low - 0xdc00);
        }
        if (code_point < 0x80) {
            result.push_back(static_cast<char>(code_point));
        } else if (code_point < 0x800) {
            result.push_back(static_cast<char>(0xc0 | (code_point >> 6)));
            result.push_back(static_cast<char>(0x80 | (code_point & 0x3f)));
        } else if (code_point < 0x10000) {
            result.push_back(static_cast<char>(0xe0 | (code_point >> 12)));
            result.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3f)));
            result.push_back(static_cast<char>(0x80 | (code_point & 0x3f)));
        } else {
            result.push_back(static_cast<char>(0xf0 | (code_point >> 18)));
            result.push_back(static_cast<char>(0x80 | ((code_point >> 12) & 0x3f)));
            result.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3f)));
            result.push_back(static_cast<char>(0x80 | (code_point & 0x3f)));
        }
    }
    return result;
}

// ANSI 경로는 UTF-8 로 고정한다. 다른 로캘로의 추측 변환은 하지 않는다.
std::u16string decode_ansi(std::string_view input) {
    return utf16(input);
}

std::string encode_ansi(std::u16string_view input) {
    return utf8(input);
}
} // namespace hwdbodbc
