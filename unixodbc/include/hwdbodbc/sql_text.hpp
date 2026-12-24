#pragma once
#include "hwdbodbc/text.hpp"

namespace hwdbodbc {
/** ODBC escape(`{d}`, `{t}`, `{ts}`, `{fn}`, `{oj}`, `{escape}`)를 SQL 문법으로만 변환한다. 실행하지 않는다. */
std::string native_sql(std::string_view input);

/** 문자열·식별자·주석 안의 `?` 를 제외하고 바인딩 파라미터 개수를 센다. */
std::size_t parameter_count(std::string_view input);
}
