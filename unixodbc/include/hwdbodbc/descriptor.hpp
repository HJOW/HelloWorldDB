#pragma once
#include "hwdbodbc/statement.hpp"

namespace hwdbodbc {
/** 실행 중인 문장이 이 descriptor 를 변경하지 못하도록 검사한다. NEED_DATA 중이면 HY010 이다. */
void check_descriptor_mutation(const Descriptor& descriptor);

/** concise 타입에서 datetime/interval subtype 코드를 계산한다. 날짜·시간이 아니면 0 이다. */
SQLSMALLINT descriptor_subtype(SQLSMALLINT concise);

/** concise 타입을 descriptor 의 TYPE 필드용 일반 타입(SQL_DATETIME/SQL_INTERVAL 등)으로 바꾼다. */
SQLSMALLINT descriptor_general_type(SQLSMALLINT concise);

/** 서버 컬럼 메타데이터를 구현 descriptor 레코드에 복사한다. */
void descriptor_sql_metadata(DescriptorRecord& record, const SqlType& metadata);

/** 응용 descriptor 레코드의 concise C 타입을 설정하고 이전 변환 사양을 초기화한다. */
void descriptor_concise_type(DescriptorRecord& record, SQLSMALLINT type, bool application);

/** IPD 레코드의 SQL 타입·정밀도·스케일을 서버 파라미터 타입으로 해석한다. */
SqlType descriptor_parameter_type(const DescriptorRecord& record);

/** 파라미터 descriptor 가 바뀌면 연결된 문장의 메타데이터를 다시 설명하도록 표시한다. */
void descriptor_changed(Descriptor& descriptor);

/** IRD 의 실제 메타데이터를 요구할 때 준비 문장이면 describe 를 수행한다. */
void descriptor_read_metadata(Descriptor& descriptor);

/** SQL_ATTR_APP_ROW_DESC/APP_PARAM_DESC 로 문장에 descriptor 를 연결하거나 자동 descriptor 로 복원한다. */
void associate_descriptor(Statement& statement, std::size_t index, SQLHDESC id);

/** 응용/IPD 레코드의 타입·크기 일관성을 검사한다. 잘못되면 HY021 이다. */
void validate_descriptor_record(const DescriptorRecord& record, bool application);

/** 지정한 행(row)과 offset 을 적용한 실제 응용 버퍼 주소를 계산한 레코드를 돌려준다. */
DescriptorRecord binding_record(const Descriptor& descriptor, const DescriptorRecord& record, SQLULEN row, SQLSMALLINT default_c);

/** 배열 포인터의 덧셈 범위가 주소 공간을 넘지 않는지 검사한다. 넘으면 HY090 이다. */
void validate_array_address(SQLPOINTER pointer, SQLULEN count, std::size_t width);
}
