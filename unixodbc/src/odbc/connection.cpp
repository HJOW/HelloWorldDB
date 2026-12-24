// 연결 문자열 파서, odbc.ini DSN 해석, LOGIN_TIMEOUT·TLS·UDP 전송 선택, reset_connection 구현이다.
#include "hwdbodbc/connection.hpp"
#include "hwdbodbc/statement.hpp"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <charconv>

namespace hwdbodbc {
struct ReconnectState {
    Options settings;
    std::vector<unsigned char> password;
    std::size_t password_size = 0;
    explicit ReconnectState(const Options& options) {
        const auto found = options.find("PWD");
        if (found != options.end()) {
            password_size = found->second.size();
            password.assign(found->second.begin(), found->second.end());
        }
        for (const auto& item : options) if (item.first != "PWD" && item.first != "PASSWORD" && item.first != "DSN") settings.emplace(item);
    }
    ~ReconnectState() { if (!password.empty()) secure_zero(password.data(), password.size()); }
    ReconnectState(const ReconnectState&) = delete;
    ReconnectState& operator=(const ReconnectState&) = delete;
    Options restore() const {
        Options result = settings;
        result.emplace("PWD", std::string(reinterpret_cast<const char*>(password.data()), password_size));
        return result;
    }
};
namespace {
/** 연결 옵션/INI 값 앞뒤 공백을 제거한다. */
std::string trim(std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    return std::string(value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1));
}
std::string upper(std::string value) {
    for (auto& byte : value) if (byte >= 'a' && byte <= 'z') byte = static_cast<char>(byte - 'a' + 'A');
    return value;
}
std::string get_option(const Options& options, const char* name, const char* fallback = "") {
    const auto found = options.find(name);
    return found == options.end() ? fallback : found->second;
}
std::string read_text_file(const std::string& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return {};
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    return buffer.str();
}
// odbc.ini 에서 DSN 절을 읽는다. Manager 가 넘긴 DSN 이름만으로 접속할 수 있게 최소 INI 만 해석한다.
// ODBCINI 는 사용자 DSN 파일, ODBCSYSINI 는 시스템 odbc.ini 가 있는 디렉터리이다.
/** ODBCINI/HOME/.odbc.ini/ODBCSYSINI/odbc.ini 에서 DSN 절을 읽는다. Manager 가 넘긴 DSN 이름으로 접속할 때 쓴다. */
Options data_source(const std::string& name) {
    if (name.empty() || name.size() > 128 || name.find_first_of("\\[]{}(),;?*=!@") != std::string::npos || name.find('\0') != std::string::npos)
        throw DriverError("IM002", "Invalid data source name.");
    std::vector<std::string> candidates;
    if (const char* ini = std::getenv("ODBCINI"); ini && *ini) candidates.emplace_back(ini);
    if (const char* home = std::getenv("HOME"); home && *home) {
        const auto user = std::string(home) + "/.odbc.ini";
        if (candidates.empty() || candidates.front() != user) candidates.push_back(user);
    }
    if (const char* sys = std::getenv("ODBCSYSINI"); sys && *sys) candidates.push_back(std::string(sys) + "/odbc.ini");
    candidates.emplace_back("/etc/odbc.ini");
    const std::string wanted = upper(name);
    for (const auto& path : candidates) {
        const auto content = read_text_file(path);
        if (content.empty()) continue;
        bool in_section = false, found = false;
        Options result;
        std::istringstream lines(content);
        std::string line;
        while (std::getline(lines, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const auto text = trim(line);
            if (text.empty() || text[0] == ';' || text[0] == '#') continue;
            if (text.front() == '[' && text.back() == ']') {
                const auto section = upper(trim(std::string_view(text).substr(1, text.size() - 2)));
                in_section = section == wanted;
                if (in_section) found = true;
                continue;
            }
            if (!in_section) continue;
            const auto equals = text.find('=');
            if (equals == std::string::npos) continue;
            const auto key = upper(trim(std::string_view(text).substr(0, equals)));
            auto value = trim(std::string_view(text).substr(equals + 1));
            if (value.size() >= 2 && value.front() == '{' && value.back() == '}')
                value = value.substr(1, value.size() - 2);
            if (key == "SERVER") result.emplace("SERVER", value);
            else if (key == "PORT") result.emplace("PORT", value);
            else if (key == "UID" || key == "USER" || key == "USERNAME") result.emplace("UID", value);
            else if (key == "TABLESPACE") result.emplace("TABLESPACE", value);
            else if (key == "TIMEZONE") result.emplace("TIMEZONE", value);
            else if (key == "TRANSPORT") result.emplace("TRANSPORT", value);
            else if (key == "SSL") result.emplace("SSL", value);
            else if (key == "SSLCA") result.emplace("SSLCA", value);
            else if (key == "SSLVERIFY") result.emplace("SSLVERIFY", value);
            else if (key == "SSLMINVERSION") result.emplace("SSLMINVERSION", value);
            else if (key == "FETCHSIZE") result.emplace("FETCHSIZE", value);
        }
        if (found) return result;
    }
    throw DriverError("IM002", "Data source name not found.");
}
}
Options parse_connection_string(std::string_view text) {
    if (text.find('\0') != std::string_view::npos) throw DriverError("HY000", "Connection string contains a NUL character.");
    Options result;
    std::size_t position = 0;
    while (position < text.size()) {
        while (position < text.size() && (text[position] == ';' || text[position] == ' ' || text[position] == '\t')) ++position;
        if (position == text.size()) break;
        const auto equals = text.find('=', position);
        const auto separator = text.find(';', position);
        if (equals == std::string_view::npos || (separator != std::string_view::npos && separator < equals))
            throw DriverError("HY000", "Invalid connection string syntax.");
        const auto key = upper(trim(text.substr(position, equals - position)));
        if (key.empty()) throw DriverError("HY000", "Connection string keyword is empty.");
        position = equals + 1;
        while (position < text.size() && (text[position] == ' ' || text[position] == '\t')) ++position;
        std::string value;
        if (position < text.size() && text[position] == '{') {
            ++position;
            bool closed = false;
            while (position < text.size()) {
                const auto byte = text[position++];
                if (byte != '}') { value += byte; continue; }
                if (position < text.size() && text[position] == '}') { value += '}'; ++position; }
                else { closed = true;
            break; }
            }
            if (!closed) throw DriverError("HY000", "Unterminated connection string value.");
            while (position < text.size() && (text[position] == ' ' || text[position] == '\t')) ++position;
            if (position < text.size() && text[position] != ';') throw DriverError("HY000", "Invalid connection string suffix.");
        } else {
            const auto end = text.find(';', position);
            value = trim(text.substr(position, end == std::string_view::npos ? text.size() - position : end - position));
            position = end == std::string_view::npos ? text.size() : end;
        }
        // ODBC 규약대로 중복 키는 처음 나온 값을 사용한다.
        result.emplace(key, std::move(value));
        if (position < text.size()) ++position;
    }
    return result;
}
std::string connection_string(const Options& options) {
    std::string result;
    for (const auto& item : options) {
        if (item.first == "PWD" || item.first == "PASSWORD") continue;
        result += item.first + "={";
        for (const auto byte : item.second) { result += byte; if (byte == '}') result += '}'; }
        result += "};";
    }
    return result;
}
unsigned option_integer(const Options& options, const char* name, unsigned fallback, unsigned minimum, unsigned maximum) {
    const auto found = options.find(name);
    if (found == options.end()) return fallback;
    unsigned value = 0;
    const auto& input = found->second;
    const auto conversion = std::from_chars(input.data(), input.data() + input.size(), value);
    if (conversion.ec != std::errc() || conversion.ptr != input.data() + input.size() || value < minimum || value > maximum)
        throw DriverError("HY024", "Invalid numeric connection option.");
    return value;
}
bool option_boolean(const Options& options, const char* name, bool fallback) {
    const auto found = options.find(name);
    if (found == options.end()) return fallback;
    const auto value = upper(found->second);
    if (value == "TRUE" || value == "1" || value == "YES") return true;
    if (value == "FALSE" || value == "0" || value == "NO") return false;
    throw DriverError("HY024", "Invalid boolean connection option.");
}
void open_connection(Connection& connection, Options& options) {
    if (connection.connected) throw DriverError("08002", "Connection is already open.");
    if (options.count("DSN")) {
        const auto defaults = data_source(options.at("DSN"));
        for (const auto& item : defaults) options.emplace(item);
    }
    if (!options.count("UID") || options.at("UID").empty()) throw DriverError("28000", "User name is required.");
    if (!options.count("PWD")) throw DriverError("28000", "Password is required.");
    const auto host = get_option(options, "SERVER", "localhost");
    const auto port = option_integer(options, "PORT", 7410, 1, 65535);
    const auto fetch_size = option_integer(options, "FETCHSIZE", 500, 1, 100000);
    const auto transport = upper(get_option(options, "TRANSPORT", "TCP"));
    const bool ssl = option_boolean(options, "SSL", false);
    const bool has_ca = options.count("SSLCA") != 0 && !options.at("SSLCA").empty();
    const bool verify = option_boolean(options, "SSLVERIFY", true);
    const auto min_version = upper(get_option(options, "SSLMINVERSION", "TLSv1.2"));
    // SSL은 TCP에만 적용된다. UDP 구간은 암호화하지 않는다.
    if (transport != "TCP" && transport != "UDP") throw DriverError("HY024", "Invalid transport option.");
    if (transport == "UDP" && (ssl || has_ca)) throw DriverError("HYC00", "SSL applies to TCP only.");
    if (has_ca && !ssl) throw DriverError("HY024", "SSLCA requires SSL=true.");
    if (!ssl && !verify) throw DriverError("HY024", "SSLVERIFY=false requires SSL=true.");
    if (has_ca && !verify) throw DriverError("HY024", "SSLCA and SSLVERIFY=false cannot be used together.");
    if (min_version != "TLSV1" && min_version != "TLSV1.1" && min_version != "TLSV1.2" && min_version != "TLSV1.3")
        throw DriverError("HY024", "Invalid TLS minimum version.");
    options.emplace("SERVER", host);
    options.emplace("PORT", std::to_string(port));
    options.emplace("FETCHSIZE", std::to_string(fetch_size));
    for (const auto& item : options) {
        if (item.first != "DSN" && item.first != "DRIVER" && item.first != "SERVER" && item.first != "PORT" && item.first != "UID"
            && item.first != "PWD" && item.first != "PASSWORD" && item.first != "TABLESPACE" && item.first != "TIMEZONE"
            && item.first != "TRANSPORT" && item.first != "FETCHSIZE" && item.first != "SSL" && item.first != "SSLVERIFY"
            && item.first != "SSLCA" && item.first != "SSLMINVERSION")
            connection.diagnostic.append("01S00", "Invalid connection string attribute was ignored.");
    }
    const auto reconnect = std::make_shared<ReconnectState>(options);
    const auto deadline = connection.login_timeout ? std::chrono::steady_clock::now() + std::chrono::seconds(connection.login_timeout) : TransportDeadline::max();
    std::shared_ptr<Session> session;
    if (transport == "UDP") {
        session = std::make_shared<Session>(udp_transport(host, static_cast<unsigned short>(port), connection.login_timeout, deadline));
    } else if (ssl) {
        TlsOptions tls;
        tls.verify = verify;
        tls.serverName = host;
        tls.minVersion = min_version == "TLSV1" ? "TLSv1" : min_version == "TLSV1.1" ? "TLSv1.1" : min_version == "TLSV1.3" ? "TLSv1.3" : "TLSv1.2";
        if (has_ca) {
            tls.caFile = options.at("SSLCA");
            static_cast<void>(tls_load_pem_certificates(tls.caFile));
        }
        session = std::make_shared<Session>(tls_transport(host, static_cast<unsigned short>(port), connection.login_timeout, deadline, std::move(tls)));
    } else {
        session = std::make_shared<Session>(tcp_transport(host, static_cast<unsigned short>(port), connection.login_timeout, deadline));
    }
    session->login(options.at("UID"), options.at("PWD"), get_option(options, "TABLESPACE"), get_option(options, "TIMEZONE"), connection.login_timeout, deadline);
    if (connection.autocommit == SQL_AUTOCOMMIT_OFF)
        session->request({{"type", "execute"}, {"sql", "SET AUTOCOMMIT OFF"}}, "result", connection.connection_timeout);
    connection.server_name = host;
    connection.fetch_size = fetch_size;
    connection.session = std::move(session);
    connection.reconnect = reconnect;
    connection.connected = true;
}
void reset_connection(Connection& connection) {
    if (!connection.connected || !connection.session) throw DriverError("08003", "Connection is not open.");
    if (connection.session->dead()) throw DriverError("08S01", "A dead connection cannot be reset.");
    if (!connection.reconnect) { connection.session->abort(); throw DriverError("HYC00", "Connection has no reconnection state and must be discarded."); }
    for (const auto& statement : connection_statements(connection)) {
        settle_local_cancellation(*statement);
        if (statement->parameter_execution) throw DriverError("HY010", "Complete or cancel parameter data before reset.");
    }
    auto options = connection.reconnect->restore();
    struct Erase { Options& options; ~Erase() { auto found = options.find("PWD"); if (found != options.end() && !found->second.empty()) secure_zero(found->second.data(), found->second.size()); } } erase{options};
    // 재인증 전에 기존 세션을 닫아 커서·준비 ID·미커밋 변경·잠금을 서버에서 폐기한다.
    try {
        connection.session->close();
        for (const auto& statement : connection_statements(connection)) {
            release_statement(*statement); statement->executed = false; statement->row_count = 0;
            statement->max_rows = 0; statement->retrieve_data = SQL_RD_ON; statement->query_timeout = 0;
            statement->metadata_id = SQL_FALSE; statement->noscan = SQL_NOSCAN_OFF; statement->auto_ipd = false;
            statement->cursor_name = statement->automatic_cursor_name; statement->diagnostic.clear();
        }
        for (const auto& descriptor : connection_descriptors(connection)) {
            descriptor->records.clear(); descriptor->array_size = 1; descriptor->bind_type = SQL_BIND_BY_COLUMN;
            descriptor->bind_offset = nullptr; descriptor->array_status = nullptr; descriptor->rows_processed = nullptr;
            descriptor->diagnostic.clear();
        }
        connection.autocommit = SQL_AUTOCOMMIT_ON; connection.connected = false;
        open_connection(connection,options);
        connection.login_timeout = 0; connection.connection_timeout = 0; connection.metadata_id = SQL_FALSE; connection.window = nullptr;
        connection.diagnostic.clear();
    } catch (...) {
        // 초기화 실패를 성공으로 풀에 돌리지 않는다. Manager가 CONNECTION_DEAD로 폐기한다.
        connection.connected = true; connection.session->abort(); throw;
    }
}
} // namespace hwdbodbc
