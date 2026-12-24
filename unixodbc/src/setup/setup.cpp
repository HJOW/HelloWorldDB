// unixODBC Setup 라이브러리의 ConfigDSN(W)·ConfigDriver(W) 구현이다. odbc.ini 를 격리 환경에서 갱신한다.
// unixODBC Setup 라이브러리이다. (UO-12)
//
// ConfigDSN/ConfigDriver 로 DSN 등록·수정·삭제와 드라이버 설치·제거를 처리한다.
// 설정 UI 는 제공하지 않고 CLI/파일 우선 정책을 쓴다. (PROGRESS.md 결정 기록)
#include <sqltypes.h>
#include <odbcinst.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)
#define HWDB_SETUP_EXPORT __declspec(dllexport)
#else
#define HWDB_SETUP_EXPORT __attribute__((visibility("default")))
#endif

namespace {
std::string trim(std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    return std::string(value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1));
}
std::string upper(std::string value) {
    for (auto& ch : value) if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    return value;
}
std::string utf16_to_utf8(const unsigned short* text, std::size_t units) {
    std::string out;
    for (std::size_t i = 0; i < units; ++i) {
        unsigned cp = text[i];
        if (cp >= 0xd800 && cp <= 0xdbff && i + 1 < units && text[i + 1] >= 0xdc00 && text[i + 1] <= 0xdfff)
            cp = 0x10000 + ((cp - 0xd800) << 10) + (text[++i] - 0xdc00);
        if (cp < 0x80) out.push_back(static_cast<char>(cp));
        else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        } else {
            out.push_back(static_cast<char>(0xf0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        }
    }
    return out;
}
std::vector<unsigned short> utf8_to_utf16(std::string_view input) {
    std::vector<unsigned short> out;
    for (std::size_t i = 0; i < input.size();) {
        const auto first = static_cast<unsigned char>(input[i]);
        unsigned cp = first;
        std::size_t width = 1;
        if (first >= 0xc2 && first <= 0xdf) { cp = first & 0x1f; width = 2; }
        else if (first >= 0xe0 && first <= 0xef) { cp = first & 0x0f; width = 3; }
        else if (first >= 0xf0 && first <= 0xf4) { cp = first & 0x07; width = 4; }
        if (i + width > input.size()) { out.push_back(static_cast<unsigned short>(first)); ++i; continue; }
        for (std::size_t k = 1; k < width; ++k) cp = (cp << 6) | (static_cast<unsigned char>(input[i + k]) & 0x3f);
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out.push_back(static_cast<unsigned short>(0xd800 + (cp >> 10)));
            out.push_back(static_cast<unsigned short>(0xdc00 + (cp & 0x3ff)));
        } else {
            out.push_back(static_cast<unsigned short>(cp));
        }
        i += width;
    }
    return out;
}

struct Attribute {
    std::string key;
    std::string value;
};
std::vector<Attribute> parse_attributes(const char* text) {
    std::vector<Attribute> result;
    if (!text) return result;
    for (;;) {
        const std::string item(text);
        if (item.empty()) break;
        text += item.size() + 1;
        const auto equals = item.find('=');
        if (equals == std::string::npos) continue;
        result.push_back({upper(trim(std::string_view(item).substr(0, equals))), trim(std::string_view(item).substr(equals + 1))});
    }
    return result;
}
std::vector<Attribute> parse_attributes_wide(const unsigned short* text) {
    std::vector<Attribute> result;
    if (!text) return result;
    for (;;) {
        std::size_t length = 0;
        while (text[length] != 0) ++length;
        if (length == 0) break;
        const std::string item = utf16_to_utf8(text, length);
        text += length + 1;
        const auto equals = item.find('=');
        if (equals == std::string::npos) continue;
        result.push_back({upper(trim(std::string_view(item).substr(0, equals))), trim(std::string_view(item).substr(equals + 1))});
    }
    return result;
}

