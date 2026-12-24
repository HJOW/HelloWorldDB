# 검증 기록과 시험 ID

시험 ID는 계획 단계의 **검증 의무**이다. 이 문서에 없는 ID를 API 표나 설계에서 쓰지 않는다.
증거의 층을 구분한다 : 빌드 성공, 직접 `dlopen`, unixODBC Manager 경유, 실제 서버, 범용 앱은 서로 다른 증거이다.

## 현재 실행할 수 있는 시험

CTest 는 `dev`·`release`·`asan` 프리셋에서 각각 16개를 실행하며 **2026-12-24 이 호스트에서 세 프리셋 모두 16개 통과(실패 0, 건너뜀 0)** 했다. `asan` 프리셋은 AddressSanitizer 와 UndefinedBehaviorSanitizer 를 켠다.

| CTest 이름 | 내용 | 증거 층 |
|---|---|---|
| `abi.load` | `libhwdbodbc.so` 직접 dlopen, 빌드 식별자·숨김 심볼 | 직접 로드 |
| `unit.text_test` | UTF-8↔UTF-16, 서러게이트·NUL·길이·경계·ANSI UTF-8 고정 | 단위 |
| `unit.conversion_test` | 정확한 10진·BIGINT·날짜시간·INTERVAL·분할 GetData·NULL·경계 | 단위 |
| `unit.parameters_test` | 파라미터 입력 변환(정확 수치·UTF-16·이진·날짜시간·INTERVAL) | 단위 |
| `unit.data_execution_test` | SQLPutData 고정/가변/분할/초과/취소 상태 | 단위 |
| `unit.sql_text_test` | ODBC escape 변환·파라미터 스캐너·미지원 escape 거부 | 단위 |
| `unit.protocol_test` | 엄격한 JSON·응답 필드 검증·SCRAM 속성/반복수 | 단위 |
| `unit.catalog_test` | 패턴·식별자 비교·declared 타입·TIMESTAMP(p) 카탈로그 크기 | 단위 |
| `unit.entry_point_test` | C++ 예외 경계 bad_alloc→HY001·기타→HY000 | 단위 |
| `unit.handles` | ENV/DBC/STMT/DESC 수명·자동 DESC 해제 금지·진단·동시 해제 | 직접 API |
| `unit.descriptors` | ARD/APD/IRD/IPD 필드·복사·공유·읽기 전용·offset 계산 | 직접 API |
| `unit.connection` | 연결 문자열 파싱·옵션 검증·연결 속성·SSL 옵션 오류 | 직접 API |
| `env.inspect` | 호스트·도구·unixODBC·ABI 를 `uo0/environment.json` 에 기록 | 환경 조회 |
| `docs.contract` | API 표·타입 대응·서버 기능·문서 링크·환경 JSON 계약 검사 | 문서 계약 |
| `integration.server_smoke` | 실제 `rdbms` 데몬과 TCP 프레임 hello/close | 실제 서버(프로토콜) |
| `integration.odbc_manager` | 아래 11개 시험을 `tests/integration/odbc.test.mjs` 로 실행 | 실제 서버·Manager·앱 |

`integration.odbc_manager` 안의 시험:

1. `core`: 실제 서버와 Manager 경유 `hwdb_dm_cases core` 와 직접 `dlopen` `hwdb_reset_probe`.
   SQL·타입 22종·분할 GetData·커서 16개 한도, prepare/describe·힌트·무효화·권한 재검사, descriptor 공유·행/파라미터 배열·packed offset, NEED_DATA/SQLPutData·취소, 트랜잭션·DDL 자동 커밋·잠금/CPU 취소·타임아웃·재사용, 카탈로그/정보/타입 정보를 시험한다.
2. DSN·DSN-less 절대 경로·누락 DSN 진단 (`SQLConnectW`·`SQLDriverConnect`).
3. 응답 없는 가짜 서버에서 LOGIN_TIMEOUT 이 `HYT01` 로 끝나고 정리되는지 확인.
4. 실제 서버 SCRAM 인증: 정상·잘못된 비밀번호 `28000`/7000·NULL 기본 테이블스페이스·NFKC 비밀번호.
5. 프로토콜 결함 주입: LOGIN_TIMEOUT 누적 예산, cancel 경합(accepted/tooLate·HY008·HYT00), 서버 서명 위조 `08006`, 응답 id 불일치·모르는 type·중복 키·잘못된 UTF-8·64KiB 초과·길이 0·깊은 JSON·잘못된 SQLSTATE·id 0 오류 `57P01`, TCP 프레임 분할.
6. TLS: 기본 검증 실패(3회 재시도 `08001`/8007), CA 지정 성공, 검증 끄기, 잘못된 조합 `HY024`/`HYC00`, TLS 1.2/1.3 최소 버전, TLS 1.0 종단 프록시 실제 접속, TLS 위 대량 결과.
7. UDP: 가짜 UDP 프록시의 유실·중복·지연(순서 뒤바뀜) 상태에서 큰 SQL/결과 분할 왕복과 DDL/DML/조회 중복 반영 방지, `sessionTimeoutMs` 1500 중 유휴 유지(ping), 연속 접속 불가 시 `08006` 실패.
8. Setup/odbcinst: `ConfigDSN(W)/ConfigDriver(W)` 직접 시험, `odbcinst -i/-u` 등록·제거, `isql`·`iusql`(UTF-8·한글)과 TLS DSN 접속, 잔여 항목 확인.
9. 원격 CONNECT 권한 거부 `28000`/7006·루프백 허용·GRANT CONNECT 뒤 원격 허용.
10. 10개 세션 동시성(각 트랜잭션 insert/update/select/commit)과 maxConnections=10 포화 시 열한 번째 `53300` 거절.
11. `scripts/install.sh`·`uninstall.sh` 임시 prefix 설치·제거, `scripts/package.sh` tar.gz/.deb/`SHA256SUMS` 생성과 `sha256sum -c`, `dpkg-deb -I` 확인.

