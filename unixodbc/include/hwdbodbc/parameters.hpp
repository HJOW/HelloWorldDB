#pragma once
#include "hwdbodbc/handles.hpp"

namespace hwdbodbc {
/** SQLBindParameter 의 SQL 타입·크기·스케일을 서버 파라미터 메타데이터로 바꾼다. 지원하지 않는 타입은 HY104/HY004/HYC00 이다. */
SqlType parameter_type(SQLSMALLINT type, SQLULEN size, SQLSMALLINT scale, SQLINTEGER leading_precision = 2);

/** 응용 APD 바인딩에서 실행 시점 값을 읽어 JSON 파라미터 값으로 만든다. SQL_C_NUMERIC·64비트 정수는 정밀도를 유지한다. */
Json parameter_value(const DescriptorRecord& application, const SqlType& target, Diagnostic& diagnostic,
    SQLULEN offset = 0, SQLINTEGER number = SQL_COLUMN_NUMBER_UNKNOWN, SQLLEN row = 1);
}
