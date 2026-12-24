// OpenSSL SHA-256/HMAC/PBKDF2 와 ICU NFKC 를 사용하는 SCRAM-SHA-256 계산 구현이다.
#include "hwdbodbc/protocol.hpp"
#include <array>
#include <charconv>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <unicode/unorm2.h>

namespace hwdbodbc {
namespace {
using Bytes = std::array<unsigned char, 32>;
void success(int status) { if (status != 1) throw DriverError("HY000", "Cryptographic operation failed."); }
template<class T> struct Wipe {
    T& value;
    ~Wipe() { if (!value.empty()) secure_zero(value.data(), value.size() * sizeof(typename T::value_type)); }
};
Bytes hash(std::string_view data) {
    Bytes result{};
    unsigned length = 0;
    success(EVP_Digest(data.data(), data.size(), result.data(), &length, EVP_sha256(), nullptr));
    if (length != result.size()) throw DriverError("HY000", "Cryptographic operation failed.");
    return result;
}
Bytes hmac(std::string_view key, std::string_view data) {
    Bytes result{};
    std::size_t length = 0;
    if (!EVP_Q_mac(nullptr, "HMAC", nullptr, "SHA256", nullptr, key.data(), key.size(),
        reinterpret_cast<const unsigned char*>(data.data()), data.size(), result.data(), result.size(), &length))
        throw DriverError("HY000", "Cryptographic operation failed.");
    if (length != result.size()) throw DriverError("HY000", "Cryptographic operation failed.");
    return result;
}
std::string view_bytes(const Bytes& data) { return std::string(reinterpret_cast<const char*>(data.data()), data.size()); }
std::string base64(std::string_view data) {
    static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    result.reserve((data.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < data.size(); i += 3) {
        const unsigned a = static_cast<unsigned char>(data[i]);
        const unsigned b = i + 1 < data.size() ? static_cast<unsigned char>(data[i + 1]) : 0;
        const unsigned c = i + 2 < data.size() ? static_cast<unsigned char>(data[i + 2]) : 0;
        result += table[a >> 2];
        result += table[((a & 3) << 4) | (b >> 4)];
        result += i + 1 < data.size() ? table[((b & 15) << 2) | (c >> 6)] : '=';
        result += i + 2 < data.size() ? table[c & 63] : '=';
    }
    return result;
}
std::string unbase64(const std::string& data) {
    auto value = [](char ch) -> int {
        if (ch >= 'A' && ch <= 'Z') return ch - 'A';
        if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
        if (ch >= '0' && ch <= '9') return ch - '0' + 52;
        if (ch == '+') return 62;
        if (ch == '/') return 63;
        return -1;
    };
    if (data.empty() || data.size() % 4) throw DriverError("08006", "Invalid SCRAM salt.", 8006);
    std::string result;
    result.reserve(data.size() / 4 * 3);
    for (std::size_t i = 0; i < data.size(); i += 4) {
        const bool last = i + 4 == data.size();
        const int a = value(data[i]), b = value(data[i + 1]);
        const int c = data[i + 2] == '=' ? -2 : value(data[i + 2]);
        const int d = data[i + 3] == '=' ? -2 : value(data[i + 3]);
        if (a < 0 || b < 0 || c == -1 || d == -1) throw DriverError("08006", "Invalid SCRAM salt.", 8006);
        if (c == -2 && d != -2) throw DriverError("08006", "Invalid SCRAM salt.", 8006);
        if ((c == -2 || d == -2) && !last) throw DriverError("08006", "Invalid SCRAM salt.", 8006);
        const unsigned combined = (static_cast<unsigned>(a) << 18) | (static_cast<unsigned>(b) << 12)
            | (static_cast<unsigned>(c < 0 ? 0 : c) << 6) | static_cast<unsigned>(d < 0 ? 0 : d);
        result += static_cast<char>((combined >> 16) & 0xff);
        if (c != -2) result += static_cast<char>((combined >> 8) & 0xff);
        if (d != -2) result += static_cast<char>(combined & 0xff);
    }
    if (base64(result) != data) throw DriverError("08006", "Invalid SCRAM salt.", 8006);
    return result;
}
std::map<char, std::string> attributes(const std::string& text) {
    std::map<char, std::string> result;
    std::size_t offset = 0;
    while (offset < text.size()) {
        const auto comma = text.find(',', offset);
        const auto end = comma == std::string::npos ? text.size() : comma;
        if (end - offset < 3 || text[offset + 1] != '=' || !result.emplace(text[offset], text.substr(offset + 2, end - offset - 2)).second)
            throw DriverError("08006", "Invalid SCRAM attributes.", 8006);
        offset = end + 1;
    }
    if (result.count('m')) throw DriverError("08006", "Unsupported mandatory SCRAM extension.", 8006);
    return result;
}
// 서버와 같은 NFKC 정규화를 한다. (rdbms/src/auth/scram.ts normalizePassword)
std::string normalize_password(std::string_view password) {
    const auto wide = utf16(password);
    UErrorCode status = U_ZERO_ERROR;
    const UNormalizer2* nfkc = unorm2_getNFKCInstance(&status);
    if (U_FAILURE(status) || !nfkc) throw DriverError("HY000", "Password normalization failed.");
    std::u16string output;
    std::size_t capacity = wide.size() * 4 + 32;
    for (;;) {
        output.resize(capacity);
        status = U_ZERO_ERROR;
        const int length = unorm2_normalize(nfkc, reinterpret_cast<const UChar*>(wide.data()), static_cast<int>(wide.size()),
            reinterpret_cast<UChar*>(output.data()), static_cast<int>(output.size()), &status);
        if (status == U_BUFFER_OVERFLOW_ERROR || (U_FAILURE(status) && length > static_cast<int>(output.size()))) {
            if (capacity > (1U << 24)) throw DriverError("HY000", "Password normalization failed.");
            capacity = static_cast<std::size_t>(length > 0 ? length : static_cast<int>(capacity * 2));
            continue;
        }
        if (U_FAILURE(status)) throw DriverError("22021", "Password normalization failed.");
        output.resize(static_cast<std::size_t>(length));
        break;
    }
    return utf8(output);
}
}
Scram::Scram(const std::string& user) {
    std::array<unsigned char, 24> random{};
    success(RAND_bytes(random.data(), static_cast<int>(random.size())));
    nonce_ = base64(std::string_view(reinterpret_cast<const char*>(random.data()), random.size()));
    std::string escaped;
    for (const auto byte : user) {
        if (byte == '=') escaped += "=3D";
        else if (byte == ',') escaped += "=2C";
        else escaped += byte;
    }
    first_ = "n=" + escaped + ",r=" + nonce_;
}
Scram::~Scram() { if (!signature_.empty()) secure_zero(signature_.data(), signature_.size()); }
std::string Scram::challenge(const std::string& server_first, std::string_view password) {
    const auto fields = attributes(server_first);
    if (!fields.count('r') || !fields.count('s') || !fields.count('i')) throw DriverError("08006", "Incomplete SCRAM challenge.", 8006);
    const auto& nonce = fields.at('r');
    if (nonce.size() <= nonce_.size() || nonce.compare(0, nonce_.size(), nonce_) != 0)
        throw DriverError("08006", "SCRAM server nonce verification failed.", 8006);
    unsigned iterations = 0;
    const auto& iteration_text = fields.at('i');
    const auto conversion = std::from_chars(iteration_text.data(), iteration_text.data() + iteration_text.size(), iterations);
    if (conversion.ec != std::errc() || conversion.ptr != iteration_text.data() + iteration_text.size() || iterations < 1 || iterations > 10000000)
        throw DriverError("08006", "Invalid SCRAM iteration count.", 8006);
    auto secret = normalize_password(password);
    Wipe<std::string> secret_wipe{secret};
    const auto salt = unbase64(fields.at('s'));
    if (salt.empty() || salt.size() > 65536) throw DriverError("08006", "Invalid SCRAM salt length.", 8006);
    Bytes salted{};
    Wipe<Bytes> salted_wipe{salted};
    success(PKCS5_PBKDF2_HMAC(secret.data(), static_cast<int>(secret.size()),
        reinterpret_cast<const unsigned char*>(salt.data()), static_cast<int>(salt.size()), static_cast<int>(iterations),
        EVP_sha256(), static_cast<int>(salted.size()), salted.data()));
    auto salted_text = view_bytes(salted);
    Wipe<std::string> salted_text_wipe{salted_text};
    auto client_key = hmac(salted_text, "Client Key");
    Wipe<Bytes> client_key_wipe{client_key};
    auto client_key_text = view_bytes(client_key);
    Wipe<std::string> client_key_text_wipe{client_key_text};
    auto stored_key = hash(client_key_text);
    Wipe<Bytes> stored_key_wipe{stored_key};
    auto stored_key_text = view_bytes(stored_key);
    Wipe<std::string> stored_key_text_wipe{stored_key_text};
    const auto final = "c=biws,r=" + nonce;
    const auto auth = first_ + "," + server_first + "," + final;
    auto client_signature = hmac(stored_key_text, auth);
    Wipe<Bytes> client_signature_wipe{client_signature};
    auto server_key = hmac(salted_text, "Server Key");
    Wipe<Bytes> server_key_wipe{server_key};
    auto server_key_text = view_bytes(server_key);
    Wipe<std::string> server_key_text_wipe{server_key_text};
    auto server_signature = hmac(server_key_text, auth);
    Wipe<Bytes> server_signature_wipe{server_signature};
    signature_ = base64(std::string_view(reinterpret_cast<char*>(server_signature.data()), server_signature.size()));
    for (std::size_t i = 0; i < client_key.size(); ++i) client_key[i] ^= client_signature[i];
    return final + ",p=" + base64(std::string_view(reinterpret_cast<char*>(client_key.data()), client_key.size()));
}
void Scram::verify(const std::string& final) const {
    const auto fields = attributes(final);
    if (!fields.count('v') || fields.count('e') || signature_.empty()) throw DriverError("08006", "SCRAM server signature verification failed.", 8006);
    const auto& signature = fields.at('v');
    unsigned difference = static_cast<unsigned>(signature.size() ^ signature_.size());
    for (std::size_t i = 0; i < signature_.size(); ++i) difference |= static_cast<unsigned char>(signature_[i])
        ^ static_cast<unsigned char>(i < signature.size() ? signature[i] : 0);
    if (difference) throw DriverError("08006", "SCRAM server signature verification failed.", 8006);
}
} // namespace hwdbodbc