수동 확인(자동 CTest 밖): Debian 13 호스트에서 `apt-get download python3-pyodbc` 로 받은 pyodbc 5.2.0 을 임시 `PYTHONPATH` 로 로드해 DSN-less 접속, Unicode `한글😀`, 38자리 DECIMAL, `SELECT ?` 문자열 파라미터 왕복을 확인했다.

## 시험 ID

| ID | 단계 | 층 | 검증 내용 | 현재 |
|---|---|---|---|---|
| T-ENV | UO-0 | 환경 | 호스트명·OS·도구·unixODBC 헤더/라이브러리·SQLWCHAR 크기 기록이 이 PC와 일치 | 통과 |
| T-ABI | UO-1 | 직접 로드 | .so 생성, dlopen, 내보낼 심볼만 노출, SONAME, 예외 차단 경계 | 통과 |
| T-SMOKE | UO-0 | 실제 서버 | 시험 도우미가 데몬을 띄우고 프로토콜 hello/close 를 교환 | 통과 |
| T-HANDLE | UO-2 | 단위·Manager | ENV/DBC/STMT/DESC 할당·해제·부모 자식·자동 DESC·동시 해제 | 통과 |
| T-DIAG | UO-2 | 단위·Manager | 다중 진단, header/record, W 길이, 행·컬럼 번호, 예외→HY001/HY000 | 통과 |
| T-TEXT | UO-2 | 단위·Manager | UTF-8·UTF-16 변환, 서러게이트, 경계 길이, NUL, 2바이트 SQLWCHAR | 통과 |
| T-AUTH | UO-3 | 실제 서버 | SCRAM nonce·반복·서버 서명, 위조 응답 거부, 인증 실패 정리 | 통과 |
| T-PROTO | UO-3 | 실제 서버·결함 주입 | 부분/합쳐진 프레임, 크기 한도, id 짝, 서버 선종료, 잘못된 JSON | 통과 |
| T-CONNECT | UO-4 | Manager | DSN·DSN-less·우선순위·암호 제거·원격 CONNECT 거부·시간 제한 | 통과 |
| T-VERSION | UO-4 | 단위·Manager | ENV ODBC 2/3/3.8 협상, OUTPUT_NTS, DBC 뒤 변경 거부 | 통과 |
| T-EXEC | UO-5 | 실제 서버 | Hello World, CRUD, 영향 행 수, 단일 문장, 권한·제약 오류 보존 | 통과 |
| T-META | UO-5/6 | 실제 서버 | 컬럼 수·이름·타입·정밀도·NULL, 준비 전후 일치, W 이름 | 통과 |
| T-ROWSET | UO-5/7 | 단위·실제 서버 | 행 묶음·offset·status·rows fetched, packed 행, canary | 통과 |
| T-GETDATA | UO-5 | 실제 서버 | unbound 컬럼 순서, 분할 수신, 01004, NULL indicator | 통과 |
| T-CURSOR | UO-5 | 실제 서버 | 커서 이름, 닫기, FreeStmt 옵션, 서버 커서 16개 한도, MoreResults | 통과 |
| T-TYPE | UO-5 | 실제 서버 | 18개 타입 왕복, 경계·NULL·빈 값·38자리 DECIMAL·13개 INTERVAL | 통과 |
| T-PREPARE | UO-6 | 실제 서버 | prepare/describe 무부작용, UNKNOWN·힌트, 무효화, NumParams/DescribeParam | 통과 |
| T-PARAM | UO-6/7 | 실제 서버 | 단일·배열 입력, 실행 시 버퍼 읽기, 반복 실행, 부분 실패 상태 | 통과 |
| T-ESCAPE | UO-6 | 단위 | 날짜·함수·outer join·LIKE escape, CALL/GUID 거부 | 통과 |
| T-DESC | UO-7 | 단위·Manager | ARD/APD/IRD/IPD 필드, 교체·공유·복사, 읽기 전용 위반 | 통과 |
| T-DAE | UO-7 | 실제 서버 | SQL_NEED_DATA, PutData 분할·NULL, 도중 취소·정리 | 통과 |
| T-ATTR | UO-5/7/8 | 단위 | STMT 속성 전수, 실행 중 변경 제한, 01S02 | 통과 |
| T-TXN | UO-8 | 실제 서버 | autocommit·commit·rollback·savepoint 없음, DDL 자동 커밋, 끊김 롤백 | 통과 |
| T-CANCEL | UO-8 | 실제 서버·다중 스레드 | 다른 스레드 SQLCancel, accepted/tooLate 경합, HY008, 세션 유지 | 통과 |
| T-TIMEOUT | UO-8 | 실제 서버 | query timeout, HYT00, 잠금 대기, 교착, 연결 정리 | 통과 |
| T-RESET | UO-8 | 직접·Manager | SQL_ATTR_RESET_CONNECTION 재인증, 풀 반환 상태 초기화 | 통과 |
| T-INFO | UO-9 | Manager | SQLGetInfo 실제 값, SQLGetFunctions 비트와 실제 export 일치 | 통과 |
| T-CATALOG | UO-9 | 실제 서버 | SQLTables/Columns/Statistics/PrimaryKeys/ForeignKeys/Privileges, SYS_* 가시성 | 통과 |
| T-TLS | UO-10 | 실제 서버 | 인증서 검증 기본, CA 지정, 검증 끄기, 100ms 재시도 2회, TLS 1.2/1.3/1.0 | 통과 |
| T-UDP | UO-11 | 실제 서버·결함 주입 | 유실·중복·순서 뒤바뀜·분할·세션 시간 초과·ping | 통과 |
| T-INSTALL | UO-12 | Manager·설치 | odbcinst 등록·해제, DSN, isql/iusql, 설정 UI, 격리된 ODBCSYSINI, install/package | 통과 |
| T-CONFORM | UO-13 | 적합성 | Core 호출 형태, 상태·진단·descriptor, 10 세션 동시성, 32비트(선택), macOS(가능 시) | 통과(32비트/macOS 미시험) |

