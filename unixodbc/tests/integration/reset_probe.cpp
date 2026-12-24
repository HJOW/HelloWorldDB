// 드라이버 .so 를 직접 dlopen 하여 SQL_ATTR_RESET_CONNECTION, 함수 보고, 속성 오류를 시험한다.
//
// 사용법: hwdb_reset_probe <libhwdbodbc.so> <port>
// Manager 를 거치지 않으므로 Manager 가 대신 답하는 능력 보고와 구분되는 직접 증거이다.
#include "hwdbodbc/odbc.hpp"
#include "../helpers/check.hpp"
#include <algorithm>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>
#include <vector>

class Driver {
    void *module = nullptr;
    template <class Function> void resolve(Function &function, const char *name) {
        const auto address = dlsym(module, name);
        if (!address) std::cerr << "missing export: " << name << '\n';
        check(address != nullptr, "driver symbol export");
        std::memcpy(&function, &address, sizeof(function));
    }
public:
#define HWDB_APIS(X) X(SQLAllocHandle) X(SQLFreeHandle) X(SQLSetEnvAttr) X(SQLDriverConnectW) X(SQLDisconnect) \
    X(SQLSetConnectAttr) X(SQLGetConnectAttr) X(SQLGetDiagRec) X(SQLExecDirectW) X(SQLPrepareW) X(SQLExecute) \
    X(SQLBindParameter) X(SQLBindCol) X(SQLFetch) X(SQLGetData) X(SQLCloseCursor) X(SQLGetStmtAttr) X(SQLSetStmtAttr) \
    X(SQLGetDescField) X(SQLGetCursorNameW) X(SQLSetCursorNameW) X(SQLGetFunctions) X(SQLGetInfo)
#define HWDB_DECLARE(name) decltype(&::name) name = nullptr;
    HWDB_APIS(HWDB_DECLARE)
#undef HWDB_DECLARE
    explicit Driver(const char *path) {
        module = dlopen(std::filesystem::absolute(path).c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!module) std::cerr << dlerror() << '\n';
        check(module != nullptr, "reset driver load");
#define HWDB_RESOLVE(name) resolve(name, #name);
        HWDB_APIS(HWDB_RESOLVE)
#undef HWDB_RESOLVE
    }
    ~Driver() { if (module) dlclose(module); }
    bool exports(const std::string &name) const { return dlsym(module, name.c_str()) != nullptr; }
#undef HWDB_APIS
};

