// Setup 라이브러리(ConfigDSN/ConfigDriver)의 등록·수정·삭제를 격리된 ODBCINI/ODBCSYSINI 에서 시험한다.
//
// 사용법: hwdb_setup_probe <libhwdbodbcs.so>
// 환경 변수 ODBCINI 와 ODBCSYSINI 가 임시 경로로 설정되어 있어야 한다.
#include "hwdbodbc/odbc.hpp"
#include <odbcinst.h>
#include "../helpers/check.hpp"
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {
std::string read_file(const std::string &path) {
    std::ifstream stream(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    return buffer.str();
}
bool has_section(const std::string &text, const std::string &section) {
    return text.find("[" + section + "]") != std::string::npos;
}
}
int main(int argc, char **argv) {
    return run_checks([&] {
        check(argc == 2, "usage: hwdb_setup_probe SETUP_LIB");
        const char *ini = std::getenv("ODBCINI");
        const char *sysdir = std::getenv("ODBCSYSINI");
        check(ini && *ini && sysdir && *sysdir, "isolated ODBCINI/ODBCSYSINI must be set");
        void *module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
        if (!module) std::cerr << dlerror() << '\n';
        check(module != nullptr, "setup library load");
        using ConfigDSNFn = BOOL(INSTAPI *)(HWND, WORD, LPCSTR, LPCSTR);
        using ConfigDSNWFn = BOOL(INSTAPI *)(HWND, WORD, LPCWSTR, LPCWSTR);
        using ConfigDriverFn = BOOL(INSTAPI *)(HWND, WORD, LPCSTR, LPCSTR, LPSTR, WORD, WORD *);
        using ConfigDriverWFn = BOOL(INSTAPI *)(HWND, WORD, LPCWSTR, LPCWSTR, LPWSTR, WORD, WORD *);
        const auto configDSN = reinterpret_cast<ConfigDSNFn>(dlsym(module, "ConfigDSN"));
        const auto configDSNW = reinterpret_cast<ConfigDSNWFn>(dlsym(module, "ConfigDSNW"));
        const auto configDriver = reinterpret_cast<ConfigDriverFn>(dlsym(module, "ConfigDriver"));
        const auto configDriverW = reinterpret_cast<ConfigDriverWFn>(dlsym(module, "ConfigDriverW"));
        check(configDSN && configDSNW && configDriver && configDriverW, "setup exports present");

        auto build_attributes = [](std::initializer_list<std::pair<const char *, const char *>> items) {
            std::string result;
            for (const auto &item : items) {
                result += item.first;
                result += '=';
                result += item.second;
                result.push_back('\0');
            }
            result.push_back('\0');
            return result;
        };
        const std::string attrs = build_attributes({
            {"DSN", "HWDB_SETUP_TEST"}, {"Server", "127.0.0.1"}, {"Port", "27410"}, {"UID", "SYSTEM"},
            {"PWD", "secret-should-not-be-stored"}, {"Tablespace", "SYSTEM"}, {"FetchSize", "4"}, {"Unknown", "x"}
        });
        check(configDSN(nullptr, ODBC_ADD_DSN, "HelloWorldDB ODBC Driver", attrs.c_str()) == SQL_TRUE, "add user DSN");
        auto content = read_file(ini);
        check(has_section(content, "HWDB_SETUP_TEST"), "user DSN section exists");
        check(content.find("Driver=HelloWorldDB ODBC Driver") != std::string::npos, "driver name stored");
        check(content.find("Server=127.0.0.1") != std::string::npos && content.find("Port=27410") != std::string::npos, "connection settings stored");
        check(content.find("FetchSize=4") != std::string::npos && content.find("UID=SYSTEM") != std::string::npos, "optional settings stored");
        check(content.find("secret-should-not-be-stored") == std::string::npos && content.find("PWD=") == std::string::npos, "password never stored");
        check(content.find("Unknown=") == std::string::npos, "unknown attribute ignored");

        const std::string update = build_attributes({{"DSN", "HWDB_SETUP_TEST"}, {"Port", "27411"}, {"FetchSize", "5"}});
        check(configDSN(nullptr, ODBC_CONFIG_DSN, "HelloWorldDB ODBC Driver", update.c_str()) == SQL_TRUE, "update user DSN");
        content = read_file(ini);
        check(content.find("Port=27410") == std::string::npos && content.find("Port=27411") != std::string::npos, "updated port");
        check(content.find("FetchSize=5") != std::string::npos && content.find("Tablespace=SYSTEM") != std::string::npos, "update preserves other settings");

        const std::string invalid_dsn = build_attributes({{"Server", "127.0.0.1"}});
        check(configDSN(nullptr, ODBC_ADD_DSN, "HelloWorldDB ODBC Driver", invalid_dsn.c_str()) == SQL_FALSE, "missing DSN rejected");
        const std::string invalid_port = build_attributes({{"DSN", "HWDB_BAD_PORT"}, {"Port", "99999"}});
        check(configDSN(nullptr, ODBC_ADD_DSN, "HelloWorldDB ODBC Driver", invalid_port.c_str()) == SQL_FALSE, "invalid port rejected");
        content = read_file(ini);
        check(!has_section(content, "HWDB_BAD_PORT"), "failed add leaves no section");
        check(configDSN(nullptr, static_cast<WORD>(999), "HelloWorldDB ODBC Driver", attrs.c_str()) == SQL_FALSE, "invalid request rejected");
        check(configDSN(nullptr, ODBC_REMOVE_DSN, "HelloWorldDB ODBC Driver", build_attributes({{"DSN", "HWDB_SETUP_TEST"}}).c_str()) == SQL_TRUE, "remove user DSN");
        check(!has_section(read_file(ini), "HWDB_SETUP_TEST"), "user DSN section removed");

        // UTF-16 W 경로로 System DSN 을 등록·조회·삭제한다.
        std::u16string wide_attrs;
        for (const char *part : {"DSN=HWDB_SETUP_W", "Server=127.0.0.1", "Port=27412", "UID=SYSTEM"}) {
            const auto text = std::string(part);
            for (const unsigned char ch : text) wide_attrs.push_back(static_cast<char16_t>(ch));
            wide_attrs.push_back(0);
        }
        wide_attrs.push_back(0);
        std::u16string driver_name = u"HelloWorldDB ODBC Driver";
        check(configDSNW(nullptr, ODBC_ADD_SYS_DSN, reinterpret_cast<LPCWSTR>(driver_name.c_str()), reinterpret_cast<LPCWSTR>(wide_attrs.c_str())) == SQL_TRUE, "add system DSN via ConfigDSNW");
        const std::string sys_ini = std::string(sysdir) + "/odbc.ini";
        content = read_file(sys_ini);
        check(has_section(content, "HWDB_SETUP_W") && content.find("Port=27412") != std::string::npos, "system DSN stored in ODBCSYSINI/odbc.ini");
        std::u16string remove_attrs;
        for (const unsigned char ch : std::string("DSN=HWDB_SETUP_W")) remove_attrs.push_back(static_cast<char16_t>(ch));
        remove_attrs.push_back(0); remove_attrs.push_back(0);
        check(configDSNW(nullptr, ODBC_REMOVE_SYS_DSN, reinterpret_cast<LPCWSTR>(driver_name.c_str()), reinterpret_cast<LPCWSTR>(remove_attrs.c_str())) == SQL_TRUE, "remove system DSN via ConfigDSNW");
        check(!has_section(read_file(sys_ini), "HWDB_SETUP_W"), "system DSN removed");

        char message[128]{};
        WORD needed = 0;
        check(configDriver(nullptr, ODBC_INSTALL_DRIVER, "HelloWorldDB ODBC Driver", nullptr, message, sizeof(message), &needed) == SQL_TRUE, "ConfigDriver install");
        check(std::strlen(message) > 0 && needed == std::strlen(message), "ConfigDriver message");
        check(configDriver(nullptr, ODBC_REMOVE_DRIVER, "HelloWorldDB ODBC Driver", nullptr, message, sizeof(message), &needed) == SQL_TRUE, "ConfigDriver remove");
        check(configDriver(nullptr, static_cast<WORD>(99), "HelloWorldDB ODBC Driver", nullptr, message, sizeof(message), &needed) == SQL_FALSE, "ConfigDriver invalid request");
        WCHAR wide_message[128]{};
        WORD wide_needed = 0;
        check(configDriverW(nullptr, ODBC_INSTALL_DRIVER, reinterpret_cast<LPCWSTR>(driver_name.c_str()), nullptr, reinterpret_cast<LPWSTR>(wide_message), 128, &wide_needed) == SQL_TRUE, "ConfigDriverW install");
        check(wide_needed > 0 && wide_message[wide_needed] == 0, "ConfigDriverW length/terminator");
        dlclose(module);
        std::cout << "SETUP ConfigDSN/ConfigDSNW/ConfigDriver isolation PASS\n";
    });
}
