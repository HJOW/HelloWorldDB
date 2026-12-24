#pragma once
#include "hwdbodbc/connection.hpp"

namespace hwdbodbc {
/** 문장의 부모 연결을 돌려준다. 연결이 없거나 끊겼으면 08003/08S01 이다. */
Connection& statement_connection(Statement& statement);

/** 문장 요청을 세션에 보낸다. 취소 제어와 query timeout 을 연결한다. */
Json statement_request(Statement& statement, Json message);

/** 서버 커서를 닫고 문장의 행·스트림·커서 상태를 비운다. */
void close_statement_cursor(Statement& statement);

/** 현재 결과를 정리하고 실행 상태를 되돌린다. SQLCloseCursor/SQLMoreResults 에서 쓴다. */
void finish_statement_result(Statement& statement);

/** execute/executePrepared 응답(rows/ok)을 문장 결과와 메타데이터에 반영한다. */
void accept_result(Statement& statement, const Json& response);

/** 문장의 파라미터 실행·커서·준비 문장을 모두 해제한다. SQLFreeHandle 과 연결 정리에서 쓴다. */
void release_statement(Statement& statement);

/** 준비 문장 ID 를 서버에서 해제하고 준비 메타데이터를 비운다. */
void release_prepared(Statement& statement);

/** prepare/describe 로 SQL 을 준비하고 컬럼·파라미터 메타데이터를 채운다. */
void prepare_statement(Statement& statement, const std::string& sql);

/** 현재 IPD 힌트로 준비 문장을 다시 설명한다. */
void describe_prepared(Statement& statement);

/** 준비 문장을 executePrepared 로 실행한다. 파라미터 배열·NEED_DATA 를 이어서 처리한다. */
SQLRETURN execute_prepared(Statement& statement);

/** 남은 파라미터 세트를 계속 실행한다. NEED_DATA 가 필요하면 SQL_NEED_DATA 를 돌려준다. */
SQLRETURN continue_parameters(Statement& statement);

/** SQLParamData 구현이다. 다음 DAE 파라미터 토큰을 돌려주거나 마지막 입력 후 실행한다. */
SQLRETURN parameter_data(Statement& statement, SQLPOINTER* token);

/** SQLPutData 구현이다. 활성 DAE 파라미터에 조각을 덧붙이거나 NULL 을 표시한다. */
SQLRETURN put_parameter_data(Statement& statement, SQLPOINTER data, SQLLEN length);

/** 행 묶음 하나를 서버에서 받아 바인딩된 응용 버퍼에 변환·기록한다. */
SQLRETURN fetch_rows(Statement& statement);

/** SQLGetStmtAttr 의 값을 반환한다. 지원하지 않는 속성은 HY092 이다. */
SQLRETURN get_statement_attribute(Statement& statement, SQLINTEGER attribute, SQLPOINTER output, SQLINTEGER* length);
}