namespace {
using UString = std::u16string;
UString ascii(const std::string &text) { UString out; for (unsigned char ch : text) out.push_back(static_cast<char16_t>(ch)); return out; }
SQLWCHAR *wide(const UString &text) { return reinterpret_cast<SQLWCHAR *>(const_cast<char16_t *>(text.c_str())); }
SQLPOINTER number(SQLULEN value) { return reinterpret_cast<SQLPOINTER>(value); }
void expect(Driver &driver, SQLRETURN result, SQLSMALLINT type, SQLHANDLE handle, const char *operation) {
    if (SQL_SUCCEEDED(result)) return;
    SQLCHAR state[6]{}, message[1024]{};
    driver.SQLGetDiagRec(type, handle, 1, state, nullptr, message, sizeof(message), nullptr);
    std::cerr << operation << " " << state << " " << message << '\n';
    check(false, operation);
}
void error(Driver &driver, SQLRETURN result, SQLSMALLINT type, SQLHANDLE handle, const char *expected) {
    check(result == SQL_ERROR, "reset operation error");
    SQLCHAR state[6]{}, message[128]{};
    check(driver.SQLGetDiagRec(type, handle, 1, state, nullptr, message, sizeof(message), nullptr) == SQL_SUCCESS, "reset diagnostic");
    if (std::strcmp(reinterpret_cast<char *>(state), expected)) std::cerr << state << " != " << expected << '\n';
    check(!std::strcmp(reinterpret_cast<char *>(state), expected), "reset SQLSTATE");
}
SQLHDBC connect(Driver &driver, SQLHENV environment, const UString &settings) {
    SQLHDBC result = nullptr;
    check(driver.SQLAllocHandle(SQL_HANDLE_DBC, environment, &result) == SQL_SUCCESS, "reset DBC allocate");
    expect(driver, driver.SQLDriverConnectW(result, nullptr, wide(settings), SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT),
        SQL_HANDLE_DBC, result, "reset login");
    return result;
}
SQLHSTMT allocate(Driver &driver, SQLHDBC connection) {
    SQLHSTMT result = nullptr;
    check(driver.SQLAllocHandle(SQL_HANDLE_STMT, connection, &result) == SQL_SUCCESS, "reset STMT allocate");
    return result;
}
void sql(Driver &driver, SQLHSTMT statement, const UString &query) {
    expect(driver, driver.SQLExecDirectW(statement, wide(query), SQL_NTS), SQL_HANDLE_STMT, statement, "reset SQL");
}
UString scalar(Driver &driver, SQLHSTMT statement, const UString &query) {
    sql(driver, statement, query);
    expect(driver, driver.SQLFetch(statement), SQL_HANDLE_STMT, statement, "reset scalar fetch");
    SQLWCHAR text[256]{};
    SQLLEN length = 0;
    expect(driver, driver.SQLGetData(statement, 1, SQL_C_WCHAR, text, sizeof(text), &length), SQL_HANDLE_STMT, statement, "reset scalar data");
    expect(driver, driver.SQLCloseCursor(statement), SQL_HANDLE_STMT, statement, "reset scalar close");
    return UString(reinterpret_cast<const char16_t *>(text));
}
void close(Driver &driver, SQLHDBC connection, SQLHSTMT statement) {
    check(driver.SQLFreeHandle(SQL_HANDLE_STMT, statement) == SQL_SUCCESS, "reset STMT free");
    expect(driver, driver.SQLDisconnect(connection), SQL_HANDLE_DBC, connection, "reset disconnect");
    check(driver.SQLFreeHandle(SQL_HANDLE_DBC, connection) == SQL_SUCCESS, "reset DBC free");
}
struct ApiName { SQLUSMALLINT id; const char *name; bool wide; };
const ApiName reported_functions[] = {
    {SQL_API_SQLALLOCHANDLE, "SQLAllocHandle", false}, {SQL_API_SQLFREEHANDLE, "SQLFreeHandle", false}, {SQL_API_SQLSETENVATTR, "SQLSetEnvAttr", false},
    {SQL_API_SQLGETENVATTR, "SQLGetEnvAttr", false}, {SQL_API_SQLGETDIAGREC, "SQLGetDiagRec", true}, {SQL_API_SQLGETDIAGFIELD, "SQLGetDiagField", true},
    {SQL_API_SQLCONNECT, "SQLConnect", true}, {SQL_API_SQLDRIVERCONNECT, "SQLDriverConnect", true}, {SQL_API_SQLDISCONNECT, "SQLDisconnect", false},
    {SQL_API_SQLGETFUNCTIONS, "SQLGetFunctions", false}, {SQL_API_SQLGETCONNECTATTR, "SQLGetConnectAttr", true}, {SQL_API_SQLSETCONNECTATTR, "SQLSetConnectAttr", true},
    {SQL_API_SQLGETSTMTATTR, "SQLGetStmtAttr", true}, {SQL_API_SQLGETINFO, "SQLGetInfo", true}, {SQL_API_SQLEXECDIRECT, "SQLExecDirect", true},
    {SQL_API_SQLNUMRESULTCOLS, "SQLNumResultCols", false}, {SQL_API_SQLROWCOUNT, "SQLRowCount", false}, {SQL_API_SQLDESCRIBECOL, "SQLDescribeCol", true},
    {SQL_API_SQLCOLATTRIBUTE, "SQLColAttribute", true}, {SQL_API_SQLBINDCOL, "SQLBindCol", false}, {SQL_API_SQLFETCH, "SQLFetch", false},
    {SQL_API_SQLFETCHSCROLL, "SQLFetchScroll", false}, {SQL_API_SQLGETDATA, "SQLGetData", false}, {SQL_API_SQLCLOSECURSOR, "SQLCloseCursor", false},
    {SQL_API_SQLFREESTMT, "SQLFreeStmt", false}, {SQL_API_SQLMORERESULTS, "SQLMoreResults", false}, {SQL_API_SQLGETCURSORNAME, "SQLGetCursorName", true},
    {SQL_API_SQLSETCURSORNAME, "SQLSetCursorName", true}, {SQL_API_SQLSETSTMTATTR, "SQLSetStmtAttr", true}, {SQL_API_SQLPREPARE, "SQLPrepare", true},
    {SQL_API_SQLEXECUTE, "SQLExecute", false}, {SQL_API_SQLNUMPARAMS, "SQLNumParams", false}, {SQL_API_SQLDESCRIBEPARAM, "SQLDescribeParam", false},
    {SQL_API_SQLBINDPARAMETER, "SQLBindParameter", false}, {SQL_API_SQLNATIVESQL, "SQLNativeSql", true}, {SQL_API_SQLGETDESCFIELD, "SQLGetDescField", true},
    {SQL_API_SQLSETDESCFIELD, "SQLSetDescField", true}, {SQL_API_SQLGETDESCREC, "SQLGetDescRec", true}, {SQL_API_SQLSETDESCREC, "SQLSetDescRec", false},
    {SQL_API_SQLCOPYDESC, "SQLCopyDesc", false}, {SQL_API_SQLPARAMDATA, "SQLParamData", false}, {SQL_API_SQLPUTDATA, "SQLPutData", false},
    {SQL_API_SQLCANCEL, "SQLCancel", false}, {SQL_API_SQLENDTRAN, "SQLEndTran", false}, {SQL_API_SQLTABLES, "SQLTables", true},
    {SQL_API_SQLCOLUMNS, "SQLColumns", true}, {SQL_API_SQLSTATISTICS, "SQLStatistics", true}, {SQL_API_SQLSPECIALCOLUMNS, "SQLSpecialColumns", true},
    {SQL_API_SQLPRIMARYKEYS, "SQLPrimaryKeys", true}, {SQL_API_SQLFOREIGNKEYS, "SQLForeignKeys", true}, {SQL_API_SQLTABLEPRIVILEGES, "SQLTablePrivileges", true},
    {SQL_API_SQLCOLUMNPRIVILEGES, "SQLColumnPrivileges", true}, {SQL_API_SQLPROCEDURES, "SQLProcedures", true}, {SQL_API_SQLPROCEDURECOLUMNS, "SQLProcedureColumns", true},
    {SQL_API_SQLGETTYPEINFO, "SQLGetTypeInfo", true},
};
const ApiName excluded_functions[] = {
    {SQL_API_SQLBROWSECONNECT, "SQLBrowseConnect", true}, {SQL_API_SQLBULKOPERATIONS, "SQLBulkOperations", false}, {SQL_API_SQLSETPOS, "SQLSetPos", false},
};
bool bit_set(const std::vector<SQLUSMALLINT> &bitmap, SQLUSMALLINT id) { return (bitmap[id >> 4] & (1U << (id & 15))) != 0; }
void check_function_reporting(Driver &driver, SQLHDBC connection) {
    std::set<SQLUSMALLINT> reported;
    for (SQLUSMALLINT id = 1; id <= 1100; ++id) {
        if (id == SQL_API_ODBC3_ALL_FUNCTIONS) continue;
        SQLUSMALLINT supported = 99;
        check(driver.SQLGetFunctions(connection, id, &supported) == SQL_SUCCESS, "single function query succeeds");
        check(supported == SQL_TRUE || supported == SQL_FALSE, "single function answer is a boolean");
        if (supported == SQL_TRUE) reported.insert(id);
    }
    for (const auto &api : reported_functions) {
        if (!reported.count(api.id)) { std::cerr << "not reported: " << api.name << '\n'; check(false, "function with an export is reported as supported"); }
        if (!driver.exports(api.name)) { std::cerr << "not exported: " << api.name << '\n'; check(false, "reported function is exported"); }
        if (api.wide && !driver.exports(std::string(api.name) + "W")) { std::cerr << "not exported: " << api.name << "W\n"; check(false, "reported function has a W export"); }
    }
    for (const auto id : reported) {
        const auto known = std::any_of(std::begin(reported_functions), std::end(reported_functions), [&](const ApiName &api) { return api.id == id; });
        if (!known) std::cerr << "unlisted reported function id " << id << '\n';
        check(known, "every function reported as supported is in the verified table");
    }
    check(reported.size() == std::size(reported_functions), "reported function count matches the table");
    for (const auto &api : excluded_functions) {
        if (reported.count(api.id)) std::cerr << "reported although excluded: " << api.name << '\n';
        check(!reported.count(api.id), "excluded function is not reported");
        check(!driver.exports(api.name) && !driver.exports(std::string(api.name) + "W"), "excluded function is not exported");
    }
    std::vector<SQLUSMALLINT> bitmap(SQL_API_ODBC3_ALL_FUNCTIONS_SIZE, 0);
    check(driver.SQLGetFunctions(connection, SQL_API_ODBC3_ALL_FUNCTIONS, bitmap.data()) == SQL_SUCCESS, "ODBC 3 function bitmap");
    for (SQLUSMALLINT id = 1; id <= 1100; ++id) {
        if (id == SQL_API_ODBC3_ALL_FUNCTIONS) continue;
        check(bit_set(bitmap, id) == (reported.count(id) != 0), "bitmap agrees with the single queries");
    }
    SQLUSMALLINT legacy[100]{};
    check(driver.SQLGetFunctions(connection, SQL_API_ALL_FUNCTIONS, legacy) == SQL_SUCCESS, "ODBC 2 function array");
    for (SQLUSMALLINT id = 1; id < 100; ++id) check((legacy[id] == SQL_TRUE) == (reported.count(id) != 0), "legacy array agrees with the single queries");
}
void check_unsupported_attributes(Driver &driver, SQLHDBC connection, SQLHSTMT statement) {
    for (const int attribute : {SQL_ATTR_PACKET_SIZE, SQL_ATTR_TRANSLATE_LIB, SQL_ATTR_TRANSLATE_OPTION, SQL_ATTR_ENLIST_IN_DTC}) {
        error(driver, driver.SQLSetConnectAttr(connection, attribute, number(0), 0), SQL_HANDLE_DBC, connection, "HYC00");
        SQLUINTEGER value = 0;
        error(driver, driver.SQLGetConnectAttr(connection, attribute, &value, 0, nullptr), SQL_HANDLE_DBC, connection, "HYC00");
    }
    error(driver, driver.SQLSetConnectAttr(connection, 99999, number(0), 0), SQL_HANDLE_DBC, connection, "HY092");
    error(driver, driver.SQLSetStmtAttr(statement, 99999, number(0), 0), SQL_HANDLE_STMT, statement, "HY092");
    SQLULEN value = 99;
    check(driver.SQLSetStmtAttr(statement, SQL_ATTR_KEYSET_SIZE, number(0), 0) == SQL_SUCCESS, "default keyset size is accepted");
    check(driver.SQLSetStmtAttr(statement, SQL_ATTR_KEYSET_SIZE, number(5), 0) == SQL_SUCCESS_WITH_INFO, "non-default keyset size is substituted");
    SQLCHAR state[6]{}, message[64]{};
    check(driver.SQLGetDiagRec(SQL_HANDLE_STMT, statement, 1, state, nullptr, message, sizeof(message), nullptr) == SQL_SUCCESS
        && !std::strcmp(reinterpret_cast<char *>(state), "01S02"), "keyset substitution is reported as 01S02");
    expect(driver, driver.SQLGetStmtAttr(statement, SQL_ATTR_KEYSET_SIZE, &value, 0, nullptr), SQL_HANDLE_STMT, statement, "keyset size getter");
    check(value == 0, "keyset size stays at the default");
    expect(driver, driver.SQLGetStmtAttr(statement, SQL_ATTR_SIMULATE_CURSOR, &value, 0, nullptr), SQL_HANDLE_STMT, statement, "simulate cursor getter");
    check(value == SQL_SC_NON_UNIQUE, "cursor simulation defaults to non unique");
    check(driver.SQLSetStmtAttr(statement, SQL_ATTR_SIMULATE_CURSOR, number(SQL_SC_UNIQUE), 0) == SQL_SUCCESS_WITH_INFO, "unique cursor simulation is substituted");
    error(driver, driver.SQLSetStmtAttr(statement, SQL_ATTR_SIMULATE_CURSOR, number(99), 0), SQL_HANDLE_STMT, statement, "HY024");
    check(driver.SQLSetStmtAttr(statement, SQL_ATTR_ASYNC_STMT_EVENT, nullptr, 0) == SQL_SUCCESS, "clearing the async event is accepted");
    error(driver, driver.SQLSetStmtAttr(statement, SQL_ATTR_ASYNC_STMT_EVENT, number(1), 0), SQL_HANDLE_STMT, statement, "HYC00");
    SQLPOINTER event = number(7);
    expect(driver, driver.SQLGetStmtAttr(statement, SQL_ATTR_ASYNC_STMT_EVENT, &event, 0, nullptr), SQL_HANDLE_STMT, statement, "async event getter");
    check(event == nullptr, "no async event is registered");
}
void check_async_reporting(Driver &driver, SQLHDBC connection) {
    SQLUINTEGER value = 99;
    check(driver.SQLGetInfo(connection, SQL_ASYNC_MODE, &value, 0, nullptr) == SQL_SUCCESS && value == SQL_AM_NONE, "SQL_ASYNC_MODE reports no asynchronous execution");
    value = 99;
    check(driver.SQLGetInfo(connection, SQL_ASYNC_DBC_FUNCTIONS, &value, 0, nullptr) == SQL_SUCCESS && value == SQL_ASYNC_DBC_NOT_CAPABLE, "SQL_ASYNC_DBC_FUNCTIONS reports not capable");
    value = 99;
    check(driver.SQLGetInfo(connection, SQL_ASYNC_NOTIFICATION, &value, 0, nullptr) == SQL_SUCCESS && value == SQL_ASYNC_NOTIFICATION_NOT_CAPABLE, "SQL_ASYNC_NOTIFICATION reports not capable");
}
}
int main(int argc, char **argv) {
    return run_checks([&] {
        check(argc == 3, "usage: hwdb_reset_probe DRIVER PORT");
        Driver driver(argv[1]);
        const UString port = ascii(argv[2]);
        SQLHENV environment = nullptr;
        check(driver.SQLAllocHandle(SQL_HANDLE_ENV, nullptr, &environment) == SQL_SUCCESS, "reset ENV");
        check(driver.SQLSetEnvAttr(environment, SQL_ATTR_ODBC_VERSION, number(SQL_OV_ODBC3_80), 0) == SQL_SUCCESS, "reset version");
        const UString base = u"Server=127.0.0.1;Port=" + port + u";";
        auto master_connection = connect(driver, environment, base + u"UID=SYSTEM;PWD=HelloWorldDB;");
        auto master = allocate(driver, master_connection);
        sql(driver, master, u"CREATE TABLE Q8_RESET (ID INTEGER PRIMARY KEY)");
        sql(driver, master, u"CREATE USER Q8_NULL_RESET IDENTIFIED BY 'null-reset-test'");
        sql(driver, master, u"GRANT SELECT,INSERT ON SYSTEM.Q8_RESET TO Q8_NULL_RESET");
        auto user_connection = connect(driver, environment, base + u"UID=Q8_NULL_RESET;PWD=null-reset-test;");
        auto user = allocate(driver, user_connection);
        expect(driver, driver.SQLSetCursorNameW(user, wide(u"reset_custom"), SQL_NTS), SQL_HANDLE_STMT, user, "reset custom cursor name");
        const UString null_space = u"SELECT COUNT(*) FROM SYSTEM.SYS_SESSIONS WHERE USER_NAME='Q8_NULL_RESET' AND TABLESPACE_NAME IS NULL";
        check(scalar(driver, user, null_space) == u"1", "initial default tablespace is NULL");
        const auto original_time = scalar(driver, user, u"SELECT CURRENT_TIMESTAMP");
        check(original_time.size() > 6, "timestamp includes zone");
        const auto original_zone = original_time.substr(original_time.size() - 6);
        sql(driver, user, u"USE SYSTEM");
        sql(driver, user, u"SET TIME ZONE '+02:30'");
        expect(driver, driver.SQLSetConnectAttr(user_connection, SQL_ATTR_AUTOCOMMIT, number(SQL_AUTOCOMMIT_OFF), 0), SQL_HANDLE_DBC, user_connection, "reset manual commit");
        sql(driver, user, u"INSERT INTO SYSTEM.Q8_RESET VALUES (1)");
        auto prepared = allocate(driver, user_connection);
        expect(driver, driver.SQLPrepareW(prepared, wide(u"INSERT INTO SYSTEM.Q8_RESET VALUES (?)"), SQL_NTS), SQL_HANDLE_STMT, prepared, "reset prepare");
        SQLINTEGER parameter = 2;
        expect(driver, driver.SQLBindParameter(prepared, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 10, 0, &parameter, 0, nullptr), SQL_HANDLE_STMT, prepared, "reset parameter binding");
        SQLINTEGER output = 777;
        SQLLEN length = 0;
        expect(driver, driver.SQLBindCol(user, 1, SQL_C_SLONG, &output, 0, &length), SQL_HANDLE_STMT, user, "reset column binding");
        sql(driver, user, u"SELECT ID FROM SYSTEM.Q8_RESET");
        expect(driver, driver.SQLSetStmtAttr(user, SQL_ATTR_QUERY_TIMEOUT, number(4), 0), SQL_HANDLE_STMT, user, "reset statement timeout");
        error(driver, driver.SQLSetConnectAttr(user_connection, SQL_ATTR_RESET_CONNECTION, number(0), 0), SQL_HANDLE_DBC, user_connection, "HY024");
        expect(driver, driver.SQLSetConnectAttr(user_connection, SQL_ATTR_RESET_CONNECTION, number(SQL_RESET_CONNECTION_YES), 0), SQL_HANDLE_DBC, user_connection, "physical reset reauthentication");
        check(output == 777, "reset never frees or overwrites application buffers");
        SQLWCHAR cursor_name[129]{};
        expect(driver, driver.SQLGetCursorNameW(user, cursor_name, 129, nullptr), SQL_HANDLE_STMT, user, "reset cursor name getter");
        check(UString(reinterpret_cast<const char16_t *>(cursor_name)).rfind(u"SQL_CUR", 0) == 0, "custom cursor name reset");
        SQLUINTEGER autocommit = 0;
        expect(driver, driver.SQLGetConnectAttr(user_connection, SQL_ATTR_AUTOCOMMIT, &autocommit, 0, nullptr), SQL_HANDLE_DBC, user_connection, "reset autocommit getter");
        check(autocommit == SQL_AUTOCOMMIT_ON, "reset restores autocommit");
        SQLULEN timeout = 99;
        expect(driver, driver.SQLGetStmtAttr(user, SQL_ATTR_QUERY_TIMEOUT, &timeout, 0, nullptr), SQL_HANDLE_STMT, user, "reset query timeout getter");
        check(timeout == 0, "statement timeout reset");
        SQLHDESC descriptor = nullptr;
        expect(driver, driver.SQLGetStmtAttr(user, SQL_ATTR_APP_ROW_DESC, &descriptor, 0, nullptr), SQL_HANDLE_STMT, user, "reset ARD");
        SQLSMALLINT count = -1;
        expect(driver, driver.SQLGetDescField(descriptor, 0, SQL_DESC_COUNT, &count, 0, nullptr), SQL_HANDLE_DESC, descriptor, "reset binding count");
        check(count == 0, "bindings cleared");
        error(driver, driver.SQLFetch(user), SQL_HANDLE_STMT, user, "24000");
        error(driver, driver.SQLExecute(prepared), SQL_HANDLE_STMT, prepared, "HY010");
        check(scalar(driver, master, u"SELECT COUNT(*) FROM Q8_RESET") == u"0", "reset rolls back old transaction");
        check(scalar(driver, user, null_space) == u"1", "reset restores NULL tablespace by fresh login");
        const auto fresh_time = scalar(driver, user, u"SELECT CURRENT_TIMESTAMP");
        check(fresh_time.substr(fresh_time.size() - 6) == original_zone, "reset restores default time zone");
        sql(driver, master, u"ALTER USER Q8_NULL_RESET IDENTIFIED BY 'changed-reset-test'");
        error(driver, driver.SQLSetConnectAttr(user_connection, SQL_ATTR_RESET_CONNECTION, number(SQL_RESET_CONNECTION_YES), 0), SQL_HANDLE_DBC, user_connection, "28000");
        SQLUINTEGER dead = SQL_CD_FALSE;
        expect(driver, driver.SQLGetConnectAttr(user_connection, SQL_ATTR_CONNECTION_DEAD, &dead, 0, nullptr), SQL_HANDLE_DBC, user_connection, "failed reset dead flag");
        check(dead == SQL_CD_TRUE, "failed reset discarded");
        error(driver, driver.SQLExecDirectW(user, wide(u"SELECT 1"), SQL_NTS), SQL_HANDLE_STMT, user, "08S01");
        check(driver.SQLFreeHandle(SQL_HANDLE_STMT, prepared) == SQL_SUCCESS, "reset prepared handle free");
        close(driver, user_connection, user);
        check_function_reporting(driver, master_connection);
        check_async_reporting(driver, master_connection);
        check_unsupported_attributes(driver, master_connection, master);
        sql(driver, master, u"DROP USER Q8_NULL_RESET");
        close(driver, master_connection, master);
        check(driver.SQLFreeHandle(SQL_HANDLE_ENV, environment) == SQL_SUCCESS, "reset ENV free");
        std::cout << "DIRECT reset/rollback/NULL tablespace/timezone/buffers/relogin failure/function reporting PASS\n";
    });
}
