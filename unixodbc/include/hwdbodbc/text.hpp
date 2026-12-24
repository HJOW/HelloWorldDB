#pragma once
#include "hwdbodbc/odbc.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace hwdbodbc {
class DriverError : public std::runtime_error {
public:
    std::string state;
    SQLINTEGER native;
    DriverError(const char* code, const char* message, SQLINTEGER number = 0)
        : std::runtime_error(message), state(code), native(number) {}
    DriverError(const char* code, const std::string& message, SQLINTEGER number = 0)
        : std::runtime_error(message), state(code), native(number) {}
};

// 문자열은 모두 UTF-8(std::string) 또는 2바이트 UTF-16(std::u16string)으로만 다룬다.
/** UTF-8 바이트열을 검증하며 UTF-16 으로 바꾼다. 잘못된 시퀀스는 22021 이다. */
std::u16string utf16(std::string_view input);
/** UTF-16(서러게이트 쌍 포함)을 검증하며 UTF-8 로 바꾼다. 잘못된 쌍은 22021 이다. */
std::string utf8(std::u16string_view input);
/** ANSI 경로 입력을 UTF-8 로만 해석해 UTF-16 으로 바꾼다. 다른 로캘 추측은 하지 않는다. */
std::u16string decode_ansi(std::string_view input);
/** UTF-16 문자열을 ANSI 경로 출력용 UTF-8 바이트열로 바꾼다. */
std::string encode_ansi(std::u16string_view input);
/** 비밀번호 등 민감한 버퍼를 컴파일러 최적화로 제거되지 않게 0 으로 덮는다. */
void secure_zero(void* data, std::size_t size) noexcept;

/** SQLCHAR(UTF-8)/SQLWCHAR(UTF-16) 입력을 엄격히 UTF-8 로 읽는다. length 는 바이트 또는 코드 단위 수, SQL_NTS 는 NUL 종료이다. */
template<class Character>
std::string input_text(const Character* value, SQLLEN length) {
    if (length < 0 && length != SQL_NTS) throw DriverError("HY090", "Invalid string length.");
    if (!value) throw DriverError("HY009", "Invalid use of null pointer.");
    const auto count = length == SQL_NTS ? std::char_traits<Character>::length(value)
        : static_cast<std::size_t>(length);
    if (count > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
        throw DriverError("HY090", "String length exceeds the supported range.");
    if constexpr (sizeof(Character) == 2)
        return utf8(std::u16string_view(reinterpret_cast<const char16_t*>(value), count));
    else
        return utf8(decode_ansi(std::string_view(reinterpret_cast<const char*>(value), count)));
}

/** 출력 길이·버퍼 용량의 단위이다. W 함수의 문자열 길이는 코드 단위, 버퍼는 바이트를 쓰는 경우가 있어 따로 지정한다. */
enum class LengthUnit { code_units, bytes };

/** UTF-8 문자열을 응용 버퍼로 복사한다. 인자별 길이 단위를 지정하고 NUL 종료·서러게이트/UTF-8 경계 보존·잘림 01004 를 처리한다. */
template<class Character, class Length>
SQLRETURN output_text(std::string_view value, Character* output, SQLLEN capacity,
    Length* needed, LengthUnit unit = LengthUnit::code_units) {
    if (capacity < 0) throw DriverError("HY090", "Invalid buffer length.");
    const auto wide = utf16(value);
    std::basic_string<Character> encoded;
    if constexpr (sizeof(Character) == 2) {
        encoded.assign(reinterpret_cast<const Character*>(wide.data()), wide.size());
    } else {
        const auto narrow = utf8(wide);
        encoded.assign(reinterpret_cast<const Character*>(narrow.data()), narrow.size());
    }
    const auto multiplier = unit == LengthUnit::bytes ? sizeof(Character) : 1;
    const auto size = encoded.size() * multiplier;
    if (needed) *needed = static_cast<Length>((std::min)(size,
        static_cast<std::size_t>((std::numeric_limits<Length>::max)())));
    if (!output) return SQL_SUCCESS;
    const auto units = static_cast<std::size_t>(capacity) / multiplier;
    if (units == 0) return encoded.empty() ? SQL_SUCCESS : SQL_SUCCESS_WITH_INFO;
    auto copied = (std::min)(encoded.size(), units - 1);
    if constexpr (sizeof(Character) == 2) {
        // 잘린 출력의 마지막 코드 단위를 단독 high surrogate로 만들지 않는다.
        if (copied < encoded.size() && copied && encoded[copied - 1] >= 0xd800 && encoded[copied - 1] <= 0xdbff)
            --copied;
    } else if (copied < encoded.size()) {
        // UTF-8 다중 바이트 문자를 중간에서 자르지 않는다.
        const char* begin = reinterpret_cast<const char*>(encoded.data());
        std::size_t offset = 0;
        while (offset < copied) {
            const auto byte = static_cast<unsigned char>(begin[offset]);
            const auto width = byte < 0x80 ? 1U : byte < 0xe0 ? 2U : byte < 0xf0 ? 3U : 4U;
            if (offset + width > copied) { copied = offset; break; }
            offset += width;
        }
    }
    std::copy_n(encoded.data(), copied, output);
    output[copied] = 0;
    return copied < encoded.size() ? SQL_SUCCESS_WITH_INFO : SQL_SUCCESS;
}
} // namespace hwdbodbc