bool valid_dsn(const std::string& dsn) {
    if (dsn.empty() || dsn.size() > 128) return false;
    for (const unsigned char ch : dsn) if (ch < 0x20 || ch == '[' || ch == ']' || ch == '=' || ch == ';') return false;
    return true;
}
bool valid_port(const std::string& value) {
    if (value.empty() || value.size() > 5) return false;
    unsigned number = 0;
    for (const char ch : value) {
        if (ch < '0' || ch > '9') return false;
        number = number * 10 + static_cast<unsigned>(ch - '0');
    }
    return number >= 1 && number <= 65535;
}
void post_error(const char* message) { SQLPostInstallerError(ODBC_ERROR_REQUEST_FAILED, message); }

bool config_dsn_impl(WORD request, const std::string& driver, const std::vector<Attribute>& attributes) {
    const bool system = request == ODBC_ADD_SYS_DSN || request == ODBC_CONFIG_SYS_DSN || request == ODBC_REMOVE_SYS_DSN;
    const bool remove = request == ODBC_REMOVE_DSN || request == ODBC_REMOVE_SYS_DSN;
    const bool configure = request == ODBC_CONFIG_DSN || request == ODBC_CONFIG_SYS_DSN;
    if (request != ODBC_ADD_DSN && request != ODBC_ADD_SYS_DSN && request != ODBC_CONFIG_DSN
        && request != ODBC_CONFIG_SYS_DSN && !remove) {
        post_error("Invalid ConfigDSN request.");
        return false;
    }
    std::string dsn;
    for (const auto& item : attributes) if (item.key == "DSN") { dsn = item.value; break; }
    if (!valid_dsn(dsn)) {
        post_error("A valid DSN name is required.");
        return false;
    }
    UWORD previous = ODBC_USER_DSN;
    const bool have_mode = SQLGetConfigMode(&previous) != 0;
    if (!SQLSetConfigMode(system ? ODBC_SYSTEM_DSN : ODBC_USER_DSN)) {
        post_error("Could not set the ODBC configuration mode.");
        return false;
    }
    struct Restore { UWORD previous; bool have; ~Restore() { if (have) SQLSetConfigMode(previous); } } restore{previous, have_mode};
    if (remove) {
        if (!SQLRemoveDSNFromIni(dsn.c_str())) {
            post_error("Could not remove the DSN.");
            return false;
        }
        return true;
    }
    if (configure && attributes.empty()) {
        post_error("No DSN settings were supplied.");
        return false;
    }
    const auto driver_name = driver.empty() ? std::string("HelloWorldDB ODBC Driver") : driver;
    char existing_driver[256]{};
    const bool exists = SQLGetPrivateProfileString(dsn.c_str(), "Driver", "", existing_driver, sizeof(existing_driver), "ODBC.INI") > 0;
    if (configure) {
        if (!exists) {
            post_error("The DSN does not exist in odbc.ini.");
            return false;
        }
    } else {
        // SQLWriteDSNToIni 는 기존 절을 새로 만들기 때문에 수정(CONFIG)에서는 쓰지 않는다.
        if (!SQLWriteDSNToIni(dsn.c_str(), driver_name.c_str())) {
            post_error("Could not create the DSN section in odbc.ini.");
            return false;
        }
    }
    bool wrote = true;
    for (const auto& item : attributes) {
        if (item.key == "DSN" || item.key == "DRIVER" || item.key == "PWD" || item.key == "PASSWORD") continue;
        std::string key;
        if (item.key == "SERVER") key = "Server";
        else if (item.key == "PORT") key = "Port";
        else if (item.key == "UID" || item.key == "USER" || item.key == "USERNAME") key = "UID";
        else if (item.key == "TABLESPACE") key = "Tablespace";
        else if (item.key == "TIMEZONE") key = "TimeZone";
        else if (item.key == "TRANSPORT") key = "Transport";
        else if (item.key == "SSL") key = "SSL";
        else if (item.key == "SSLCA") key = "SSLCA";
        else if (item.key == "SSLVERIFY") key = "SSLVerify";
        else if (item.key == "SSLMINVERSION") key = "SSLMinVersion";
        else if (item.key == "FETCHSIZE") key = "FetchSize";
        else continue;
        if (key == "Port" && !item.value.empty() && !valid_port(item.value)) {
            wrote = false; break;
        }
        if (!SQLWritePrivateProfileString(dsn.c_str(), key.c_str(), item.value.c_str(), "ODBC.INI")) { wrote = false; break; }
    }
    if (!wrote) {
        SQLRemoveDSNFromIni(dsn.c_str());
        post_error("Could not write a DSN setting.");
        return false;
    }
    return true;
}
bool config_driver_impl(WORD request, const std::string& driver, LPSTR message, WORD capacity, WORD* needed) {
    (void)driver;
    auto report = [&](const std::string& text) {
        if (needed) *needed = static_cast<WORD>(text.size());
        if (message && capacity > 0) {
            const auto count = std::min<std::size_t>(text.size(), capacity - 1);
            std::memcpy(message, text.data(), count);
            message[count] = '\0';
        }
    };
    switch (request) {
    case ODBC_INSTALL_DRIVER:
    case ODBC_REMOVE_DRIVER:
        report("HelloWorldDB ODBC Driver");
        return true;
    default:
        report("Unsupported ConfigDriver request.");
        SQLPostInstallerError(ODBC_ERROR_INVALID_REQUEST_TYPE, "Unsupported ConfigDriver request.");
        return false;
    }
}
}

