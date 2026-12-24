#pragma once
#include "hwdbodbc/handles.hpp"
#include "hwdbodbc/protocol.hpp"
#include <map>

namespace hwdbodbc {
/** 연결 문자열 옵션이다. 키는 대문자이고 중복 키는 첫 값만 남긴다. 비밀번호는 PWD 에 둔다. */
using Options = std::map<std::string, std::string>;

/** ODBC 연결 문자열을 파싱한다. `{}` 이스케이프와 `}}` 를 처리하고 문법 오류는 HY000 으로 거부한다. */
Options parse_connection_string(std::string_view text);

/** 옵션을 ODBC 연결 문자열로 되돌린다. PWD/PASSWORD 키는 절대 포함하지 않는다. */
std::string connection_string(const Options& options);

/** 정수 옵션을 읽는다. 없으면 fallback, 범위 밖이나 형식 오류는 HY024 이다. */
unsigned option_integer(const Options& options, const char* name, unsigned fallback, unsigned minimum, unsigned maximum);

/** TRUE/1/YES·FALSE/0/NO 불리언 옵션을 읽는다. 형식 오류는 HY024 이다. */
bool option_boolean(const Options& options, const char* name, bool fallback);

/** DSN 을 읽고 TCP/TLS/UDP 전송으로 LOGIN_TIMEOUT 까지 포함해 서버에 로그인한다. 실패 시 DBC 진단을 채우고 예외를 던진다. */
void open_connection(Connection& connection, Options& options);

/** SQL_ATTR_RESET_CONNECTION=YES 를 처리한다. 기존 세션을 닫고 같은 옵션으로 재인증하며 응용 자원은 보존한다. */
void reset_connection(Connection& connection);
}
