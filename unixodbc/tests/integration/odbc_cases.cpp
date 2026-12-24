// 실제 rdbms 와 unixODBC Manager 를 거쳐 드라이버를 시험하는 통합 실행기이다.
//
// 사용법: hwdb_dm_cases <port> [core|simple|udp-big|dsn|login-timeout]
//  - core : query/prepare/descriptor/rowset/data execution/transaction/catalog 전체 시나리오
//  - simple : 접속 후 Hello World 조회 (TLS·DSN-less 등 전송 설정 확인)
//  - udp-big : UDP 조각화가 필요한 큰 SQL/결과 왕복
//  - dsn : SQLConnect 로 odbc.ini 의 DSN 에 접속
//  - login-timeout : 응답 없는 서버에 LOGIN_TIMEOUT 적용 확인
#include "hwdbodbc/odbc.hpp"
#include "../helpers/check.hpp"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <vector>
static SQLCHAR diagnostic_message[1024]{};

void run_query_cases(SQLHDBC connection);
void run_descriptor_cases(SQLHDBC connection);
void run_data_cases(SQLHDBC connection);
void run_transaction_cases(SQLHDBC connection, SQLHENV environment, const std::u16string &connection_string);
void run_prepare_cases(SQLHDBC connection, SQLHENV environment, const std::u16string &connection_string);
void run_catalog_cases(SQLHDBC connection, SQLHENV environment, const std::u16string &connection_string);