extern "C" HWDB_SETUP_EXPORT BOOL INSTAPI ConfigDSN(HWND, WORD request, LPCSTR driver, LPCSTR attributes) {
    return config_dsn_impl(request, driver ? driver : "", parse_attributes(attributes)) ? SQL_TRUE : SQL_FALSE;
}
extern "C" HWDB_SETUP_EXPORT BOOL INSTAPI ConfigDSNW(HWND, WORD request, LPCWSTR driver, LPCWSTR attributes) {
    std::size_t driver_length = 0;
    if (driver) while (driver[driver_length] != 0) ++driver_length;
    const auto driver_text = driver ? utf16_to_utf8(reinterpret_cast<const unsigned short*>(driver), driver_length) : std::string();
    return config_dsn_impl(request, driver_text, parse_attributes_wide(reinterpret_cast<const unsigned short*>(attributes))) ? SQL_TRUE : SQL_FALSE;
}
extern "C" HWDB_SETUP_EXPORT BOOL INSTAPI ConfigDriver(HWND, WORD request, LPCSTR driver, LPCSTR, LPSTR message, WORD capacity, WORD* needed) {
    return config_driver_impl(request, driver ? driver : "", message, capacity, needed) ? SQL_TRUE : SQL_FALSE;
}
extern "C" HWDB_SETUP_EXPORT BOOL INSTAPI ConfigDriverW(HWND, WORD request, LPCWSTR driver, LPCWSTR, LPWSTR message, WORD capacity, WORD* needed) {
    std::size_t driver_length = 0;
    if (driver) while (driver[driver_length] != 0) ++driver_length;
    const auto driver_text = driver ? utf16_to_utf8(reinterpret_cast<const unsigned short*>(driver), driver_length) : std::string();
    std::string text;
    WORD length = 0;
    const bool result = config_driver_impl(request, driver_text, nullptr, 0, &length);
    text.resize(static_cast<std::size_t>(length) + 1);
    WORD actual = 0;
    config_driver_impl(request, driver_text, text.data(), static_cast<WORD>(text.size()), &actual);
    text.resize(length);
    const auto wide = utf8_to_utf16(text);
    if (message && capacity > 0) {
        const auto count = std::min<std::size_t>(wide.size(), capacity - 1);
        for (std::size_t i = 0; i < count; ++i) message[i] = static_cast<WCHAR>(wide[i]);
        message[count] = 0;
    }
    if (needed) *needed = static_cast<WORD>(wide.size());
    return result ? SQL_TRUE : SQL_FALSE;
}
