#pragma once
#include "hwdbodbc/protocol.hpp"
#include "hwdbodbc/entry_point.hpp"

namespace hwdbodbc {
/** 서버 컬럼 메타데이터를 ODBC SQL 타입·기본 C 타입·길이 정보로 해석한 결과이다. */
struct SqlType {
    std::string name;              // 컬럼/파라미터 이름
    std::string declared;          // 서버 선언 표기(예: DECIMAL(12,3))
    std::string type_name;         // 서버 정규 typeName
    SQLSMALLINT sql_type = SQL_UNKNOWN_TYPE;
    SQLSMALLINT default_c = SQL_C_CHAR;
    SQLULEN size = 0;              // 문자 수·정밀도 등 ODBC ColumnSize
    SQLLEN octets = 0;             // 기본 버퍼 옥텟 길이
    SQLLEN display_size = 0;
    SQLSMALLINT scale = 0;
    SQLSMALLINT nullable = SQL_NULLABLE_UNKNOWN;
    SQLSMALLINT interval_code = 0;
    SQLINTEGER leading_precision = 2;
};

/** 서버 컬럼 메타데이터 JSON 을 SqlType 으로 바꾼다. 모르는 typeName 은 08S01 이다. */
SqlType sql_type(const Json& metadata);

/** ODBC C 타입 상수인지 검사한다. SDL C_DEFAULT 와 지원 구조체 타입을 포함한다. */
bool valid_c_type(SQLSMALLINT type);

/** 고정 크기 C 타입의 바이트 수를 돌려준다. 가변 타입은 0 이다. */
std::size_t fixed_c_size(SQLSMALLINT type);

/** SQL_C_NUMERIC·INTERVAL 등의 변환 사양으로 IRD/IPD 에 저장된 값을 옮긴다. */
struct ConversionSpec {
    SQLSMALLINT precision = 38;
    SQLSMALLINT scale = 0;
    SQLINTEGER leading_precision = 2;
    SQLSMALLINT fractional_precision = 6;
};

/** SQLGetData 분할 수신 상태이다. 컬럼별 오프셋과 타입 변경 여부를 기억한다. */
struct DataStream {
    std::size_t offset = 0;
    bool done = false;
    SQLSMALLINT type = SQL_C_DEFAULT;
};

/** 서버 JSON 값을 요청한 C 타입 응용 버퍼로 변환한다. NULL indicator, 잘림 01004, 경고 01S07 을 기록한다. */
SQLRETURN convert_value(const Json& value, const SqlType& source, SQLSMALLINT type,
    SQLPOINTER output, SQLLEN capacity, SQLLEN* indicator, Diagnostic& diagnostic,
    DataStream* stream = nullptr, const ConversionSpec& spec = {}, SQLLEN row = SQL_ROW_NUMBER_UNKNOWN,
    SQLINTEGER column = SQL_COLUMN_NUMBER_UNKNOWN);

/** SQL_NUMERIC_STRUCT 를 정밀도 손실 없이 10진 문자열로 바꾼다. */
std::string numeric_text(const SQL_NUMERIC_STRUCT& numeric);

/** 10진 문자열을 지정 정밀도·스케일의 SQL_NUMERIC_STRUCT 로 바꾼다. 소수 손실 시 truncated=true 이다. */
SQL_NUMERIC_STRUCT numeric_struct(std::string_view text, SQLSMALLINT precision, SQLSMALLINT scale, bool& truncated);
}