namespace {
std::u16string wide_ascii(const std::string &text) {
    std::u16string result;
    for (const unsigned char ch : text) result.push_back(static_cast<char16_t>(ch));
    return result;
}
std::u16string decode_utf8(const std::string &text) {
    std::u16string result;
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i]);
        unsigned cp = first;
        std::size_t width = 1;
        if (first >= 0xf0) { cp = first & 0x07; width = 4; }
        else if (first >= 0xe0) { cp = first & 0x0f; width = 3; }
        else if (first >= 0xc0) { cp = first & 0x1f; width = 2; }
        for (std::size_t k = 1; k < width && i + k < text.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3f);
        if (cp >= 0x10000) {
            cp -= 0x10000;
            result.push_back(static_cast<char16_t>(0xd800 + (cp >> 10)));
            result.push_back(static_cast<char16_t>(0xdc00 + (cp & 0x3ff)));
        } else result.push_back(static_cast<char16_t>(cp));
        i += width;
    }
    return result;
}
SQLWCHAR *wide_ptr(std::u16string &text) { return reinterpret_cast<SQLWCHAR *>(text.data()); }
void show_diagnostics(SQLSMALLINT type, SQLHANDLE handle) {
    SQLCHAR state[6]{}, message[1024]{};
    SQLINTEGER native = 0;
    for (SQLSMALLINT record = 1; SQL_SUCCEEDED(SQLGetDiagRec(type, handle, record, state, &native, message, sizeof(message), nullptr)); ++record)
        std::cerr << state << ' ' << native << ' ' << message << '\n';
}
void expect(SQLRETURN result, SQLSMALLINT type, SQLHANDLE handle, const char *label) {
    if (SQL_SUCCEEDED(result)) return;
    std::cerr << label << " failed\n";
    show_diagnostics(type, handle);
    check(false, label);
}
std::string env_or(const char *name, const char *fallback) {
    const char *value = std::getenv(name);
    return value && *value ? std::string(value) : std::string(fallback);
}
std::u16string connection_settings(const std::string &port, const std::string &extra) {
    const std::string driver = env_or("HWDB_TEST_DRIVER", "{HelloWorldDB ODBC Driver}");
    std::string text = "DRIVER=" + driver + ";Server=" + env_or("HWDB_TEST_SERVER", "127.0.0.1")
        + ";Port=" + port + ";UID=" + env_or("HWDB_TEST_UID", "SYSTEM") + ";PWD=" + env_or("HWDB_TEST_PWD", "HelloWorldDB")
        + ";Tablespace=" + env_or("HWDB_TEST_TABLESPACE", "SYSTEM") + ";FetchSize=3;";
    if (const char *more = std::getenv("HWDB_TEST_CONNECTION_EXTRA")) text += more;
    if (!extra.empty()) text += extra;
    return wide_ascii(text);
}
void simple_query(SQLHDBC connection) {
    SQLHSTMT statement = nullptr;
    expect(SQLAllocHandle(SQL_HANDLE_STMT, connection, &statement), SQL_HANDLE_DBC, connection, "allocate statement");
    expect(SQLExecDirect(statement, reinterpret_cast<SQLCHAR *>(const_cast<char *>("SELECT 'Hello World' AS M")), SQL_NTS),
        SQL_HANDLE_STMT, statement, "Hello World execute");
    expect(SQLFetch(statement), SQL_HANDLE_STMT, statement, "Hello World fetch");
    SQLCHAR value[64]{};
    SQLLEN length = -1;
    expect(SQLGetData(statement, 1, SQL_C_CHAR, value, sizeof(value), &length), SQL_HANDLE_STMT, statement, "Hello World data");
    check(std::string(reinterpret_cast<char *>(value)) == "Hello World" && length == 11, "Hello World value");
    expect(SQLCloseCursor(statement), SQL_HANDLE_STMT, statement, "Hello World close");
    expect(SQLFreeHandle(SQL_HANDLE_STMT, statement), SQL_HANDLE_STMT, statement, "Hello World free");
}
void udp_big_query(SQLHDBC connection) {
    std::string text(6000, 'x');
    for (std::size_t i = 0; i < text.size(); i += 17) text[i] = static_cast<char>('a' + (i / 17) % 26);
    const std::string sql = "SELECT '" + text + "' AS BIG_VALUE";
    SQLHSTMT statement = nullptr;
    expect(SQLAllocHandle(SQL_HANDLE_STMT, connection, &statement), SQL_HANDLE_DBC, connection, "UDP statement allocate");
    expect(SQLExecDirect(statement, reinterpret_cast<SQLCHAR *>(const_cast<char *>(sql.c_str())), SQL_NTS),
        SQL_HANDLE_STMT, statement, "UDP large execute");
    expect(SQLFetch(statement), SQL_HANDLE_STMT, statement, "UDP large fetch");
    std::string result;
    SQLCHAR chunk[512]{};
    SQLLEN length = 0;
    for (;;) {
        const SQLRETURN rc = SQLGetData(statement, 1, SQL_C_CHAR, chunk, sizeof(chunk), &length);
        check(rc == SQL_SUCCESS || rc == SQL_SUCCESS_WITH_INFO, "UDP large getdata");
        result += reinterpret_cast<const char *>(chunk);
        if (rc == SQL_SUCCESS) break;
    }
    check(result == text, "UDP large value round trip");
    expect(SQLFreeHandle(SQL_HANDLE_STMT, statement), SQL_HANDLE_STMT, statement, "UDP statement free");
}
void execute_env_sql(SQLHDBC connection) {
    const char *raw_sql = std::getenv("HWDB_TEST_SQL");
    check(raw_sql && *raw_sql, "HWDB_TEST_SQL must be set");
    // SQLDriverConnectW 로 연결한 세션에서는 unixODBC Manager 가 ANSI 함수 입력을 로캘 변환하므로 W 함수로 보낸다.
    auto sql = decode_utf8(raw_sql);
    SQLHSTMT statement = nullptr;
    expect(SQLAllocHandle(SQL_HANDLE_STMT, connection, &statement), SQL_HANDLE_DBC, connection, "exec SQL statement allocate");
    expect(SQLExecDirectW(statement, reinterpret_cast<SQLWCHAR *>(sql.data()), SQL_NTS),
        SQL_HANDLE_STMT, statement, "exec SQL statement");
    SQLSMALLINT columns = 0;
    expect(SQLNumResultCols(statement, &columns), SQL_HANDLE_STMT, statement, "exec SQL columns");
    if (columns == 0) {
        SQLLEN affected = 0;
        expect(SQLRowCount(statement, &affected), SQL_HANDLE_STMT, statement, "exec SQL row count");
        std::cout << "AFFECTED=" << affected << '\n';
    } else {
        int rows = 0;
        while (true) {
            const auto rc = SQLFetch(statement);
            if (rc == SQL_NO_DATA) break;
            expect(rc, SQL_HANDLE_STMT, statement, "exec SQL fetch");
            ++rows;
            std::string line;
            for (SQLUSMALLINT col = 1; col <= static_cast<SQLUSMALLINT>(columns); ++col) {
                SQLCHAR value[1024]{};
                SQLLEN length = 0;
                expect(SQLGetData(statement, col, SQL_C_CHAR, value, sizeof(value), &length), SQL_HANDLE_STMT, statement, "exec SQL data");
                if (col > 1) line += "|";
                line += length == SQL_NULL_DATA ? "<NULL>" : reinterpret_cast<char *>(value);
            }
            std::cout << "ROW=" << line << '\n';
        }
        std::cout << "ROWS=" << rows << '\n';
        expect(SQLCloseCursor(statement), SQL_HANDLE_STMT, statement, "exec SQL close");
    }
    expect(SQLFreeHandle(SQL_HANDLE_STMT, statement), SQL_HANDLE_STMT, statement, "exec SQL statement free");
}
void concurrency_case(const std::string &port) {
    // 열 개의 독립 세션을 동시에 열어 같은 테이블에 조회·변경을 반복한다. 기본 maxConnections=10 에 맞춘다.
    const auto settings = connection_settings(port, "");
    auto open_dbc = [&](SQLHENV &env, SQLHDBC &dbc) {
        env = nullptr;
        dbc = nullptr;
        expect(SQLAllocHandle(SQL_HANDLE_ENV, nullptr, &env), SQL_HANDLE_ENV, env, "concurrency ENV");
        expect(SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, reinterpret_cast<SQLPOINTER>(SQL_OV_ODBC3_80), 0), SQL_HANDLE_ENV, env, "concurrency version");
        expect(SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc), SQL_HANDLE_ENV, env, "concurrency DBC");
        auto copy = settings;
        expect(SQLDriverConnectW(dbc, nullptr, reinterpret_cast<SQLWCHAR *>(copy.data()), SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT),
            SQL_HANDLE_DBC, dbc, "concurrency connect");
    };
    auto close_dbc = [&](SQLHENV env, SQLHDBC dbc) {
        expect(SQLDisconnect(dbc), SQL_HANDLE_DBC, dbc, "concurrency disconnect");
        expect(SQLFreeHandle(SQL_HANDLE_DBC, dbc), SQL_HANDLE_DBC, dbc, "concurrency DBC free");
        expect(SQLFreeHandle(SQL_HANDLE_ENV, env), SQL_HANDLE_ENV, env, "concurrency ENV free");
    };
    SQLHENV admin_environment = nullptr;
    SQLHDBC admin = nullptr;
    open_dbc(admin_environment, admin);
    {
        SQLHSTMT statement = nullptr;
        expect(SQLAllocHandle(SQL_HANDLE_STMT, admin, &statement), SQL_HANDLE_DBC, admin, "concurrency admin STMT");
        expect(SQLExecDirect(statement, reinterpret_cast<SQLCHAR *>(const_cast<char *>("CREATE TABLE Q13_CONC (ID INTEGER PRIMARY KEY, V INTEGER)")), SQL_NTS),
            SQL_HANDLE_STMT, statement, "concurrency create table");
        expect(SQLFreeHandle(SQL_HANDLE_STMT, statement), SQL_HANDLE_STMT, statement, "concurrency admin STMT free");
    }
    close_dbc(admin_environment, admin);
    constexpr int threads = 10, per_thread = 20;
    std::vector<std::string> errors(threads);
    std::atomic<int> ready{0};
    std::atomic<bool> go{false};
    std::vector<std::thread> workers;
    for (int t = 0; t < threads; ++t) {
        workers.emplace_back([&, t] {
            try {
                SQLHENV env = nullptr;
                SQLHDBC dbc = nullptr;
                SQLHSTMT stmt = nullptr;
                auto up = [](const std::u16string &value) { return reinterpret_cast<SQLWCHAR *>(const_cast<char16_t *>(value.c_str())); };
                auto settings_copy = settings;
                check(SQLAllocHandle(SQL_HANDLE_ENV, nullptr, &env) == SQL_SUCCESS, "worker ENV");
                check(SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, reinterpret_cast<SQLPOINTER>(SQL_OV_ODBC3_80), 0) == SQL_SUCCESS, "worker version");
                check(SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc) == SQL_SUCCESS, "worker DBC");
                check(SQL_SUCCEEDED(SQLDriverConnectW(dbc, nullptr, up(settings_copy), SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT)), "worker connect");
                check(SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt) == SQL_SUCCESS, "worker STMT");
                check(SQLSetConnectAttr(dbc, SQL_ATTR_AUTOCOMMIT, reinterpret_cast<SQLPOINTER>(SQL_AUTOCOMMIT_OFF), 0) == SQL_SUCCESS, "worker autocommit off");
                ++ready;
                while (!go.load()) std::this_thread::yield();
                for (int i = 0; i < per_thread; ++i) {
                    const int id = t * 1000 + i;
                    const std::string insert = "INSERT INTO Q13_CONC VALUES (" + std::to_string(id) + "," + std::to_string(i) + ")";
                    check(SQL_SUCCEEDED(SQLExecDirect(stmt, reinterpret_cast<SQLCHAR *>(const_cast<char *>(insert.c_str())), SQL_NTS)), "worker insert");
                    if (i % 2 == 0) {
                        const std::string update = "UPDATE Q13_CONC SET V=V+1 WHERE ID=" + std::to_string(id);
                        check(SQL_SUCCEEDED(SQLExecDirect(stmt, reinterpret_cast<SQLCHAR *>(const_cast<char *>(update.c_str())), SQL_NTS)), "worker update");
                    }
                    const std::string query = "SELECT COUNT(*) FROM Q13_CONC WHERE ID=" + std::to_string(id);
                    check(SQL_SUCCEEDED(SQLExecDirect(stmt, reinterpret_cast<SQLCHAR *>(const_cast<char *>(query.c_str())), SQL_NTS)), "worker select");
                    check(SQLFetch(stmt) == SQL_SUCCESS, "worker fetch");
                    SQLINTEGER count = -1;
                    SQLLEN length = 0;
                    check(SQLGetData(stmt, 1, SQL_C_SLONG, &count, 0, &length) == SQL_SUCCESS && count == 1, "worker sees own row");
                    check(SQLFreeStmt(stmt, SQL_CLOSE) == SQL_SUCCESS, "worker close");
                    check(SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_COMMIT) == SQL_SUCCESS, "worker commit");
                }
                check(SQLFreeHandle(SQL_HANDLE_STMT, stmt) == SQL_SUCCESS, "worker STMT free");
                check(SQLDisconnect(dbc) == SQL_SUCCESS, "worker disconnect");
                check(SQLFreeHandle(SQL_HANDLE_DBC, dbc) == SQL_SUCCESS, "worker DBC free");
                check(SQLFreeHandle(SQL_HANDLE_ENV, env) == SQL_SUCCESS, "worker ENV free");
            } catch (const std::exception &error) {
                errors[static_cast<std::size_t>(t)] = error.what();
                ++ready;
            }
        });
    }
    const auto wait_started = std::chrono::steady_clock::now();
    while (ready.load() < threads && std::chrono::steady_clock::now() - wait_started < std::chrono::seconds(20))
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    check(ready.load() == threads, "ten worker sessions connected");
    for (const auto &error : errors) if (!error.empty()) { std::cerr << "worker connect error: " << error << std::endl; check(false, "worker connect success"); }
    // 기본 maxConnections 10 이 이미 찬 상태에서 열한 번째 TCP 접속은 53300 으로 거절되어야 한다.
    {
        SQLHENV env = nullptr;
        SQLHDBC dbc = nullptr;
        if (SQLAllocHandle(SQL_HANDLE_ENV, nullptr, &env) == SQL_SUCCESS
            && SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, reinterpret_cast<SQLPOINTER>(SQL_OV_ODBC3_80), 0) == SQL_SUCCESS
            && SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc) == SQL_SUCCESS) {
            auto settings_copy = settings;
            const auto rc = SQLDriverConnectW(dbc, nullptr, reinterpret_cast<SQLWCHAR *>(settings_copy.data()), SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT);
            check(rc == SQL_ERROR, "eleventh session rejected at maxConnections");
            SQLCHAR state[6]{};
            SQLINTEGER native = 0;
            SQLCHAR message[512]{};
            check(SQLGetDiagRec(SQL_HANDLE_DBC, dbc, 1, state, &native, message, sizeof(message), nullptr) == SQL_SUCCESS, "eleventh session diagnostic");
            if (std::strcmp(reinterpret_cast<char *>(state), "53300")) std::cerr << "eleventh state " << state << " native " << native << ' ' << message << std::endl;
            check(std::strcmp(reinterpret_cast<char *>(state), "53300") == 0, "eleventh session SQLSTATE 53300");
            check(SQLFreeHandle(SQL_HANDLE_DBC, dbc) == SQL_SUCCESS && SQLFreeHandle(SQL_HANDLE_ENV, env) == SQL_SUCCESS, "eleventh cleanup");
        }
    }
    go = true;
    for (auto &worker : workers) worker.join();
    for (const auto &error : errors) if (!error.empty()) { std::cerr << "worker error: " << error << std::endl; check(false, "concurrency worker success"); }
    open_dbc(admin_environment, admin);
    {
        SQLHSTMT statement = nullptr;
        expect(SQLAllocHandle(SQL_HANDLE_STMT, admin, &statement), SQL_HANDLE_DBC, admin, "concurrency verify STMT");
        expect(SQLExecDirect(statement, reinterpret_cast<SQLCHAR *>(const_cast<char *>("SELECT COUNT(*) FROM Q13_CONC")), SQL_NTS), SQL_HANDLE_STMT, statement, "concurrency verify count");
        expect(SQLFetch(statement), SQL_HANDLE_STMT, statement, "concurrency verify fetch");
        SQLINTEGER count = -1;
        SQLLEN length = 0;
        expect(SQLGetData(statement, 1, SQL_C_SLONG, &count, 0, &length), SQL_HANDLE_STMT, statement, "concurrency verify data");
        check(count == threads * per_thread, "all concurrent changes committed");
        expect(SQLFreeStmt(statement, SQL_CLOSE), SQL_HANDLE_STMT, statement, "concurrency verify close");
        expect(SQLExecDirect(statement, reinterpret_cast<SQLCHAR *>(const_cast<char *>("DROP TABLE Q13_CONC")), SQL_NTS), SQL_HANDLE_STMT, statement, "concurrency drop table");
        expect(SQLFreeHandle(SQL_HANDLE_STMT, statement), SQL_HANDLE_STMT, statement, "concurrency verify STMT free");
    }
    close_dbc(admin_environment, admin);
    std::cout << "CONCURRENCY 10 sessions PASS\n";
}
void test_dsn(const char *dsn_name) {
    SQLHENV environment = nullptr;
    SQLHDBC connection = nullptr;
    expect(SQLAllocHandle(SQL_HANDLE_ENV, nullptr, &environment), SQL_HANDLE_ENV, environment, "DSN ENV allocate");
    expect(SQLSetEnvAttr(environment, SQL_ATTR_ODBC_VERSION, reinterpret_cast<SQLPOINTER>(SQL_OV_ODBC3_80), 0),
        SQL_HANDLE_ENV, environment, "DSN ENV version");
    expect(SQLAllocHandle(SQL_HANDLE_DBC, environment, &connection), SQL_HANDLE_ENV, environment, "DSN DBC allocate");
    std::u16string name = wide_ascii(dsn_name);
    std::u16string user = u"SYSTEM";
    std::u16string password = u"HelloWorldDB";
    const SQLRETURN rc = SQLConnectW(connection, wide_ptr(name), SQL_NTS, wide_ptr(user), SQL_NTS, wide_ptr(password), SQL_NTS);
    if (!SQL_SUCCEEDED(rc)) { show_diagnostics(SQL_HANDLE_DBC, connection); check(false, "DSN connect"); }
    simple_query(connection);
    expect(SQLDisconnect(connection), SQL_HANDLE_DBC, connection, "DSN disconnect");
    expect(SQLFreeHandle(SQL_HANDLE_DBC, connection), SQL_HANDLE_DBC, connection, "DSN DBC free");
    expect(SQLFreeHandle(SQL_HANDLE_ENV, environment), SQL_HANDLE_ENV, environment, "DSN ENV free");
}
}
int main(int argc, char **argv) {
    if (argc < 2) {
        std::cerr << "usage: hwdb_dm_cases <port> [mode]\n";
        return 2;
    }
    return run_checks([&] {
        const std::string port = argv[1];
        const std::string mode = argc > 2 ? argv[2] : "core";
        if (mode == "dsn") {
            test_dsn(std::getenv("HWDB_TEST_DSN") ? std::getenv("HWDB_TEST_DSN") : "hwdb");
            return;
        }
        if (mode == "concurrency") {
            concurrency_case(port);
            return;
        }
        SQLHENV environment = nullptr;
        SQLHDBC connection = nullptr;
        expect(SQLAllocHandle(SQL_HANDLE_ENV, nullptr, &environment), SQL_HANDLE_ENV, environment, "ENV allocate");
        expect(SQLSetEnvAttr(environment, SQL_ATTR_ODBC_VERSION, reinterpret_cast<SQLPOINTER>(SQL_OV_ODBC3_80), 0),
            SQL_HANDLE_ENV, environment, "ENV version");
        expect(SQLAllocHandle(SQL_HANDLE_DBC, environment, &connection), SQL_HANDLE_ENV, environment, "DBC allocate");
        auto settings = connection_settings(port, mode == "login-timeout" ? "" : "");
        if (mode == "login-timeout") {
            expect(SQLSetConnectAttr(connection, SQL_ATTR_LOGIN_TIMEOUT, reinterpret_cast<SQLPOINTER>(static_cast<std::uintptr_t>(1)), 0),
                SQL_HANDLE_DBC, connection, "set login timeout");
            const auto started = std::chrono::steady_clock::now();
            const auto rc = SQLDriverConnectW(connection, nullptr, wide_ptr(settings), SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT);
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
            check(rc == SQL_ERROR, "login timeout fails");
            check(elapsed < 5000, "login timeout honored");
            SQLCHAR state[6]{};
            check(SQLGetDiagRec(SQL_HANDLE_DBC, connection, 1, state, nullptr, diagnostic_message, sizeof(diagnostic_message), nullptr) == SQL_SUCCESS, "login timeout diagnostic");
            std::cout << "LOGIN_TIMEOUT_STATE=" << state << " ELAPSED=" << elapsed << "\n";
            expect(SQLFreeHandle(SQL_HANDLE_DBC, connection), SQL_HANDLE_DBC, connection, "timeout DBC free");
            expect(SQLFreeHandle(SQL_HANDLE_ENV, environment), SQL_HANDLE_ENV, environment, "timeout ENV free");
            return;
        }
        const auto connected = SQLDriverConnectW(connection, nullptr, wide_ptr(settings), SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT);
        if (!SQL_SUCCEEDED(connected)) {
            show_diagnostics(SQL_HANDLE_DBC, connection);
            SQLCHAR state[6]{};
            SQLINTEGER native = 0;
            if (SQLGetDiagRec(SQL_HANDLE_DBC, connection, 1, state, &native, diagnostic_message, sizeof(diagnostic_message), nullptr) == SQL_SUCCESS)
                std::cout << "CONNECT_STATE=" << state << " NATIVE=" << native << "\n";
            expect(SQLFreeHandle(SQL_HANDLE_DBC, connection), SQL_HANDLE_DBC, connection, "failed DBC free");
            expect(SQLFreeHandle(SQL_HANDLE_ENV, environment), SQL_HANDLE_ENV, environment, "failed ENV free");
            check(false, "connect failed");
        }
        if (mode == "simple") simple_query(connection);
        else if (mode == "udp-big") udp_big_query(connection);
        else if (mode == "exec") execute_env_sql(connection);
        else if (mode == "udp-idle") { simple_query(connection); std::this_thread::sleep_for(std::chrono::milliseconds(2200)); simple_query(connection); }
        else {
            run_query_cases(connection);
            run_prepare_cases(connection, environment, settings);
            run_descriptor_cases(connection);
            run_data_cases(connection);
            run_transaction_cases(connection, environment, settings);
            run_catalog_cases(connection, environment, settings);
        }
        expect(SQLDisconnect(connection), SQL_HANDLE_DBC, connection, "disconnect");
        expect(SQLFreeHandle(SQL_HANDLE_DBC, connection), SQL_HANDLE_DBC, connection, "DBC free");
        expect(SQLFreeHandle(SQL_HANDLE_ENV, environment), SQL_HANDLE_ENV, environment, "ENV free");
    });
}