## 적합성 대조 (T-CONFORM)

- Core 함수 목록은 `docs/api-support.md` 2절과 `tests/uo0.test.mjs` 의 독립 목록을 대조했고, `hwdb_reset_probe` 가 `SQLGetFunctions` 의 단일 조회·ODBC 3 비트맵·ODBC 2 배열과 실제 `dlsym` export 를 1:1 대조한다. 제외 함수(`SQLBrowseConnect`·`SQLBulkOperations`·`SQLSetPos`)는 보고·export 하지 않는다.
- 상태·진단: 잘못된 핸들 `SQL_INVALID_HANDLE`, 순서 오류 `HY010`, 무효 속성 `HY092`, 잘못된 값 `HY024`, 미지원 기능 `HYC00`, 정의되지 않은 C/SQL 타입 `HY003`/`HY004`, 변환 불가 `07006`, 인코딩 `22021`/`22018`, 범위 `22003`, 잘림 `01004`, 소수 손실 `01S07`, NULL indicator `22002`, 메모리 부족 `HY001` 경계를 단위·통합 시험에서 확인한다.
- descriptor 필드는 `unit.descriptors` 와 Manager `descriptor_cases` 에서 ARD/APD/IRD/IPD·교체·공유·복사·읽기 전용 위반을 확인한다.
- 10 세션 동시성·연결 한도 포화·취소·트랜잭션 정합성은 `integration.odbc_manager` 의 concurrency/core/transaction 시험에서 통과했다.

## 미시험·환경 한계

- macOS 실제 빌드·앱 인수는 이 호스트(macOS 부재)에서 시험하지 못했다.
- Debian 13 이외의 최소 지원 배포판 실제 빌드도 다른 호스트가 없어 시험하지 못했다.
- 32비트 빌드는 이 호스트에 32비트 OpenSSL/ICU 개발 라이브러리가 없어 실행하지 않았다(`gcc -m32` 자체는 가능).
- DBeaver/LibreOffice 의 ODBC 연결 화면 증거는 만들지 않았다. 실제 앱은 `isql`·`iusql`(unixODBC 2.3.12)과 수동 pyodbc 5.2.0 으로 확인했다.

## 검증 원칙

- 한 단계의 완료는 그 단계 표의 시험이 **실제 실행**되어 통과했을 때만 인정한다. 함수 이름 export 나 항상 성공하는 스텁은 완료가 아니다.
- 실패·건너뜀 수를 기록한다. 실행하지 못한 OS·아키텍처·앱은 "미시험"으로 남긴다.
- 결함 주입 시험은 결함을 넣은 빌드에서 실제로 실패하는지 확인한다. 이번 시험의 결함 주입은 가짜 TCP 서버(잘못된 JSON/프레임/서명), 응답 없는 서버(시간 제한), TLS 종단 프록시(버전 제한), UDP 프록시(유실·중복·지연)로 수행했다.
- 시험 서버는 임시 디렉토리와 빈 포트를 쓰고 정상 종료 후 정리한다. `/tmp/helloworlddb-<포트>.sock` 잔여도 확인한다.
- 결과는 이 문서와 `PROGRESS.md` 의 작업 이력에 명령·도구 버전·통과/실패/건너뜀 수와 함께 남긴다.
