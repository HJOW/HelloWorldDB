#pragma once
#include "hwdbodbc/entry_point.hpp"
#include "hwdbodbc/types.hpp"
#include <atomic>
#include <memory>
#include <mutex>
#include <array>
#include <unordered_map>

namespace hwdbodbc {
class Session;
struct RequestControl;
struct ReconnectState;
struct Statement;
/** 모든 ODBC 핸들의 공통 부분이다. id, 부모, 뮤텍스, 해제 표시와 진단 목록을 가진다. */
struct Handle {
    const SQLSMALLINT type;
    SQLHANDLE id = SQL_NULL_HANDLE;
    std::shared_ptr<Handle> parent;
    std::shared_ptr<std::recursive_mutex> mutex;
    std::atomic<bool> alive{true};
    std::atomic<std::size_t> children{0};
    Diagnostic diagnostic;
    explicit Handle(SQLSMALLINT kind) : type(kind), mutex(std::make_shared<std::recursive_mutex>()) {}
    virtual ~Handle() = default;
};
/** SQL_HANDLE_ENV 핸들이다. ODBC 버전과 할당된 DBC 자식 수를 관리한다. */
struct Environment : Handle {
    SQLUINTEGER version = 0;
    Environment() : Handle(SQL_HANDLE_ENV) {}
};
/** SQL_HANDLE_DBC 핸들이다. 접속 옵션, 세션, 트랜잭션/자동 커밋, 타임아웃을 보관한다. */
struct Connection : Handle {
    bool connected = false;
    std::string server_name;
    std::shared_ptr<Session> session;
    std::shared_ptr<ReconnectState> reconnect;
    SQLUINTEGER login_timeout = 0;
    SQLUINTEGER connection_timeout = 0;
    SQLUINTEGER metadata_id = SQL_FALSE;
    SQLUINTEGER autocommit = SQL_AUTOCOMMIT_ON;
    SQLUINTEGER fetch_size = 500;
    SQLHWND window = nullptr;
    Connection() : Handle(SQL_HANDLE_DBC) {}
};
/** descriptor 의 역할이다. application=ARD/APD, row=IRD, parameter=IPD 이다. */
enum class DescriptorRole { application, row, parameter };
/** descriptor 레코드 하나의 바인딩·변환·메타데이터 상태이다. */
struct DescriptorRecord {
    bool bound = false;
    SQLSMALLINT type = SQL_C_DEFAULT;
    SQLSMALLINT parameter_type = SQL_PARAM_INPUT;
    SQLPOINTER data = nullptr;
    SQLLEN capacity = 0;
    SQLLEN* indicator = nullptr;
    SQLLEN* octet_length_pointer = nullptr;
    ConversionSpec conversion;
    SQLULEN length = 0;
    SQLINTEGER radix = 0;
    SQLSMALLINT unnamed = SQL_UNNAMED;
    SqlType metadata;
};
/** SQL_HANDLE_DESC 핸들이다. 레코드 배열과 배열 크기·offset·status 포인터를 가진다. */
struct Descriptor : Handle {
    std::weak_ptr<Statement> owner;
    bool automatic = false;
    DescriptorRole role = DescriptorRole::application;
    std::vector<DescriptorRecord> records;
    SQLULEN array_size = 1;
    SQLULEN bind_type = SQL_BIND_BY_COLUMN;
    SQLLEN* bind_offset = nullptr;
    SQLUSMALLINT* array_status = nullptr;
    SQLULEN* rows_processed = nullptr;
    Descriptor() : Handle(SQL_HANDLE_DESC) {}
};
/** 실행 하나를 취소할 때 다른 스레드가 공유하는 플래그이다. */
struct OperationControl { std::atomic<bool> cancelled{false}; };
// 실행 중인 배열 위치와 분할 입력만 소유한다. 앱의 바인딩 주소는 해제하지 않는다.
/** 파라미터 배열·DAE 실행 중의 위치와 분할 입력 버퍼를 소유한다. */
struct ParameterExecution {
    SQLULEN row = 0, successful = 0;
    SQLLEN affected = 0;
    std::size_t parameter = 0, bytes = 0;
    bool failed = false, warnings = false, row_warning = false, pending = false;
    bool requested = false, supplied = false, null_value = false;
    SQLLEN expected = -1;
    DescriptorRecord binding;
    SqlType target;
    std::vector<unsigned char> input;
    Json parameters = Json::array();
    Diagnostic diagnostic;
};
/** SQL_HANDLE_STMT 핸들이다. 준비·커서·결과·descriptor 4개·속성 상태를 가진다. */
struct Statement : Handle {
    std::shared_ptr<RequestControl> active_request;
    std::shared_ptr<OperationControl> active_operation;
    std::unique_ptr<ParameterExecution> parameter_execution;
    std::array<std::shared_ptr<Descriptor>, 4> descriptors;
    std::array<std::shared_ptr<Descriptor>, 4> automatic_descriptors;
    bool auto_ipd = false;
    bool prepared_rows = false;
    bool executed = false;
    bool cursor_open = false;
    bool current_row = false;
    bool has_more = false;
    std::uint64_t cursor = 0;
    std::uint64_t prepared = 0;
    std::vector<SqlType> parameter_metadata;
    bool parameter_metadata_dirty = false;
    Json rows = Json::array();
    std::size_t next_row = 0;
    SQLLEN row_count = 0;
    SQLULEN row_number = 0;
    SQLULEN fetched_total = 0;
    SQLULEN max_rows = 0;
    SQLUINTEGER retrieve_data = SQL_RD_ON;
    SQLUINTEGER query_timeout = 0;
    SQLUINTEGER metadata_id = SQL_FALSE;
    SQLUINTEGER noscan = SQL_NOSCAN_OFF;
    std::string cursor_name;
    std::string automatic_cursor_name;
    std::vector<DataStream> streams;
    SQLUSMALLINT last_get_column = 0;
    Statement() : Handle(SQL_HANDLE_STMT) {}
};

// 레지스트리 잠금은 검색/등록에만 쓴다. SQL 요청을 전역으로 직렬화하지 않는다.
/** 레지스트리에서 핸들 종류와 ID 가 일치하는 살아 있는 핸들을 찾는다. */
std::shared_ptr<Handle> find_handle(SQLSMALLINT type, SQLHANDLE id);
/** 새 핸들에 재사용하지 않는 ID 를 부여하고 전역 레지스트리에 등록한다. */
void publish_handles(const std::vector<std::shared_ptr<Handle>>& handles);
/** 해제한 핸들 ID 를 레지스트리에서 지운다. */
void erase_handle(SQLHANDLE id);
/** 연결에 속한 자식 STMT/DESC 핸들을 모두 무효화한다(SQLDisconnect). */
void invalidate_connection_children(Connection& connection);
/** 연결에 속한 살아 있는 모든 문장을 돌려준다. */
std::vector<std::shared_ptr<Statement>> connection_statements(const Connection& connection);
/** 환경에 속한 모든 연결을 돌려준다. */
std::vector<std::shared_ptr<Connection>> environment_connections(const Environment& environment);
/** 연결에 속한 명시적 descriptor 를 모두 돌려준다. */
std::vector<std::shared_ptr<Descriptor>> connection_descriptors(const Connection& connection);
/** 실행 전/NEED_DATA 로컬 취소 상태를 정리한다. 서버 요청이 없는 취소만 여기서 끝난다. */
void settle_local_cancellation(Statement& statement);
/** 문장 호출이 끝난 뒤 취소 경합과 파라미터 실행 상태를 정리한다. */
SQLRETURN finish_statement_call(Statement& statement, SQLRETURN result);
/** SQLAllocHandle 구현이다. 부모 상태와 ODBC 버전을 검사하고 새 핸들을 만든다. */
SQLRETURN allocate_handle(SQLSMALLINT type, SQLHANDLE input, SQLHANDLE* output);
/** SQLFreeHandle 구현이다. 자식·연결·자동 descriptor 해제 제한을 검사한다. */
SQLRETURN free_handle(SQLSMALLINT type, SQLHANDLE input);

template<class T, class Function>
SQLRETURN with_handle(SQLSMALLINT type, SQLHANDLE id, bool clear, Function&& function, bool allow_data = false) noexcept {
    return entry_point(nullptr, [&]() -> SQLRETURN {
        auto handle = find_handle(type, id);
        if (!handle) return SQL_INVALID_HANDLE;
        std::lock_guard<std::recursive_mutex> lock(*handle->mutex);
        if (!handle->alive) return SQL_INVALID_HANDLE;
        if (clear) handle->diagnostic.clear();
        auto result = entry_point(clear ? &handle->diagnostic : nullptr,
            [&] {
                if (clear && type == SQL_HANDLE_STMT) settle_local_cancellation(static_cast<Statement&>(*handle));
                if (clear && !allow_data && type == SQL_HANDLE_STMT && static_cast<Statement&>(*handle).parameter_execution)
                    throw DriverError("HY010", "Complete or cancel the data-at-execution operation first.");
                return function(static_cast<T&>(*handle));
            });
        if (clear && type == SQL_HANDLE_STMT)
            result = entry_point(&handle->diagnostic,[&] { return finish_statement_call(static_cast<Statement&>(*handle),result); });
        if (clear) handle->diagnostic.return_code = result;
        return result;
    });
}
} // namespace hwdbodbc
